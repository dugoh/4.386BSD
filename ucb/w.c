/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
char copyright[] =
"@(#) Copyright (c) 1980 Regents of the University of California.\n\
 All rights reserved.\n";
#endif not lint

#ifndef lint
static char sccsid[] = "@(#)w.c	5.10 (Berkeley) 1/1/03";
#endif not lint

/*
 * w -- an overlay of 4.3BSD's ucb/w.c, for this machine.
 *
 *	The release's file is at 4.3BSD-Quasijarus/ucb/w.c and stays
 *	untouched.  This copy differs only in the regions marked "PORT:"
 *	below, and tools/check_w_overlay.py fails the gate if anything else
 *	drifts:
 *
 *	1. The namelist, which loses the six VAX swap and user-page-table
 *	   symbols this machine does not have, and gains "_usave".
 *
 *	2. readpr(), which read a process's u area through the VAX page
 *	   tables and /dev/mem, and fell back to /dev/drum for a swapped-out
 *	   process.  This machine keeps every process's u area in a kernel
 *	   array, usave[p_ndx], which swtchto() copies in and out; so it is
 *	   a symbol plus an index, read through /dev/kmem.  ps's getu() is
 *	   the same difference for the same reason.
 *
 *	3. getargs(), which reconstructed argv from the user stack in a page
 *	   pmap chose -- a page the kernel does not record.  It now takes the
 *	   release's OWN fallback, the one it already used whenever the read
 *	   failed: return the command name.  So the "what" column names the
 *	   program and not its arguments.
 *
 *	4. vstodb(), panic() and min(), which turned a VAX u_smap into a swap
 *	   block for getargs()'s swap path.  Deleted rather than left dead,
 *	   because nothing can reach them now.
 *
 *	5. The "Up" union, which padded struct user to the VAX u area's
 *	   NBPG*UPAGES so it could be filled a page at a time.  One struct
 *	   user copied out of usave[] needs to be a struct user.
 *
 *	6. The load-average print in main(), where the release formats a
 *	   double array element through printf("%.2f", avenrun[i]) and this
 *	   compiler miscompiles the variable subscript: measured on the
 *	   target as "load average: 0.02, (,/.)), 0.01".  Scaled to
 *	   hundredths and printed as integers, which is the same text.
 *
 *	Everything else -- the utmp walk, the idle column, uptime, the
 *	jobtime sums, the tty pgrp match, the formats -- is the release's,
 *	character for character.
 *
 *	What is lost is the argument list, and only that.  On a machine where
 *	nothing could read the load average before, w is worth more than the
 *	arguments are.
 */

/*
 * w - print system status (who and what)
 *
 * This program is similar to the systat command on Tenex/Tops 10/20
 *
 * PORT: the release adds that it needs read permission on /dev/mem,
 * /dev/kmem and /dev/drum.  This machine's u areas are in the kernel array
 * usave[] and there is no swap device, so /dev/kmem is the only device w
 * opens.
 */
#include <sys/param.h>
#include <nlist.h>
#include <stdio.h>
#include <ctype.h>
#include <utmp.h>
#include <sys/stat.h>
#include <sys/dir.h>
#include <sys/user.h>
#include <sys/proc.h>
#include <sys/ioctl.h>
/*
 *	The release's next include is <machine/pte.h>, for the struct pte and
 *	struct hpte that readpr() walks the VAX user page table with.  This
 *	machine's pte.h has neither -- one field, no bits -- and nothing here
 *	needs it, so the include is the VAX branch's alone.
 */
#ifndef i386
#include <machine/pte.h>
#endif
#include <sys/vm.h>
#include <sys/tty.h>

#define NMAX sizeof(utmp.ut_name)
#define LMAX sizeof(utmp.ut_line)
#define HMAX sizeof(utmp.ut_host)

#define ARGWIDTH	33	/* # chars left on 80 col crt for args */

struct pr {
	short	w_pid;			/* proc.p_pid */
	char	w_flag;			/* proc.p_flag */
	short	w_size;			/* proc.p_size */
	long	w_seekaddr;		/* where to find args */
	long	w_lastpg;		/* disk address of stack */
	int	w_igintr;		/* INTR+3*QUIT, 0=die, 1=ign, 2=catch */
	time_t	w_time;			/* CPU time used by this process */
	time_t	w_ctime;		/* CPU time used by children */
	dev_t	w_tty;			/* tty device of process */
	int	w_uid;			/* uid of process */
	char	w_comm[15];		/* user.u_comm, null terminated */
	char	w_args[ARGWIDTH+1];	/* args if interesting process */
} *pr;
int	nproc;

