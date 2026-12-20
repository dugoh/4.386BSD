/*
 * truss.c -- trace system calls and signals.
 *
 *	SVR4's truss, in the shape this machine can support.  It runs the
 *	command it is given under ptrace(2) and prints one line per system
 *	call with its arguments and its result, plus a line for each signal
 *	the process receives.
 *
 * HOW THE TRACE IS TAKEN, because this is the part that differs from the
 * reference and the reason the program is small.
 *
 *	SVR4 reads /proc/<pid>/ctl and the kernel tells it, per call, what
 *	was entered and what was returned.  This kernel has no /proc, and its
 *	ptrace(2) has no PTRACE_SYSCALL either: the only ways to resume are
 *	PT_STEP and PT_CONTINUE.  So truss SINGLE-STEPS the process and looks
 *	at each instruction before it runs.  When the two bytes at the port
 *	counter are `int $0x80' it knows a system call is about to happen, and
 *	at that moment it has everything it needs:
 *
 *		%eax		the call number
 *		%esp+4		argument 0, then 1, 2 ...  (the word at %esp is
 *				the caller's return address, which is the
 *				convention the kernel's own dispatcher
 *				follows -- it adds 4 to the user's %esp too)
 *
 *	It steps once more, which lets the call run, and reads the result the
 *	way 4.3BSD reports it: carry set means failure and %eax holds the
 *	error number, otherwise %eax holds the value.
 *
 * THE COST, said plainly.  A system call trace by single-stepping runs the
 * program at a few thousand instructions a second instead of a few
 * million.  Two things keep that from being useless: only the port counter
 * is read per instruction, and the text is read through a small cache, so
 * a straight-line stretch costs one ptrace per instruction rather than
 * eleven.  Even so, truss is for observing what a program asks the kernel
 * for, not for watching a large program run -- truss(1) says so too.
 *
 * WHAT IT PRINTS FOR A CALL.  The argument count comes from the same table
 * the kernel dispatches with (systab.c, generated from sysent[]), so the
 * number of arguments shown is the number the call takes.  Arguments that
 * are known to be pathnames are printed as strings; everything else is
 * printed in hex, because guessing which integer is a pointer is how a
 * tracer starts lying.
 */

#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/param.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <machine/reg.h>
#include <machine/psl.h>
#include <sys/syscall.h>	/* SYS_open and friends, for the string table */
#include "truss.h"

extern int	getopt();
extern char	*optarg;
extern int	optind;
extern int	atoi();
extern int	kill();

#define	DEF_TRACEFILE	"truss.out"
#define	MAXARGS		6	/* the widest call in sysent[] */
#define	LINELEN		512
#define	STRMAX		60	/* longest string argument shown */
#define	NCACHE		128	/* text words remembered */

/*
 * The u area offsets the ptrace(2) requests address, computed from
 * struct user rather than written down: an offset derived from the thing
 * it describes cannot drift from it when the struct changes.  This is the
 * same construction dbx uses.
 */
#define	UOFF(f)		((int)&(((struct user *)0)->f))
#define	REGOFF(n)	UOFF(u_pcb.pcb_reg[n])

/* options */
static int	cflag;			/* count instead of tracing */
static int	aflag;			/* show exec argument vectors */
static int	eflag;			/* show exec environments */
static FILE	*out;			/* where the trace goes */
static int	traced;			/* the process being traced */

/* which calls, and which signals, to report */
static char	syswant[256];
static char	sigwant[NSIG];

/* counts, for -c */
static long	syscount[256];
static long	sigcount[NSIG];

static char	namebuf[32];		/* sysname()'s answer for an unnamed call */
static char	line[LINELEN];		/* the line being built */
static int	llen;

/*
 * The text cache.
 *
 *	Every instruction costs one read of the two bytes at the port
 *	counter, and re-reading the same word from the child for each of the
 *	instructions it contains is pure waste.  A direct-mapped cache keyed
 *	on the word address removes almost all of it: straight-line code
 *	revisits the same word four times before moving on.
 *
 *	A zero tag means empty, and a text word of zero is a legal value, so
 *	the tag is stored with the low bit of the word address dropped and
 *	one added -- which keeps a real entry distinguishable from an empty
 *	slot without a second array.
 */
