static	char sccsid[] = "@(#)cc.c 4.17 8/30/00";
/*
 * cc - front end for C compiler
 */
#include <sys/param.h>
#include <stdio.h>
#include <ctype.h>
#include <signal.h>
#include <sys/dir.h>
#include <sys/stat.h>	/* chmod: see callsys() */

char	*cpp = "/lib/cpp";
char	*ccom = "/lib/ccom";
char	*sccom = "/lib/sccom";
char	*as = "/bin/as";
/*
 *	The linker cc uses by default.
 *
 *	NOT /bin/ld.  A user program's image has to be linked with
 *
 *		-T 0x40000000	text at USER_VA, above the kernel and RAM
 *		-e start	crt0's entry symbol
 *		-n		separate text and data, as a.out expects
 *
 *	and /bin/ld supplies none of them: it puts text at 0 and leaves
 *	a_entry 0, so exec refuses the result with ENOEXEC -- correctly.
 *	Those flags live in a small /usr/x86/ld wrapper, which the host has
 *	always used (`i86cc -B/usr/x86/`); without it here, plain `cc' at
 *	the console produced an image nothing could run.
 *
 *	The kernel's own link names the layout explicitly and invokes
 *	/bin/ld directly, so it is unaffected by this.
 */
/*
 *	/bin/ld, because the layout flags are passed below rather than being
 *	baked into a wrapper.  See the nocom: block.
 */
char	*ld = "/bin/ld";
char	*crt0 = "/lib/crt0.o";

char	tmp0[30];		/* big enough for /tmp/ctm%05.5d */
char	*tmp1, *tmp2, *tmp3, *tmp4;
char	*outfile;
char	*savestr(), *strspl(), *setsuf();
int	idexit();
char	**av, **clist, **llist, **plist;
int	cflag, eflag, oflag, pflag, sflag, wflag, Rflag, exflag, proflag;
int	fflag, jflag, gflag, Gflag, Mflag, debug;
char	*dflag;
int	exfail;
char	*chpass;
char	*npassname;

int	nc, nl, np, nxo, na;

#define	cunlink(s)	if (s) unlink(s)