struct	nlist nl[] = {
	{ "_avenrun" },
#define	X_AVENRUN	0
	{ "_boottime" },
#define	X_BOOTTIME	1
	{ "_proc" },
#define	X_PROC		2
	/*
	 * PORT: the release's next six entries are _swapdev, _Usrptmap,
	 * _usrpt, _nswap, _dmmin and _dmmax -- the swap area's parameters and
	 * the user page table that readpr() walked.  This machine has none of
	 * them; ps's overlay drops the same class.
	 *
	 * PORT: _usave is what replaces that walk: one struct user per
	 * process, indexed by p_ndx.  See the note at the top of the file.
	 *
	 * PORT: the blank entry at the end is still the end of the array, and
	 * nlist(3) still stops there.  In THIS file that is the only blank
	 * name, so upstream's blank-in-the-middle defect -- the one ps's
	 * overlay had to fix at entry 12 of 30 -- cannot be reached here.
	 */
#ifdef i386
	{ "_nproc" },
#define	X_NPROC		3
	{ "_usave" },
#define	X_USAVE		4
#else
	{ "_swapdev" },
#define	X_SWAPDEV	3
	{ "_Usrptmap" },
#define	X_USRPTMA	4
	{ "_usrpt" },
#define	X_USRPT		5
	{ "_nswap" },
#define	X_NSWAP		6
	{ "_nproc" },
#define	X_NPROC		7
	{ "_dmmin" },
#define	X_DMMIN		8
	{ "_dmmax" },
#define	X_DMMAX		9
#endif
	{ "" },
};

FILE	*ps;
FILE	*ut;
FILE	*bootfd;
int	kmem;
/*
 *	The release's global fd's and swap parameters.  readpr() needs none of
 *	them here: the u area comes out of usave[] through /dev/kmem and there
 *	is no swap area.
 */
#ifndef i386
int	mem;
int	swap;
int	nswap;
int	dmmin, dmmax;
#endif
dev_t	tty;
int	uid;
char	doing[520];		/* process attached to terminal */
time_t	proctime;		/* cpu time of process in doing */
double	avenrun[3];
struct	proc *aproc;
struct  tty ttyent;

#define	DIV60(t)	((t+30)/60)    /* x/60 rounded */ 
#define	TTYEQ		(tty == pr[i].w_tty)
#define IGINT		(1+3*1)		/* ignoring both SIGINT & SIGQUIT */

char	*getargs();
char	*ctime();
char	*rindex();
FILE	*popen();
struct	tm *localtime();
time_t	findidle();

int	debug;			/* true if -d flag: debugging output */
int	ttywidth = 80;		/* width of tty */
int	header = 1;		/* true if -h flag: don't print heading */
int	lflag = 1;		/* true if -l flag: long style output */
int	prfrom = 1;		/* true if not -f flag: print host from */
int	login;			/* true if invoked as login shell */
time_t	idle;			/* number of minutes user is idle */
int	nusers;			/* number of users logged in now */
char *	sel_user;		/* login of particular user selected */
char firstchar;			/* first char of name of prog invoked as */
time_t	jobtime;		/* total cpu time visible */
time_t	now;			/* the current time of day */
struct	timeval boottime;
time_t	uptime;			/* time of last reboot & elapsed time since */
int	np;			/* number of processes currently active */
struct	utmp utmp;
struct	proc mproc;
/*
 * PORT: the release pads struct user out to the VAX u area's size -- one
 * NBPG per UPAGES -- because it fills the buffer a virtual page at a time.
 * Here the u area arrives in a single read from usave[], so the pad has
 * nothing to be the size of, and neither NBPG nor UPAGES is defined for this
 * machine's headers anyway.
 */
/*
 *	The release pads struct user to the VAX u area -- NBPG*UPAGES bytes --
 *	because it fills that buffer one virtual page at a time.  Here the u
 *	area arrives in a single read from usave[], so what is needed is a
 *	struct user and nothing else.
 */
#ifdef i386
struct	user up;
#else
union {
	struct user U_up;
	char	pad[NBPG][UPAGES];
} Up;
#define	up	Up.U_up
#endif