static int	cachetag[NCACHE];
static int	cacheval[NCACHE];

/*
 * Which argument of which call is a pathname.
 *
 *	A short table rather than a heuristic.  "Looks like a pointer"
 *	cannot be answered from a value -- 0x400 is a plausible address and
 *	also a plausible file size -- and a tracer that prints the wrong
 *	argument as a string is worse than one that prints hex, because the
 *	output looks right.
 */
static struct strarg {
	int	sys;
	int	arg;
} strargs[] = {
	{ SYS_open,	0 },	{ SYS_creat,	0 },
	{ SYS_access,	0 },	{ SYS_stat,	0 },
	{ SYS_lstat,	0 },	{ SYS_unlink,	0 },
	{ SYS_chdir,	0 },	{ SYS_chmod,	0 },
	{ SYS_chown,	0 },	{ SYS_mkdir,	0 },
	{ SYS_rmdir,	0 },	{ SYS_link,	0 },
	{ SYS_link,	1 },	{ SYS_rename,	0 },
	{ SYS_rename,	1 },	{ SYS_execv,	0 },
	{ SYS_execve,	0 },	{ SYS_mount,	0 },
	{ SYS_mount,	1 },	{ SYS_umount,	0 },
	{ SYS_acct,	0 },	{ SYS_setquota,	0 },
	{ 0, 0 }
};

/*
 * Signal names, for "Received signal 11 (SIGSEGV)" and for -s.
 *
 *	The NUMBERS come from <sys/signal.h>.  The names are here because
 *	libc's sys_siglist holds descriptions ("Segmentation violation") and
 *	a trace wants the name a reader can grep for, which is also what
 *	truss's -s option takes.
 */
static char *signames[NSIG] = {
	"signal 0",
	"SIGHUP",	"SIGINT",	"SIGQUIT",	"SIGILL",
	"SIGTRAP",	"SIGIOT",	"SIGEMT",	"SIGFPE",
	"SIGKILL",	"SIGBUS",	"SIGSEGV",	"SIGSYS",
	"SIGPIPE",	"SIGALRM",	"SIGTERM",	"SIGURG",
	"SIGSTOP",	"SIGTSTP",	"SIGCONT",	"SIGCHLD",
	"SIGTTIN",	"SIGTTOU",	"SIGIO",	"SIGXCPU",
	"SIGXFSZ",	"SIGVTALRM",	"SIGPROF",	"SIGWINCH",
	"signal 29",
	"SIGUSR1",	"SIGUSR2"
};

/*
 * sysname -- the name to print for a call number.
 *	A slot the table does not name is still printed by number, because
 *	"syscall_7" is a fact and a blank field is not.
 */
static char *
sysname(n)
	int n;
{
	register struct systab *s;

	for (s = systab; s->name != 0; s++)
		if (s->num == n && s->name[0] != 0)
			return (s->name + 4);		/* skip "SYS_" */
	/*
	 *	An occupied slot with no name in syscall.h -- `owait' is one --
	 *	is printed by number rather than pointed past an empty string.
	 */
	(void)sprintf(namebuf, "syscall_%d", n);
	return (namebuf);
}

/*
 * sysnargs -- how many argument words the call takes, or -1 if unknown.
 */
static int
sysnargs(n)
	int n;
{
	register struct systab *s;

	for (s = systab; s->name != 0; s++)
		if (s->num == n)
			return (s->nargs);
	return (-1);
}

/*
 * sysnum -- the call number for a name or number given on the command
 *	line, or -1.
 */
static int
sysnum(nm)
	char *nm;
{
	register struct systab *s;

	if (isdigit(nm[0]))
		return (atoi(nm));
	for (s = systab; s->name != 0; s++)
		if (s->name[0] != 0 && strcmp(s->name + 4, nm) == 0)
			return (s->num);
	return (-1);
}