main(argc, argv)
	char **argv;
{
	char *t;
	char *assource;
	int i, j, c;
	int havear;		/* a .a was named on the command line */

	/* ld currently adds upto 5 args; 10 is room to spare */
	/*
	 *	argc+16, not argc+10: the cpp vector is the longest, and it is
	 *	the source file, the output file, every -D/-I the user gave,
	 *	and now the three target defines.
	 */
	av = (char **)calloc(argc+16, sizeof (char **));
	clist = (char **)calloc(argc, sizeof (char **));
	llist = (char **)calloc(argc, sizeof (char **));
	plist = (char **)calloc(argc, sizeof (char **));
	for (i = 1; i < argc; i++) {
		if (*argv[i] == '-') switch (argv[i][1]) {

		case 'S':
			sflag++;
			cflag++;
			continue;
		case 'o':
			if (++i < argc) {
				outfile = argv[i];
				switch (getsuf(outfile)) {

				case 'c':
					error("-o would overwrite %s",
					    outfile);
					exit(8);
				}
			}
			continue;
		case 'R':
			Rflag++;
			continue;
		case 'O':
			oflag++;
			continue;
		case 'p':
			proflag++;
			crt0 = "/lib/mcrt0.o";
			if (argv[i][2] == 'g')
				crt0 = "/usr/lib/gcrt0.o";
			continue;
		case 'f':
			fflag++;
			continue;
		case 'J':
			jflag++;
			continue;
		case 'g':
			if (argv[i][2] == 'o') {
			    Gflag++;	/* old format for -go */
			} else {
			    gflag++;	/* new format for -g */
			}
			continue;
		case 'w':
			wflag++;
			continue;
		case 'E':
			exflag++;
		case 'P':
			pflag++;
			if (argv[i][1]=='P')
				fprintf(stderr,
	"cc: warning: -P option obsolete; you should use -E instead\n");
			plist[np++] = argv[i];
		case 'c':
			cflag++;
			continue;
		case 'M':
			exflag++;
			pflag++;
			Mflag++;
			/* and fall through */
		case 'D':
		case 'I':
		case 'U':
		case 'C':
			plist[np++] = argv[i];
			continue;
		case 'L':
			llist[nl++] = argv[i];
			continue;
		/*
		 *	-l<lib>, handed to the linker the same way -L is.
		 *
		 *	There was no 'l' case, and no `default:` in this
		 *	dispatch -- so `-lm` fell out of the switch and was
		 *	treated as a SOURCE FILE, which fails as "cannot open
		 *	-lm" from cpp rather than as anything to do with
		 *	libraries.  ld itself has understood -l since upstream
		 *	(ld.c: `filname[1] == 'l'` searches /usr/lib), so the
		 *	driver was the only thing missing.
		 *
		 *	Fortran is what makes this matter: an F77 program calls
		 *	sqrt, sin, exp and pow, and every one of them is in
		 *	libm.  The f77 driver calls ld itself and would have
		 *	been fine, but `cc -lm` is what a person types, and it
		 *	said nothing useful.
		 */
		case 'l':
			llist[nl++] = argv[i];
			continue;
		case 't':
			if (chpass)
				error("-t overwrites earlier option", 0);
			chpass = argv[i]+2;
			if (chpass[0]==0)
				chpass = "012p";
			continue;
		case 'B':
			if (npassname)
				error("-B overwrites earlier option", 0);
			npassname = argv[i]+2;
			if (npassname[0]==0)
				npassname = "/usr/c/o";
			continue;
		case 'd':
			if (argv[i][2] == '\0') {
				debug++;
				continue;
			}
			dflag = argv[i];
			continue;
		}
		t = argv[i];
		c = getsuf(t);
		if (c=='c' || c=='s' || exflag) {
			clist[nc++] = t;
			t = setsuf(t, 'o');
		}
		if (nodup(llist, t)) {
			llist[nl++] = t;
			if (getsuf(t)=='o')
				nxo++;
		}
	}
	if (gflag || Gflag) {
		if (oflag)
			fprintf(stderr, "cc: warning: -g disables -O\n");
		oflag = 0;
	}
	/*
	 * -O has nothing to drive.  This machine's cleanups are inlined in the
	 * code generator (lib/pcc/pcc.i386/code.c and local2.c), so there is no
	 * second pass to run.  It used to look for one: c2 resolved to
	 * /lib/c2, or to <prefix>/c2 under -B, and the driver ran it between
	 * the code generator and the assembler.
	 *
	 * That was not a silent no-op.  With -B/usr/x86/ -- which is how
	 * everything in this tree is compiled -- there is no /usr/x86/c2, so
	 * cc printed "Can't find /usr/x86/c2" and then handed the assembler a
	 * file the optimiser had never written.  -O was a hard failure on the
	 * only machine this port builds on.
	 *
	 * Saying so and clearing the flag is what -g above does, and it is the
	 * honest version: the flag is accepted, it changes nothing, and the
	 * compiler says so once instead of failing halfway through.
	 */
	if (oflag) {
		fprintf(stderr, "cc: warning: -O has no effect (no optimiser pass on this machine)\n");
		oflag = 0;
	}
	/*
	 *	-g: on, and it means something now.
	 *
	 *	It used to be accepted and then quietly turned off, because
	 *	pcc emits `.stabs'/`.stabn'/`.stabd' and the assembler's
	 *	directive list did not name them.  The parser had the handlers
	 *	all along (asparse.c's ISTABSTR/ISTABNONE/ISTABDOT); what was
	 *	missing were three entries in `instrs', so the scanner never
	 *	produced the tokens.  With those in place a -g compile
	 *	assembles and links, and `gstab' in the gate proves the
	 *	result still computes the right answers.
	 *
	 *	What -g does NOT do here is add -lg.  Upstream links that
	 *	archive for sdb: it holds __dbsubc and __dbsubn, the routines
	 *	sdb calls to run a function for a breakpoint condition, and
	 *	__lg_flag.  sdb is not in this tree and no program compiled
	 *	here refers to any of them, so an archive here would be a
	 *	plausible-looking file that satisfies the linker and nothing
	 *	else.  The .stabs records themselves are emitted and kept, so
	 *	the information sdb would need is present in the object.
	 */
	if (npassname && chpass ==0)
		chpass = "01palc";
	if (chpass && npassname==0)
		npassname = "/usr/new";
	if (chpass)
	for (t=chpass; *t; t++) {
		switch (*t) {

		case '0':
			if (fflag)
				sccom = strspl(npassname, "sccom");
			else
				ccom = strspl(npassname, "ccom");
			continue;
		case 'p':
			cpp = strspl(npassname, "cpp");
			continue;
		case 'a':
			as = strspl(npassname, "as");
			continue;
		case 'l':
			ld = strspl(npassname, "ld");
			continue;
		case 'c':
			crt0 = strspl(npassname, "crt0.o");
			continue;
		}
	}
	if (nc==0)
		goto nocom;
	if (signal(SIGINT, SIG_IGN) != SIG_IGN)
		signal(SIGINT, idexit);
	if (signal(SIGTERM, SIG_IGN) != SIG_IGN)
		signal(SIGTERM, idexit);
	if (signal(SIGHUP, SIG_IGN) != SIG_IGN)
		signal(SIGHUP, idexit);
	if (pflag==0)
		(void)sprintf(tmp0, "/tmp/ctm%05.5d", getpid());
	tmp1 = strspl(tmp0, "1");
	tmp2 = strspl(tmp0, "2");
	tmp3 = strspl(tmp0, "3");
	if (pflag==0)
		tmp4 = strspl(tmp0, "4");
	for (i=0; i<nc; i++) {
		if (nc > 1 && !Mflag) {
			printf("%s:\n", clist[i]);
			fflush(stdout);
		}
		if (!Mflag && getsuf(clist[i]) == 's') {
			assource = clist[i];
			goto assemble;
		} else
			assource = tmp3;
		if (pflag)
			tmp4 = setsuf(clist[i], 'i');
		av[0] = "cpp"; av[1] = clist[i];
		na = 2;
		/*
		 *	Which machine the headers should answer for.
		 *
		 *	Every header in this tree picks its arm with
		 *	`#ifdef vax' / `#elif defined(tahoe)' / `#else', and
		 *	cpp predefines only `unix' -- the machine macro is the
		 *	compiler driver's job.  On a VAX that job was done by
		 *	the port's build loop passing the flags by hand
		 *	(TARGETFLAGS in runner.sh), which is fine for a build
		 *	host and useless at a console: a user types `cc', and
		 *	without these three a program compiled on an installed
		 *	i386 system gets the VAX arm of every header -- wrong
		 *	byte order, wrong structure layouts, wrong device
		 *	numbers -- and fails in ways that look like anything
		 *	but a preprocessor problem.
		 *
		 *	This cc only ever targets i386: it is the port's own
		 *	driver, built as i86cc on the host and as /bin/cc on
		 *	an installed machine.  The VAX's own cc does not come
		 *	from this file.
		 */
		av[na++] = "-Uvax";
		av[na++] = "-Utahoe";
		av[na++] = "-Di386";
		if (!exflag)
			av[na++] = tmp4;
		for (j = 0; j < np; j++)
			av[na++] = plist[j];
		av[na++] = 0;
		if (callsys(cpp, av)) {
			exfail++;
			eflag++;
			cflag++;
			continue;
		}
		if (pflag) {
			cflag++;
			continue;
		}
		if (sflag) {
			if (nc==1 && outfile)
				tmp3 = outfile;
			else
				tmp3 = setsuf(clist[i], 's');
			assource = tmp3;
		}
		av[0] = fflag ? "sccom" : "ccom";
		av[1] = tmp4; av[2] = tmp3; na = 3;
		if (proflag)
			av[na++] = "-XP";
		if (gflag) {
			av[na++] = "-Xg";
		} else if (Gflag) {
			av[na++] = "-XG";
		}
		if (jflag)
			av[na++] = "-XJ";
		if (wflag)
			av[na++] = "-w";
		av[na] = 0;
		if (callsys(fflag ? sccom : ccom, av)) {
			cflag++;
			eflag++;
			continue;
		}
		if (sflag)
			continue;
	assemble:
		cunlink(tmp1); cunlink(tmp2); cunlink(tmp4);
		av[0] = "as"; av[1] = "-o";
		if (cflag && nc==1 && outfile)
			av[2] = outfile;
		else
			av[2] = setsuf(clist[i], 'o');
		na = 3;
		if (Rflag)
			av[na++] = "-R";
		if (jflag)
			av[na++] = "-J";
		if (dflag)
			av[na++] = dflag;
		av[na++] = assource;
		av[na] = 0;
		/*
		 *	ANY non-zero exit from the assembler is a failure.
		 *
		 *	This was `> 1', and this port's as exits 1 when it has
		 *	reported errors (asmain.c: `if (anyerrs) exit(1)').  So
		 *	an assembly error was treated as SUCCESS: cc returned 0,
		 *	the object file did not exist, and the only sign was the
		 *	text on stderr.  An F6 cross build of f77pass1 relied on
		 *	cc's exit status to decide whether each file compiled and
		 *	got "data does not compile" nowhere -- data.c had failed,
		 *	and twenty files later the run blamed fmt.
		 *
		 *	144 is the port's as "no more processes" convention and
		 *	is not special here: a compiler that cannot run its own
		 *	assembler has failed too.
		 */
		if (callsys(as, av) != 0) {
			cflag++;
			eflag++;
			continue;
		}
	}
nocom:
	if (cflag==0 && nl!=0) {
		i = 0;
		/*
		 *	The image layout first, and that ordering is the whole
		 *	of it: ld refuses -T once any text has been loaded, and
		 *	crt0.o is text.  "ld:-T: too late, some text already
		 *	loaded" is what the first version of this printed --
		 *	the flags were appended after "-X crt0".
		 *
		 *	-T 0x40000000	text at USER_VA (sys/i386/vmparam.h:
		 *			1GB, above the kernel and RAM)
		 *	-e start	crt0's entry symbol
		 *	-n		pure text, which is what the kernel
		 *			loads
		 *
		 *	Given here rather than by a wrapper script around the
		 *	linker: the wrapper worked on the build host and did
		 *	not survive installation, because /usr/x86/ld named a
		 *	path inside /usr/src, so a plain `cc' on a disk
		 *	without /usr/src linked at address 0 and exec refused
		 *	the image.  Here they cost nothing, need no file, and
		 *	make an installed /bin/ld correct.
		 */
		av[0] = "ld";
		av[1] = "-T";
		av[2] = "0x40000000";
		av[3] = "-e";
		av[4] = "start";
		av[5] = "-n";
		av[6] = "-X";
		av[7] = crt0;
		na = 8;
		if (outfile) {
			av[na++] = "-o";
			av[na++] = outfile;
		}
		while (i < nl)
			av[na++] = llist[i++];
		/*
		 *	-g does not add -lg: see the note where the flag is parsed.
		 *	Upstream's -lg is sdb's archive and sdb is not here.
		 */
		/*
		 *	-B MAKES THE PREFIX A SYSROOT, library included.
		 *
		 *	-B<prefix> already redirects cpp, ccom, as, ld and
		 *	crt0.o to <prefix> (see the chpass loop above: 'c' sets
		 *	`crt0 = strspl(npassname, "crt0.o")').  What it did NOT
		 *	redirect was the library, because the branch below names
		 *	/usr/lib/libc.a -- and when -B is given, NO library is
		 *	appended at all, on the theory that "a cross link has no
		 *	target library: whatever the program needs is on the
		 *	command line."
		 *
		 *	That theory is right for a cross link and wrong for a
		 *	STAGED build.  `make cpp' and `make ccom' write
		 *	`${CC} -o cpp ${OBJS}` with no archive named, so under -B
		 *	they link nothing and fail on _calloc, _sprintf, _fopen.
		 *	The fix is to complete the sysroot: when -B is set, add
		 *	<prefix>lib and <prefix>usr/lib to the linker's search
		 *	path, and name <prefix>lib/libc.a when the caller has not
		 *	named an archive itself.
		 *
		 *	The -L paths are added UNCONDITIONALLY and cost nothing:
		 *	ld treats a search directory that does not exist as no
		 *	directory at all, and it puts -L ahead of /lib and
		 *	/usr/lib -- which is the whole point, because the running
		 *	machine's /usr/lib/libc.a is the VAX's on the build guest.
		 *	Naming the archive only when none was named keeps every
		 *	existing cross link (which names /usr/tmp/results/lib/
		 *	libc.a explicitly) byte-for-byte identical.
		 */
		if (npassname) {
			av[na++] = strspl("-L", strspl(npassname, "lib"));
			av[na++] = strspl("-L", strspl(npassname, "usr/lib"));
			/*
			 *	HAS THE CALLER NAMED LIBC ITSELF?  Not "any
			 *	archive" -- that was the first version, and it
			 *	was wrong the moment a caller named two
			 *	archives: `cc -o cat cat.o libterm.a' saw a
			 *	.a, concluded the library was supplied, and
			 *	linked with no libc at all.  Every command
			 *	in bin and usr.bin then failed on _exit and
			 *	__iob, 181 of 181, which reads like a broken
			 *	library and is a broken test in one line.
			 *
			 *	An archive turned up in the caller's list
			 *	also cannot be assumed to BE libc: naming
			 *	libm does not make _exit appear.
			 */
			havear = 0;
			for (i = 0; i < nl; i++) {
				j = strlen(llist[i]);
				if (j >= 6 && strcmp(llist[i] + j - 6, "libc.a") == 0)
					havear = 1;
				if (j >= 8 && strcmp(llist[i] + j - 8, "libc_p.a") == 0)
					havear = 1;
			}
			if (!havear) {
				if (proflag)
					av[na++] = strspl(npassname, "lib/libc_p.a");
				else
					av[na++] = strspl(npassname, "lib/libc.a");
			}
		}
		else {
			/*
			 *	NO -B: a NATIVE link, against this machine's
			 *	own library.
			 *
			 *	The archive by NAME, not by -lc.  Naming it is
			 *	older and simpler than -L/-l, it is what every
			 *	other link in this build does, and this ld reads
			 *	archives and their __.SYMDEF index -- it is what
			 *	linked every program in the build.
			 */
			if (proflag)
				av[na++] = "/usr/lib/libc_p.a";
			else
				av[na++] = "/usr/lib/libc.a";
		}
		av[na++] = 0;
		eflag |= callsys(ld, av);
		if (nc==1 && nxo==1 && eflag==0)
			unlink(setsuf(clist[0], 'o'));
	}
	dexit();
}