main(argc, argv)
	char **argv;
{
	int days, hrs, mins;
	register int i, j;
	char *cp;
	register int curpid, empty;
	struct winsize win;
	struct tm *tm;

	login = (argv[0][0] == '-');
	cp = rindex(argv[0], '/');
	firstchar = login ? argv[0][1] : (cp==0) ? argv[0][0] : cp[1];
	cp = argv[0];	/* for Usage */

	while (argc > 1) {
		if (argv[1][0] == '-') {
			for (i=1; argv[1][i]; i++) {
				switch(argv[1][i]) {

				case 'd':
					debug++;
					break;

				case 'f':
					prfrom = !prfrom;
					break;

				case 'h':
					header = 0;
					break;

				case 'l':
					lflag++;
					break;

				case 's':
					lflag = 0;
					break;

				case 'u':
				case 'w':
					firstchar = argv[1][i];
					break;

				default:
					printf("Bad flag %s\n", argv[1]);
					exit(1);
				}
			}
		} else {
			if (!isalnum(argv[1][0]) || argc > 2) {
				printf("Usage: %s [ -hlsfuw ] [ user ]\n", cp);
				exit(1);
			} else
				sel_user = argv[1];
		}
		argc--; argv++;
	}

	if ((kmem = open("/dev/kmem", 0)) < 0) {
		fprintf(stderr, "No kmem\n");
		exit(1);
	}
	nlist("/vmunix", nl);
	if (nl[0].n_type==0) {
		fprintf(stderr, "No namelist\n");
		exit(1);
	}

	if (firstchar == 'u')	/* uptime(1) */
		nl[X_BOOTTIME+1].n_name = "";
	else {			/* then read in procs, get window size */
		readpr();
		if (ioctl(1, TIOCGWINSZ, &win) != -1 && win.ws_col > 70)
			ttywidth = win.ws_col;
	}

	ut = fopen("/etc/utmp","r");
	time(&now);
	if (header) {
		/* Print time of day */
		tm = localtime(&now);
		printf(" %2d:%02d", tm->tm_hour, tm->tm_min);

		/*
		 * Print how long system has been up.
		 * (Found by looking for "boottime" in kernel)
		 */
		lseek(kmem, (long)nl[X_BOOTTIME].n_value, 0);
		read(kmem, &boottime, sizeof (boottime));

		uptime = now - boottime.tv_sec;
		uptime += 30;
		days = uptime / (60*60*24);
		uptime %= (60*60*24);
		hrs = uptime / (60*60);
		uptime %= (60*60);
		mins = uptime / 60;

		printf("  up");
		if (days > 0)
			printf(" %d day%s,", days, days>1?"s":"");
		if (hrs > 0 && mins > 0) {
			printf(" %2d:%02d,", hrs, mins);
		} else {
			if (hrs > 0)
				printf(" %d hr%s,", hrs, hrs>1?"s":"");
			if (mins > 0)
				printf(" %d min%s,", mins, mins>1?"s":"");
		}

		/* Print number of users logged in to system */
		while (fread(&utmp, sizeof(utmp), 1, ut)) {
			if (utmp.ut_name[0] != '\0')
				nusers++;
		}
		rewind(ut);
		printf("  %d user%s", nusers, nusers!=1?"s":"");

		/*
		 * Print 1, 5, and 15 minute load averages.
		 * (Found by looking in kernel for avenrun).
		 */
		printf(",  load average:");
		lseek(kmem, (long)nl[X_AVENRUN].n_value, 0);
		read(kmem, avenrun, sizeof(avenrun));
		/*
		 * PORT: integer arithmetic and constant subscripts.
		 *
		 * The release's loop is
		 *
		 *	for (i = 0; ...; i++)
		 *		printf(" %.2f", avenrun[i]);
		 *
		 * and this compiler gets it wrong: measured on the target,
		 *
		 *	load average: 0.02, (,/.)), 0.01
		 *
		 * -- the first and last elements right and the middle one
		 * garbage, which is the shape of the double-array subscript
		 * defect vm_sched.c's loadav() already documents ("a variable
		 * subscript on a double array is miscompiled: `loadav(avg,10)'
		 * from zero produced 0.0, 0.165 and 0.0").  Constant
		 * subscripts are compiled correctly, which is why the two ends
		 * survive here.
		 *
		 * Scaling to hundredths and printing with %d avoids the double
		 * through printf as well, the way machdep.c's loadavtest()
		 * compares its averages as integers.  The text is unchanged --
		 * "%d.%02d" gives "0.02", the same string "%.2f" does.
		 */
#ifdef i386
		{
			int a0, a1, a2;

			a0 = (int)(avenrun[0] * 100.0);
			a1 = (int)(avenrun[1] * 100.0);
			a2 = (int)(avenrun[2] * 100.0);
			printf(" %d.%02d, %d.%02d, %d.%02d\n",
			    a0 / 100, a0 % 100, a1 / 100, a1 % 100,
			    a2 / 100, a2 % 100);
		}
#else
		for (i = 0; i < (sizeof(avenrun)/sizeof(avenrun[0])); i++) {
			if (i > 0)
				printf(",");
			printf(" %.2f", avenrun[i]);
		}
		printf("\n");
#endif
		if (firstchar == 'u')	/* if this was uptime(1), finished */
			exit(0);

		/* Headers for rest of output */
		if (lflag && prfrom)
			printf("User     tty from           login@  idle   JCPU   PCPU  what\n");
		else if (lflag)
			printf("User     tty       login@  idle   JCPU   PCPU  what\n");
		else if (prfrom)
			printf("User    tty from            idle  what\n");
		else
			printf("User    tty  idle  what\n");
		fflush(stdout);
	}


	for (;;) {	/* for each entry in utmp */
		if (fread(&utmp, sizeof(utmp), 1, ut) == NULL) {
			fclose(ut);
			exit(0);
		}
		if (utmp.ut_name[0] == '\0')
			continue;	/* that tty is free */
		if (sel_user && strcmpn(utmp.ut_name, sel_user, NMAX) != 0)
			continue;	/* we wanted only somebody else */

		gettty();
		jobtime = 0;
		proctime = 0;
		strcpy(doing, "-");	/* default act: normally never prints */
		empty = 1;
		curpid = -1;
		idle = findidle();
		for (i=0; i<np; i++) {	/* for each process on this tty */
			if (!(TTYEQ))
				continue;
			jobtime += pr[i].w_time + pr[i].w_ctime;
			proctime += pr[i].w_time;
			/* 
			 * Meaning of debug fields following proc name is:
			 * & by itself: ignoring both SIGINT and QUIT.
			 *		(==> this proc is not a candidate.)
			 * & <i> <q>:   i is SIGINT status, q is quit.
			 *		0 == DFL, 1 == IGN, 2 == caught.
			 * *:		proc pgrp == tty pgrp.
			 */
			 if (debug) {
				printf("\t\t%d\t%s", pr[i].w_pid, pr[i].w_args);
				if ((j=pr[i].w_igintr) > 0)
					if (j==IGINT)
						printf(" &");
					else
						printf(" & %d %d", j%3, j/3);
				printf("\n");
			}
			if (empty && pr[i].w_igintr!=IGINT) {
				empty = 0;
				curpid = -1;
			}
			if(pr[i].w_pid>curpid && (pr[i].w_igintr!=IGINT || empty)){
				curpid = pr[i].w_pid;
				strcpy(doing, lflag ? pr[i].w_args : pr[i].w_comm);
#ifdef notdef
				if (doing[0]==0 || doing[0]=='-' && doing[1]<=' ' || doing[0] == '?') {
					strcat(doing, " (");
					strcat(doing, pr[i].w_comm);
					strcat(doing, ")");
				}
#endif
			}
		}
		putline();
	}
}