/*
 * sigval -- the signal number for a name or number given on the command
 *	line, or -1.  Both "SIGSEGV" and "SEGV" are accepted, because both
 *	are how people write it.
 */
static int
sigval(nm)
	char *nm;
{
	register int i, l;

	if (isdigit(nm[0]))
		return (atoi(nm));
	l = strlen(nm);
	for (i = 1; i < NSIG; i++) {
		if (strncmp(signames[i], nm, l) == 0)
			return (i);
		if (nm[0] == 'S' && strncmp(signames[i] + 3, nm, l) == 0)
			return (i);
	}
	return (-1);
}

/*
 * rdreg -- one register of the stopped process.
 */
static int
rdreg(pid, n)
	int pid, n;
{

	return (ptrace(PT_READ_U, pid, (caddr_t)REGOFF(n), 0));
}

/*
 * rdword -- one word of the stopped process's memory.
 */
static int
rdword(pid, addr)
	int pid, addr;
{

	return (ptrace(PT_READ_D, pid, (caddr_t)addr, 0));
}

/*
 * rdtext -- one word of the process's text, through the cache.
 */
static int
rdtext(pid, addr)
	int pid, addr;
{
	register int i;
	register int tag;
	register int v;

	i = (addr >> 2) & (NCACHE - 1);
	tag = (addr >> 2) + 1;
	if (cachetag[i] == tag)
		return (cacheval[i]);
	v = ptrace(PT_READ_I, pid, (caddr_t)addr, 0);
	cachetag[i] = tag;
	cacheval[i] = v;
	return (v);
}

/*
 * rdbrief -- the 16 bits at an arbitrary address, straddling words if it
 *	must.  A system call whose `int $0x80' begins in the last byte of a
 *	word would otherwise go unseen.
 */
static int
rdbrief(pid, pc)
	int pid, pc;
{
	register int off;
	register int w, v;

	off = pc & 3;
	w = rdtext(pid, pc & ~3);
	if (off <= 2)
		return ((w >> (off * 8)) & 0xffff);
	v = rdtext(pid, (pc & ~3) + 4);
	return (((w >> 24) & 0xff) | ((v & 0xff) << 8));
}

/*
 * readstr -- a NUL-terminated string from the stopped process, into buf.
 *
 *	A string that runs off the end of a mapped page gives back what was
 *	read, marked with "...".  An unterminated or invalid pointer is a
 *	perfectly ordinary thing for a buggy program to pass, and the tracer
 *	should show it rather than die.
 */
static int
readstr(pid, addr, buf, max)
	int pid, addr;
	char *buf;
	int max;
{
	register int i, j, w;
	register int c;

	for (i = 0; i < max - 4; i += 4) {
		w = rdword(pid, addr + i);
		if (w == -1) {
			if (i == 0)
				(void)strcpy(buf, "??");
			else
				(void)strcpy(buf + i, "...");
			return (0);
		}
		for (j = 0; j < 4 && i + j < max - 1; j++) {
			c = (w >> (j * 8)) & 0xff;
			buf[i + j] = c;
			if (c == 0)
				return (0);
		}
	}
	(void)strcpy(buf + max - 4, "...");
	return (0);
}

/*
 * outstr -- append to the line being built, escaping what would break it.
 */
static int
outstr(s)
	char *s;
{
	register int i;

	for (i = 0; s[i] != 0 && llen < LINELEN - 8; i++) {
		if (s[i] == '"' || s[i] == '\\') {
			line[llen++] = '\\';
			line[llen++] = s[i];
		} else if (s[i] == '\n') {
			line[llen++] = '\\';
			line[llen++] = 'n';
		} else if (s[i] == '\t') {
			line[llen++] = '\\';
			line[llen++] = 't';
		} else if (isprint(s[i]))
			line[llen++] = s[i];
		else {
			(void)sprintf(line + llen, "\\%03o", s[i] & 0xff);
			llen = strlen(line);
		}
	}
	line[llen] = 0;
	return (0);
}

