/*
 * chk_libc -- the seven portable libc functions that were missing.
 *
 *	ffs, valloc, ualarm, siglist, scandir, telldir, seekdir.  Each is an
 *	upstream file copied into libc/portable/, and runner.sh globs that
 *	directory into libc.a, so there is no build wiring to check -- what
 *	needs checking is that they LINK and that they do what they say.
 *
 *	Every case prints its own line before testing, so a hang or a bad
 *	return names itself rather than leaving a boot log that ends abruptly.
 *
 *	siglist is the one that could not be tested before: sys_siglist was
 *	declared extern in psignal.c and defined nowhere, so psignal() was in
 *	libc and could not link.  Nothing called it, so nothing noticed.
 */

/*
 *	Order matters and the compiler says so: sys/dir.h declares struct
 *	direct with u_long and u_short, which come from sys/types.h.  Without
 *	it, the first line of the struct is a syntax error -- measured, and it
 *	is what this file failed its first build on.
 */
#include <sys/types.h>
#include <stdio.h>
#include <signal.h>
#include <sys/dir.h>
#include <sys/time.h>

extern	int	ffs();
extern	char	*valloc();
extern	int	ualarm();
extern	int	alarm();
extern	int	getpagesize();
extern	int	scandir();
extern	int	alphasort();
/*
 *	Nothing is declared here for opendir, readdir, telldir, seekdir or
 *	closedir: sys/dir.h declares all five, and redeclaring them is a
 *	error, not a warning -- "line 39: redeclaration of closedir", because
 *	dir.h has it void and this file had it int.
 */
extern	int	strcmp();
extern	char	*sys_siglist[];
extern	void	exit();

int	bad;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	long n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

chk(what, cond, got)
	char *what;
	int cond, got;
{
	if (!cond) {
		put("CHK_LIBC WRONG ");
		put(what);
		put(" (got ");
		putn(got);
		put(")\n");
		bad++;
	}
}

/*
 * t_ffs -- first set bit, one-based.  ffs(0) is 0, not 1.
 */
t_ffs()
{
	put("case ffs\n");
	chk("ffs(0)", ffs(0) == 0, ffs(0));
	chk("ffs(1)", ffs(1) == 1, ffs(1));
	chk("ffs(2)", ffs(2) == 2, ffs(2));
	chk("ffs(0x100)", ffs(0x100) == 9, ffs(0x100));
	chk("ffs(0x00800000)", ffs(0x00800000) == 24, ffs(0x00800000));
}

/*
 * t_valloc -- page aligned, and usable memory.
 *
 *	The alignment is the whole point; a valloc that returned plain
 *	malloc would pass a "not NULL" check and fail every caller that
 *	needs a page boundary.
 *
 *	The write test uses valloc(pagesize) and not valloc(1).  valloc
 *	over-allocates by pagesize-1 and returns the first aligned address
 *	at or after the block, so for a request of N the usable bytes run
 *	from the returned pointer for at least N -- but the block ENDS at
 *	malloc's end, which for N=1 leaves no room to write p[pagesize-1].
 *	Writing a whole page needs a whole page asked for.
 */
t_valloc()
{
	char *p;
	int pg;

	put("case valloc\n");
	pg = getpagesize();
	chk("getpagesize plausible", pg >= 512 && pg <= 65536, pg);
	if (pg < 512 || pg > 65536)
		return;

	p = valloc(1);
	chk("valloc(1) non-NULL", p != (char *)0, (int)p);
	if (p != (char *)0)
		chk("valloc(1) aligned", ((int)p % pg) == 0, (int)p % pg);

	p = valloc(pg);
	chk("valloc(pg) non-NULL", p != (char *)0, (int)p);
	if (p == (char *)0)
		return;
	chk("valloc(pg) aligned", ((int)p % pg) == 0, (int)p % pg);
	/*
	 * Write through it.  An aligned pointer into memory that was not
	 * really allocated would pass the modulo test and die here, which is
	 * a better failure than a silent one.
	 */
	p[0] = 'A';
	p[pg-1] = 'Z';
	chk("valloc(pg) writable", p[0] == 'A' && p[pg-1] == 'Z', p[0]);
}

/*
 * t_ualarm -- sets ITIMER_REAL, returns what was left of the old alarm.
 *
 *	Anything already pending is cleared first, so the "first call returns
 *	0" check measures this call and not whatever ran before main().
 */
t_ualarm()
{
	int prev;

	put("case ualarm\n");
	(void)alarm(0);
	prev = ualarm(500000, 0);
	chk("ualarm first returns 0", prev == 0, prev);
	prev = ualarm(0, 0);
	chk("ualarm cancel returns >0", prev > 0, prev);
	prev = ualarm(0, 0);
	chk("ualarm after cancel returns 0", prev == 0, prev);
}

/*
 * t_siglist -- the table psignal() reads.
 *
 *	Checked against the signal numbers this port defines, not against the
 *	wording: the strings are upstream's and their exact text is not the
 *	contract.  What matters is that the table is indexed by the same
 *	numbers the kernel delivers, so SIGKILL's entry must not be SIGSEGV's
 *	and neither may be NULL.
 */