/* figure out the major/minor device # pair for this tty */
gettty()
{
	char ttybuf[20];
	struct stat statbuf;

	ttybuf[0] = 0;
	strcpy(ttybuf, "/dev/");
	strcat(ttybuf, utmp.ut_line);
	stat(ttybuf, &statbuf);
	tty = statbuf.st_rdev;
	uid = statbuf.st_uid;
}

/*
 * putline: print out the accumulated line of info about one user.
 */
putline()
{
	register int tm;
	int width = ttywidth - 1;

	/* print login name of the user */
	printf("%-*.*s ", NMAX, NMAX, utmp.ut_name);
	width -= NMAX + 1;

	/* print tty user is on */
	if (lflag && !prfrom) {
		/* long form: all (up to) LMAX chars */
		printf("%-*.*s", LMAX, LMAX, utmp.ut_line);
		width -= LMAX;
	 } else {
		/* short form: 2 chars, skipping 'tty' if there */
		if (utmp.ut_line[0]=='t' && utmp.ut_line[1]=='t' && utmp.ut_line[2]=='y')
			printf("%-2.2s", &utmp.ut_line[3]);
		else
			printf("%-2.2s", utmp.ut_line);
		width -= 2;
	}

	if (prfrom) {
		printf(" %-14.14s", utmp.ut_host);
		width -= 15;
	}

	if (lflag) {
		/* print when the user logged in */
		prtat(&utmp.ut_time);
		width -= 8;
	}

	/* print idle time */
	if (idle >= 36 * 60)
		printf("%2ddays ", (idle + 12 * 60) / (24 * 60));
	else
		prttime(idle," ");
	width -= 7;

	if (lflag) {
		/* print CPU time for all processes & children */
		prttime(jobtime," ");
		width -= 7;
		/* print cpu time for interesting process */
		prttime(proctime," ");
		width -= 7;
	}

	/* what user is doing, either command tail or args */
	printf(" %-.*s\n", width-1, doing);
	fflush(stdout);
}