/*
 * outch -- append one character of PUNCTUATION.
 *
 *	outstr() escapes what it is given, because it is given a string from
 *	the traced program and a quote in it must not be allowed to look like
 *	punctuation.  The punctuation truss itself emits goes through here, or
 *	every quote in the output would come out as \" -- which is what the
 *	first version did.
 */
static int
outch(c)
	int c;
{

	if (llen < LINELEN - 2)
		line[llen++] = c;
	line[llen] = 0;
	return (0);
}

/*
 * outnum -- append a formatted number to the line being built.
 */
static int
outnum(fmt, v)
	char *fmt;
	int v;
{

	(void)sprintf(line + llen, fmt, v);
	llen = strlen(line);
	return (0);
}

/*
 * isstrarg -- is this argument of this call a pathname?
 */
static int
isstrarg(sys, arg)
	int sys, arg;
{
	register struct strarg *s;

	for (s = strargs; s->sys != 0; s++)
		if (s->sys == sys && s->arg == arg)
			return (1);
	return (0);
}

/*
 * isvecref -- is this argument a vector of strings passed to exec?
 */
static int
isvecref(sys, arg)
	int sys, arg;
{

	if (sys == SYS_execv)
		return (aflag && arg == 1);
	if (sys == SYS_execve) {
		if (arg == 1)
			return (aflag);
		if (arg == 2)
			return (eflag);
	}
	return (0);
}

/*
 * strvec -- print a NULL-terminated vector of strings.
 */
static int
strvec(pid, addr)
	int pid, addr;
{
	static char vbuf[STRMAX + 4];
	register int p, n, s;

	outch('[');
	for (p = addr, n = 0; n < 8; n++) {
		s = rdword(pid, p);
		if (s == 0 || s == -1)
			break;
		if (n != 0)
			outstr(", ");
		readstr(pid, s, vbuf, sizeof (vbuf));
		outch('"');
		outstr(vbuf);
		outch('"');
		p += 4;
	}
	outch(']');
	return (0);
}

/*
 * showcall -- print one completed system call.
 *
 *	The result goes at a fixed column, so that a trace reads down the
 *	page, which is the one thing about truss's output format worth
 *	keeping exactly.
 */
static int
showcall(pid, sys, args, nargs, rv, err)
	int pid, sys;
	int *args;
	int nargs, rv, err;
{
	static char sbuf[STRMAX + 4];
	register int i, v;

	llen = 0;
	line[0] = 0;
	outstr(sysname(sys));
	outch('(');
	for (i = 0; i < nargs && i < MAXARGS; i++) {
		if (i != 0)
			outstr(", ");
		v = isvecref(sys, i);
		if (isstrarg(sys, i)) {
			readstr(pid, args[i], sbuf, sizeof (sbuf));
			outch('"');
			outstr(sbuf);
			outch('"');
		} else if (v)
			strvec(pid, args[i]);
		else
			outnum("0x%x", args[i]);
	}
	outch(')');
	while (llen < 46 && llen < LINELEN - 4)
		line[llen++] = ' ';
	line[llen] = 0;
	if (err != 0)
		outnum("Err#%d", err);
	else
		outnum("= %d", rv);
	fprintf(out, "%s\n", line);
	return (0);
}

/*
 * showsignal -- print one signal the process received.
 */
static int
showsignal(sig)
	int sig;
{
	register char *nm;

	nm = (sig > 0 && sig < NSIG) ? signames[sig] : "signal ?";
	fprintf(out, "Received signal %d (%s)\n", sig, nm);
	return (0);
}

/*
 * usage -- the synopsis.
 */
static int
usage()
{

	fprintf(stderr,
	    "usage: truss [-cae] [-o outfile] [-t call,...] [-s sig,...] cmd [args]\n");
	exit(1);
	return (0);
}

/*
 * dolist -- read one -t or -s list.
 *
 *	A leading `!' negates: the list names what NOT to report.  A list
 *	without it names exactly what to report, so the first such list
 *	clears everything else -- SVR4's rule, and the one people know.
 */