t_siglist()
{
	put("case siglist\n");
	chk("sys_siglist[SIGHUP]", sys_siglist[SIGHUP] != (char *)0,
	    (int)sys_siglist[SIGHUP]);
	chk("sys_siglist[SIGKILL]", sys_siglist[SIGKILL] != (char *)0,
	    (int)sys_siglist[SIGKILL]);
	chk("sys_siglist[NSIG-1]", sys_siglist[NSIG-1] != (char *)0,
	    (int)sys_siglist[NSIG-1]);
	chk("KILL and SEGV differ",
	    strcmp(sys_siglist[SIGKILL], sys_siglist[SIGSEGV]) != 0, 0);
	chk("HUP and INT differ",
	    strcmp(sys_siglist[SIGHUP], sys_siglist[SIGINT]) != 0, 0);
}

/*
 * t_scandir -- a sorted name list, and the two entries every directory has.
 */
t_scandir()
{
	struct direct **names;
	register int n, i, ok;

	put("case scandir\n");
	names = (struct direct **)0;
	n = scandir("/", &names, 0, alphasort);
	chk("scandir(/) > 0", n > 0, n);
	if (n <= 0) {
		put("CHK_LIBC SKIP scandir-empty\n");
		return;
	}
	chk("scandir sets the list", names != (struct direct **)0, (int)names);

	ok = 0;
	for (i = 0; i < n; i++)
		if (names[i]->d_name[0] == '.' &&
		    names[i]->d_name[1] == 0)
			ok = 1;
	chk("scandir finds .", ok, 0);

	/*
	 * Sorted: every name must be <= the next.  A scandir that ignored
	 * dcomp would return directory order, which on a freshly written
	 * directory can look sorted by luck -- so the check is the ordering
	 * of the whole list, not of one pair.
	 */
	for (i = 1; i < n; i++)
		if (strcmp(names[i-1]->d_name, names[i]->d_name) > 0) {
			put("CHK_LIBC WRONG scandir unsorted at ");
			putn(i);
			put(" (");
			put(names[i-1]->d_name);
			put(" > ");
			put(names[i]->d_name);
			put(")\n");
			bad++;
			break;
		}
}

/*
 * t_telldir -- a cookie that seekdir() accepts, and lands on the same name.
 *
 *	The round trip is the assertion.  telldir returning a number nobody
 *	can seek to would pass any check that only looked at its type.
 *
 *	telldir is the position of the NEXT entry, not of the one just read:
 *	readdir advances dd_loc past the entry before returning it, and
 *	telldir computes lseek() - dd_size + dd_loc.  So the name to compare
 *	against is the one read AFTER taking the position.  Measured -- the
 *	first version of this compared the entry before it and failed with
 *	"seekdir wanted bin got dev", which is a test off by one, not a
 *	library bug.
 */
t_telldir()
{
	DIR *dp;
	struct direct *d;
	long pos;
	char keep[MAXNAMLEN + 1];
	register char *cp1, *cp2;
	register int i;

	put("case telldir\n");
	dp = opendir("/");
	chk("opendir(/)", dp != (DIR *)0, (int)dp);
	if (dp == (DIR *)0) {
		put("CHK_LIBC SKIP telldir-no-dir\n");
		return;
	}
	/* Walk a few entries so the position is not the start. */
	for (i = 0; i < 3; i++)
		if (readdir(dp) == (struct direct *)0)
			break;

	pos = telldir(dp);

	/* The entry AT pos, which is the one the round trip must return. */
	d = readdir(dp);
	if (d == (struct direct *)0) {
		put("CHK_LIBC SKIP telldir-no-entries\n");
		(void)closedir(dp);
		return;
	}
	cp1 = keep;
	cp2 = d->d_name;
	while ((*cp1++ = *cp2++) != 0)
		;

	/* Move on, then come back. */
	(void)readdir(dp);
	(void)readdir(dp);
	seekdir(dp, pos);

	d = readdir(dp);
	chk("readdir after seekdir", d != (struct direct *)0, (int)d);
	if (d != (struct direct *)0) {
		cp1 = keep;
		cp2 = d->d_name;
		while (*cp1 && *cp1 == *cp2) {
			cp1++;
			cp2++;
		}
		chk("seekdir landed on the same name", *cp1 == 0 && *cp2 == 0,
		    (int)d);
		if (*cp1 != 0) {
			put("CHK_LIBC WRONG seekdir wanted ");
			put(keep);
			put(" got ");
			put(d->d_name);
			put("\n");
		}
	}
	(void)closedir(dp);
}

main()
{
	put("CHK_LIBC START\n");
	t_ffs();
	t_valloc();
	t_ualarm();
	t_siglist();
	t_scandir();
	t_telldir();
	if (bad) {
		put("CHK_LIBC BAD ");
		putn(bad);
		put("\n");
	} else
		put("CHK_LIBC OK\n");
	put("CHK_LIBC DONE\n");
	exit(0);
}