idexit()
{

	eflag = 100;
	dexit();
}

dexit()
{

	if (!pflag) {
		cunlink(tmp1);
		cunlink(tmp2);
		if (sflag==0)
			cunlink(tmp3);
		cunlink(tmp4);
	}
	exit(eflag);
}

error(s, x)
	char *s, *x;
{
	FILE *diag = exflag ? stderr : stdout;

	fprintf(diag, "cc: ");
	fprintf(diag, s, x);
	putc('\n', diag);
	exfail++;
	cflag++;
	eflag++;
}

getsuf(as)
char as[];
{
	register int c;
	register char *s;
	register int t;

	s = as;
	c = 0;
	while (t = *s++)
		if (t=='/')
			c = 0;
		else
			c++;
	s -= 3;
	if (c <= MAXNAMLEN && c > 2 && *s++ == '.')
		return (*s);
	return (0);
}

char *
setsuf(as, ch)
	char *as;
{
	register char *s, *s1;

	s = s1 = savestr(as);
	while (*s)
		if (*s++ == '/')
			s1 = s;
	s[-1] = ch;
	return (s1);
}

callsys(f, v)
	char *f, **v;
{
	int t, status;
	char **cpp;

	if (debug) {
		fprintf(stderr, "%s:", f);
		for (cpp = v; *cpp != 0; cpp++)
			fprintf(stderr, " %s", *cpp);
		fprintf(stderr, "\n");
	}
	t = vfork();
	if (t == -1) {
		printf("No more processes\n");
		return (100);
	}
	if (t == 0) {
		execv(f, v);
		printf("Can't find %s\n", f);
		fflush(stdout);
		_exit(100);
	}
	while (t != wait(&status))
		;
	/*
	 *	THE LINKER'S OUTPUT MUST BE EXECUTABLE.
	 *
	 *	ld creat()s its output with `0666 & ofilemode' -- creat cannot
	 *	set an execute bit -- and then restores the mode with a chmod at
	 *	the END of delexit():
	 *
	 *		if (delarg==0 && Aflag==0)
	 *			(void) chmod(ofilename, ofilemode);
	 *
	 *	and `delarg' is non-zero whenever the link produced a
	 *	DIAGNOSTIC -- not an error, a diagnostic.  So a link that
	 *	succeeds while warning leaves a perfectly good binary with mode
	 *	0644, and running it says
	 *
	 *		sh: ../tools/mkastosc: cannot execute
	 *
	 *	Measured on an installed disk: tn3270's mkastosc, 55730 bytes,
	 *	valid a.out header, mode 100644.
	 *
	 *	Fixed here rather than in ld because this is the level that
	 *	knows the link SUCCEEDED: cc's own status is what callers test,
	 *	and a successful link that cannot be run is not a success.
	 */
	if ((status>>8) == 0 && outfile != 0 && f == ld)
		(void) chmod(outfile, 0755);
	if ((t=(status&0377)) != 0 && t!=14) {
		if (t!=2) {
			printf("Fatal error in %s\n", f);
			eflag = 8;
		}
		dexit();
	}
	return ((status>>8) & 0377);
}

nodup(l, os)
	char **l, *os;
{
	register char *t, *s;
	register int c;

	s = os;
	if (getsuf(s) != 'o')
		return (1);
	while (t = *l++) {
		while (c = *s++)
			if (c != *t++)
				break;
		if (*t==0 && c==0)
			return (0);
		s = os;
	}
	return (1);
}

#define	NSAVETAB	1024
char	*savetab;
int	saveleft;

char *
savestr(cp)
	register char *cp;
{
	register int len;

	len = strlen(cp) + 1;
	if (len > saveleft) {
		saveleft = NSAVETAB;
		if (len > saveleft)
			saveleft = len;
		savetab = (char *)malloc(saveleft);
		if (savetab == 0) {
			fprintf(stderr, "ran out of memory (savestr)\n");
			exit(1);
		}
	}
	strncpy(savetab, cp, len);
	cp = savetab;
	savetab += len;
	saveleft -= len;
	return (cp);
}

char *
strspl(left, right)
	char *left, *right;
{
	char buf[BUFSIZ];

	strcpy(buf, left);
	strcat(buf, right);
	return (savestr(buf));
}