static int
dolist(which, list)
	int which;
	char *list;
{
	register char *p;
	register int neg, v, n, i;
	char item[64];

	neg = 0;
	if (list[0] == '!') {
		neg = 1;
		list++;
	}
	if (!neg) {
		if (which == 0) {
			for (i = 0; i < 256; i++)
				syswant[i] = 0;
		} else
			for (i = 0; i < NSIG; i++)
				sigwant[i] = 0;
	}
	for (;;) {
		for (p = list, n = 0; p[0] != 0 && p[0] != ',' && n < 63; p++, n++)
			item[n] = p[0];
		item[n] = 0;
		if (n != 0) {
			if (which == 0) {
				v = sysnum(item);
				if (v < 0 || v > 255) {
					fprintf(stderr,
					    "truss: unknown syscall %s\n", item);
					exit(1);
				}
				syswant[v] = !neg;
			} else {
				v = sigval(item);
				if (v < 0) {
					fprintf(stderr,
					    "truss: unknown signal %s\n", item);
					exit(1);
				}
				sigwant[v] = !neg;
			}
		}
		if (p[0] == 0)
			break;
		list = p + 1;
	}
	return (0);
}

/*
 * sighandler -- stop the traced program and die.
 *
 *	This kernel's ptrace(2) has no request that releases a traced
 *	process, so there is no way to hand it back to itself; it is killed.
 *	That is a real difference from SVR4's truss, which leaves the traced
 *	process running, and truss(1) records it rather than hiding it.
 */
static int
sighandler(sig)
	int sig;
{

	if (traced != 0)
		(void)ptrace(PT_KILL, traced, (caddr_t)0, 0);
	(void)signal(sig, SIG_DFL);
	(void)kill(getpid(), sig);
	return (0);
}