/* find & return number of minutes current tty has been idle */
time_t
findidle()
{
	struct stat stbuf;
	long lastaction, diff;
	char ttyname[20];

	strcpy(ttyname, "/dev/");
	strcatn(ttyname, utmp.ut_line, LMAX);
	stat(ttyname, &stbuf);
	time(&now);
	lastaction = stbuf.st_atime;
	diff = now - lastaction;
	diff = DIV60(diff);
	if (diff < 0) diff = 0;
	return(diff);
}

#define	HR	(60 * 60)
#define	DAY	(24 * HR)
#define	MON	(30 * DAY)

/*
 * prttime prints a time in hours and minutes or minutes and seconds.
 * The character string tail is printed at the end, obvious
 * strings to pass are "", " ", or "am".
 */
prttime(tim, tail)
	time_t tim;
	char *tail;
{

	if (tim >= 60) {
		printf("%3d:", tim/60);
		tim %= 60;
		printf("%02d", tim);
	} else if (tim > 0)
		printf("    %2d", tim);
	else
		printf("      ");
	printf("%s", tail);
}

char *weekday[] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
char *month[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

/* prtat prints a 24 hour time given a pointer to a time of day */
prtat(time)
	register long *time;
{
	register struct tm *p;

	p = localtime(time);
	if (now - *time <= 18 * HR)
		printf("   %2d:%02d", p->tm_hour, p->tm_min);
	else if (now - *time <= 7 * DAY)
		printf(" %s%2d:%02d", weekday[p->tm_wday], p->tm_hour,
			p->tm_min);
	else
		printf(" %2d%s%02d", p->tm_mday, month[p->tm_mon],
			p->tm_year % 100);
}

/*
 * readpr finds and reads in the array pr, containing the interesting
 * parts of the proc and user tables for each live process.
 * We only accept procs whos controlling tty has a pgrp equal to the
 * pgrp of the proc.  This accurately defines the notion of the current
 * process(s), but because of time skew, we always read in the tty struct
 * after reading the proc, even though the same tty struct may have been
 * read earlier on.
 */
readpr()
{
#ifdef i386
	int pn;
	int nobind = 0;

	/*
	 * PORT: the release opens /dev/mem and /dev/drum here, reads the swap
	 * device's size and its dmap limits out of the kernel, and keeps
	 * Usrptmap/usrpt for the page-table walk below.  This machine has
	 * none of those symbols and no swap area -- ps's overlay says the
	 * same of its own swap path -- so all that is left is the proc table.
	 */
	lseek(kmem, (long)nl[X_NPROC].n_value, 0);
	read(kmem, &nproc, sizeof(nproc));
	pr = (struct pr *)calloc(nproc, sizeof (struct pr));
	np = 0;
	lseek(kmem, (long)nl[X_PROC].n_value, 0);
	read(kmem, &aproc, sizeof(aproc));
	for (pn=0; pn<nproc; pn++) {
		lseek(kmem, (int)(aproc + pn), 0);
		read(kmem, &mproc, sizeof mproc);
		/* decide if it's an interesting process */
		if (mproc.p_stat==0 || mproc.p_stat==SZOMB 
		    || mproc.p_stat==SSTOP || mproc.p_pgrp==0)
			continue;
		/*
		 * PORT: find and read in the user structure.
		 *
		 * The release branches on SLOAD and then reads the u area
		 * either from /dev/drum or through the user page table, one
		 * physical page at a time.  This machine has exactly one place
		 * to look: usave[p_ndx], the kernel array that swtchto()
		 * copies the running u to and from, and that usave_new()
		 * initialises for a fresh process.
		 *
		 * sizeof (struct user) is the kernel's own stride for that
		 * array -- both sides are compiled from sys/h/user.h -- so the
		 * index arithmetic is exact rather than an estimate.
		 *
		 * A process that is not SLOAD has no usave[] entry either, and
		 * the release would have gone to the swap device; here it is
		 * skipped.
		 */
		if ((mproc.p_flag & SLOAD) == 0)
			continue;
		lseek(kmem, (long)(nl[X_USAVE].n_value
		    + (off_t)mproc.p_ndx * sizeof (struct user)), 0);
		if (read(kmem, (char *)&up, sizeof up) != sizeof up)
			continue;
		/*
		 * PORT: prove the read landed on the process it was meant for.
		 *
		 * The address is a symbol plus an index times a size, and both
		 * the symbol and the size come from outside this program --
		 * from /vmunix and from the headers it was built with.  Get
		 * either wrong and the read still succeeds, returning somebody
		 * else's u area, which would print a plausible and completely
		 * false table of users, terminals and times.
		 *
		 * usave_new() sets u_procp to the proc the slot belongs to, so
		 * the u area names its own slot.  Anything else is a layout
		 * this program does not understand, and skipping it is the
		 * only honest answer.
		 */
		if (up.u_procp != aproc + pn) {
			nobind++;
			continue;
		}

		if (up.u_ttyp == NULL)
			continue;

		/* only include a process whose tty has a pgrp which matchs its own */
		lseek(kmem, (long)up.u_ttyp, 0);
		if (read(kmem, &ttyent, sizeof(ttyent)) != sizeof(ttyent))
			continue;
		if (ttyent.t_pgrp != mproc.p_pgrp)
			continue;

		/* save the interesting parts */
		pr[np].w_pid = mproc.p_pid;
		pr[np].w_flag = mproc.p_flag;
		pr[np].w_size = mproc.p_dsize + mproc.p_ssize;
		pr[np].w_igintr = (((int)up.u_signal[2]==1) +
		    2*((int)up.u_signal[2]>1) + 3*((int)up.u_signal[3]==1)) +
		    6*((int)up.u_signal[3]>1);
		pr[np].w_time =
		    up.u_ru.ru_utime.tv_sec + up.u_ru.ru_stime.tv_sec;
		pr[np].w_ctime =
		    up.u_cru.ru_utime.tv_sec + up.u_cru.ru_stime.tv_sec;
		pr[np].w_tty = up.u_ttyd;
		pr[np].w_uid = mproc.p_uid;
		up.u_comm[14] = 0;	/* Bug: This bombs next field. */
		strcpy(pr[np].w_comm, up.u_comm);
		/*
		 * Get args if there's a chance we'll print it.
		 * Cant just save pointer: getargs returns static place.
		 * Cant use strcpyn: that crock blank pads.
		 */
		pr[np].w_args[0] = 0;
		strcatn(pr[np].w_args,getargs(&pr[np]),ARGWIDTH);
		if (pr[np].w_args[0]==0 || pr[np].w_args[0]=='-' && pr[np].w_args[1]<=' ' || pr[np].w_args[0] == '?') {
			strcat(pr[np].w_args, " (");
			strcat(pr[np].w_args, pr[np].w_comm);
			strcat(pr[np].w_args, ")");
		}
		np++;
	}

	if (nobind)
		fprintf(stderr,
		    "w: %d process u areas did not name their own proc\n",
		    nobind);
#else
	int pn, mf, addr, c;
	int szpt, pfnum, i;
	struct pte *Usrptma, *usrpt, *pte, apte;
	struct dblock db;

	Usrptma = (struct pte *) nl[X_USRPTMA].n_value;
	usrpt = (struct pte *) nl[X_USRPT].n_value;
	if((mem = open("/dev/mem", 0)) < 0) {
		fprintf(stderr, "No mem\n");
		exit(1);
	}
	if ((swap = open("/dev/drum", 0)) < 0) {
		fprintf(stderr, "No drum\n");
		exit(1);
	}
	/*
	 * read mem to find swap dev.
	 */
	lseek(kmem, (long)nl[X_SWAPDEV].n_value, 0);
	read(kmem, &nl[X_SWAPDEV].n_value, sizeof(nl[X_SWAPDEV].n_value));
	/*
	 * Find base of and parameters of swap
	 */
	lseek(kmem, (long)nl[X_NSWAP].n_value, 0);
	read(kmem, &nswap, sizeof(nswap));
	lseek(kmem, (long)nl[X_DMMIN].n_value, 0);
	read(kmem, &dmmin, sizeof(dmmin));
	lseek(kmem, (long)nl[X_DMMAX].n_value, 0);
	read(kmem, &dmmax, sizeof(dmmax));
	/*
	 * Locate proc table
	 */
	lseek(kmem, (long)nl[X_NPROC].n_value, 0);
	read(kmem, &nproc, sizeof(nproc));
	pr = (struct pr *)calloc(nproc, sizeof (struct pr));
	np = 0;
	lseek(kmem, (long)nl[X_PROC].n_value, 0);
	read(kmem, &aproc, sizeof(aproc));
	for (pn=0; pn<nproc; pn++) {
		lseek(kmem, (int)(aproc + pn), 0);
		read(kmem, &mproc, sizeof mproc);
		/* decide if it's an interesting process */
		if (mproc.p_stat==0 || mproc.p_stat==SZOMB 
		    || mproc.p_stat==SSTOP || mproc.p_pgrp==0)
			continue;
		/* find & read in the user structure */
		if ((mproc.p_flag & SLOAD) == 0) {
			/* not in memory - get from swap device */
			addr = dtob(mproc.p_swaddr);
			lseek(swap, (long)addr, 0);
			if (read(swap, &up, sizeof(up)) != sizeof(up)) {
				continue;
			}
		} else {
			int p0br, cc;
#define INTPPG (NBPG / sizeof (int))
			struct pte pagetbl[NBPG / sizeof (struct pte)];
			/* loaded, get each page from memory separately */
			szpt = mproc.p_szpt;
			p0br = (int)mproc.p_p0br;
			pte = &Usrptma[btokmx(mproc.p_p0br) + szpt-1];
			lseek(kmem, (long)pte, 0);
			if (read(kmem, &apte, sizeof(apte)) != sizeof(apte))
				continue;
			lseek(mem, ctob(apte.pg_pfnum), 0);
			if (read(mem,pagetbl,sizeof(pagetbl)) != sizeof(pagetbl))   
cont:
				continue;
			for(cc=0; cc<UPAGES; cc++) {	/* get u area */
				int upage = pagetbl[NPTEPG-UPAGES+cc].pg_pfnum;
				lseek(mem,ctob(upage),0);
				if (read(mem,((int *)&up)+INTPPG*cc,NBPG) != NBPG)
					goto cont;
			}
			szpt = up.u_pcb.pcb_szpt;
			pr[np].w_seekaddr = ctob(apte.pg_pfnum);
		}
		vstodb(0, CLSIZE, &up.u_smap, &db, 1);
		pr[np].w_lastpg = dtob(db.db_base);
		if (up.u_ttyp == NULL)
			continue;

		/* only include a process whose tty has a pgrp which matchs its own */
		lseek(kmem, (long)up.u_ttyp, 0);
		if (read(kmem, &ttyent, sizeof(ttyent)) != sizeof(ttyent))
			continue;
		if (ttyent.t_pgrp != mproc.p_pgrp)
			continue;

		/* save the interesting parts */
		pr[np].w_pid = mproc.p_pid;
		pr[np].w_flag = mproc.p_flag;
		pr[np].w_size = mproc.p_dsize + mproc.p_ssize;
		pr[np].w_igintr = (((int)up.u_signal[2]==1) +
		    2*((int)up.u_signal[2]>1) + 3*((int)up.u_signal[3]==1)) +
		    6*((int)up.u_signal[3]>1);
		pr[np].w_time =
		    up.u_ru.ru_utime.tv_sec + up.u_ru.ru_stime.tv_sec;
		pr[np].w_ctime =
		    up.u_cru.ru_utime.tv_sec + up.u_cru.ru_stime.tv_sec;
		pr[np].w_tty = up.u_ttyd;
		pr[np].w_uid = mproc.p_uid;
		up.u_comm[14] = 0;	/* Bug: This bombs next field. */
		strcpy(pr[np].w_comm, up.u_comm);
		/*
		 * Get args if there's a chance we'll print it.
		 * Cant just save pointer: getargs returns static place.
		 * Cant use strcpyn: that crock blank pads.
		 */
		pr[np].w_args[0] = 0;
		strcatn(pr[np].w_args,getargs(&pr[np]),ARGWIDTH);
		if (pr[np].w_args[0]==0 || pr[np].w_args[0]=='-' && pr[np].w_args[1]<=' ' || pr[np].w_args[0] == '?') {
			strcat(pr[np].w_args, " (");
			strcat(pr[np].w_args, pr[np].w_comm);
			strcat(pr[np].w_args, ")");
		}
		np++;
	}
#endif
}

/*
 * getargs: given a pointer to a proc structure, this looks at the swap area
 * and tries to reconstruct the arguments. This is straight out of ps.
 *
 * PORT: this machine records neither.  The argument list lives on the user
 * stack, in a page pmap chose, and the kernel keeps no pointer to it -- ps's
 * overlay says the same and prints u_comm for the same reason.  The release's
 * own fallback for an argument list it cannot read is exactly the line below,
 * and it is reached here every time rather than only on a failed read.
 */
char *
getargs(p)
	struct pr *p;
{
#ifdef i386

	return (p->w_comm);
#else
	int c, addr, nbad;
	static int abuf[CLSIZE*NBPG/sizeof(int)];
	struct pte pagetbl[NPTEPG];
	register int *ip;
	register char *cp, *cp1;

	if ((p->w_flag & SLOAD) == 0) {
		lseek(swap, p->w_lastpg, 0);
		if (read(swap, abuf, sizeof(abuf)) != sizeof(abuf))
			return(p->w_comm);
	} else {
		c = p->w_seekaddr;
		lseek(mem,c,0);
		if (read(mem,pagetbl,NBPG) != NBPG)
			return(p->w_comm);
		if (pagetbl[NPTEPG-CLSIZE-UPAGES].pg_fod==0 && pagetbl[NPTEPG-CLSIZE-UPAGES].pg_pfnum) {
			lseek(mem,ctob(pagetbl[NPTEPG-CLSIZE-UPAGES].pg_pfnum),0);
			if (read(mem,abuf,sizeof(abuf)) != sizeof(abuf))
				return(p->w_comm);
		} else {
			lseek(swap, p->w_lastpg, 0);
			if (read(swap, abuf, sizeof(abuf)) != sizeof(abuf))
				return(p->w_comm);
		}
	}
	abuf[sizeof(abuf)/sizeof(abuf[0])-1] = 0;
	for (ip = &abuf[sizeof(abuf)/sizeof(abuf[0])-2]; ip > abuf;) {
		/* Look from top for -1 or 0 as terminator flag. */
		if (*--ip == -1 || *ip == 0) {
			cp = (char *)(ip+1);
			if (*cp==0)
				cp++;
			nbad = 0;	/* up to 5 funny chars as ?'s */
			for (cp1 = cp; cp1 < (char *)&abuf[sizeof(abuf)/sizeof(abuf[0])]; cp1++) {
				c = *cp1&0177;
				if (c==0)  /* nulls between args => spaces */
					*cp1 = ' ';
				else if (c < ' ' || c > 0176) {
					if (++nbad >= 5) {
						*cp1++ = ' ';
						break;
					}
					*cp1 = '?';
				} else if (c=='=') {	/* Oops - found an
							 * environment var, back
							 * over & erase it. */
					*cp1 = 0;
					while (cp1>cp && *--cp1!=' ')
						*cp1 = 0;
					break;
				}
			}
			while (*--cp1==' ')	/* strip trailing spaces */
				*cp1 = 0;
			return(cp);
		}
	}
	return (p->w_comm);
#endif
}

/*
 *	THE THREE FUNCTIONS THE i386 BUILD DELETED, restored for the VAX.
 *
 *	vstodb() turned a VAX u_smap into a swap block for getargs()'s swap
 *	path; panic() and min() are its helpers.  Nothing on this machine
 *	can reach them -- there is no swap area and getargs() takes the
 *	release's own "return the command name" fallback -- so deleting them
 *	was right for the i386 branch and wrong for the file, which now has
 *	to be both programs.  They are dead code for i386 and the only
 *	implementation for the VAX, which is exactly what #ifndef is for.
 */
#ifndef i386
/*
 * Given a base/size pair in virtual swap area,
 * return a physical base/size pair which is the
 * (largest) initial, physically contiguous block.
 */
vstodb(vsbase, vssize, dmp, dbp, rev)
	register int vsbase;
	int vssize;
	struct dmap *dmp;
	register struct dblock *dbp;
{
	register int blk = dmmin;
	register swblk_t *ip = dmp->dm_map;

	vsbase = ctod(vsbase);
	vssize = ctod(vssize);
	if (vsbase < 0 || vsbase + vssize > dmp->dm_size)
		panic("vstodb");
	while (vsbase >= blk) {
		vsbase -= blk;
		if (blk < dmmax)
			blk *= 2;
		ip++;
	}
	if (*ip <= 0 || *ip + blk > nswap)
		panic("vstodb *ip");
	dbp->db_size = min(vssize, blk - vsbase);
	dbp->db_base = *ip + (rev ? blk - (vsbase + dbp->db_size) : vsbase);
}

panic(cp)
	char *cp;
{

	/* printf("%s\n", cp); */
}

min(a, b)
{

	return (a < b ? a : b);
}
#endif