main(argc, argv)
	int argc;
	char **argv;
{
	register int i;
	int ch, w, pid, sys, nargs, err, rv, npid, iw, pc, sp;
	int args[MAXARGS];
	char *cmd;
	struct stat st;
	union wait ws;

	out = stderr;
	for (i = 0; i < 256; i++)
		syswant[i] = 1;
	for (i = 0; i < NSIG; i++)
		sigwant[i] = 1;
	for (i = 0; i < NCACHE; i++)
		cachetag[i] = 0;

	while ((ch = getopt(argc, argv, "caeo:t:s:")) != EOF)
		switch (ch) {
		case 'c':
			cflag = 1;
			break;
		case 'a':
			aflag = 1;
			break;
		case 'e':
			eflag = 1;
			break;
		case 'o':
			if ((out = fopen(optarg, "w")) == NULL) {
				perror(optarg);
				exit(1);
			}
			break;
		case 't':
			(void)dolist(0, optarg);
			break;
		case 's':
			(void)dolist(1, optarg);
			break;
		default:
			(void)usage();
		}
	if (optind >= argc)
		(void)usage();
	cmd = argv[optind];

	/*
	 *	When the trace is going somewhere else, a terminal signal is
	 *	meant for the program being traced, not for truss.  That is
	 *	truss(1)'s rule and what makes `truss ls > out' usable.
	 */
	if (out != stderr) {
		(void)signal(SIGHUP, SIG_IGN);
		(void)signal(SIGINT, SIG_IGN);
		(void)signal(SIGQUIT, SIG_IGN);
	} else {
		(void)signal(SIGINT, sighandler);
		(void)signal(SIGQUIT, sighandler);
	}

	/*
	 *	The command must exist.  Saying so here is better than an
	 *	obscure failure out of ptrace after a fork.
	 */
	if (stat(cmd, &st) < 0) {
		perror(cmd);
		exit(1);
	}

	pid = fork();
	if (pid < 0) {
		perror("fork");
		exit(1);
	}
	if (pid == 0) {
		(void)ptrace(PT_TRACE_ME, 0, (caddr_t)0, 0);
		execvp(cmd, &argv[optind]);
		perror(cmd);
		_exit(1);
	}
	traced = pid;

	/*
	 *	The first stop is the exec trap.  It has to be consumed
	 *	before the loop below, because that loop's job is to decide
	 *	what the process is stopped AT, and at an exec there is no
	 *	answer yet other than "the program has started".
	 */
	npid = wait(&ws);
	if (npid < 0) {
		perror("wait");
		exit(1);
	}

	for (;;) {
		/*
		 *	Is the next instruction `int $0x80'?  Only the port
		 *	counter is read here: reading all ten registers per
		 *	instruction was eleven ptrace calls where one will do,
		 *	and this loop runs once per instruction.
		 */
		pc = rdreg(pid, PC);
		iw = (pc >= 0) ? rdbrief(pid, pc) : -1;

		if (iw == 0x80cd) {
			sys = rdreg(pid, EAX);
			if (sys < 0 || sys > 255)
				sys = 0;
			nargs = sysnargs(sys);
			if (nargs < 0)
				nargs = 0;
			/*
			 *	%esp once, not once per argument: each ptrace
			 *	is a system call of its own, and this loop runs
			 *	on the tracer's side of every traced call.
			 */
			sp = rdreg(pid, ESP);
			for (i = 0; i < nargs && i < MAXARGS; i++)
				args[i] = rdword(pid, sp + 4 + i * 4);

			/*
			 *	Let the call run.  One step is enough: `int
			 *	$0x80' is one instruction, and the single-step
			 *	trap fires when the kernel returns to the
			 *	instruction after it.
			 */
			(void)ptrace(PT_STEP, pid, (caddr_t)1, 0);
			w = wait(&ws);
			if (w < 0) {
				perror("wait");
				exit(1);
			}
			if (WIFEXITED(ws) || WIFSIGNALED(ws)) {
				/*
				 *	The call ended the process -- exit
				 *	does exactly that -- so there is no
				 *	return value to read.
				 */
				syscount[sys]++;
				if (!cflag && syswant[sys])
					(void)showcall(pid, sys, args, nargs, 0, 0);
				break;
			}
			rv = rdreg(pid, EAX);
			err = (rdreg(pid, PS) & PSL_C) ? rv : 0;
			if (err != 0)
				rv = -1;
			syscount[sys]++;
			if (!cflag && syswant[sys])
				(void)showcall(pid, sys, args, nargs, rv, err);
			continue;
		}

		/*
		 *	Not a system call.  A stop carrying any signal other
		 *	than SIGTRAP is one the program really received --
		 *	SIGTRAP is truss's own single-step -- so report it and
		 *	let it through on the next resume.
		 */
		if (WIFSTOPPED(ws) && ws.w_stopsig != SIGTRAP &&
		    ws.w_stopsig != 0) {
			(void)showsignal(ws.w_stopsig);
			sigcount[ws.w_stopsig]++;
			(void)ptrace(PT_STEP, pid, (caddr_t)1,
			    (caddr_t)ws.w_stopsig);
		} else
			(void)ptrace(PT_STEP, pid, (caddr_t)1, 0);
		w = wait(&ws);
		if (w < 0) {
			perror("wait");
			exit(1);
		}
		if (WIFEXITED(ws) || WIFSIGNALED(ws))
			break;
	}

	if (WIFSIGNALED(ws))
		fprintf(out, "Process terminated by signal %d (%s)\n",
		    ws.w_termsig,
		    ws.w_termsig < NSIG ? signames[ws.w_termsig] : "?");
	else
		fprintf(out, "Process exited with status %d\n",
		    ws.w_retcode);

	if (cflag) {
		fprintf(out, "\nSYSCALL            COUNT\n");
		for (i = 0; i < 256; i++)
			if (syscount[i] != 0)
				fprintf(out, "%-18s %d\n", sysname(i),
				    (int)syscount[i]);
		for (i = 1; i < NSIG; i++)
			if (sigcount[i] != 0)
				fprintf(out, "%-18s %d\n",
				    signames[i], (int)sigcount[i]);
	}
	(void)fflush(out);
	return (ws.w_retcode & 0xff);
}
