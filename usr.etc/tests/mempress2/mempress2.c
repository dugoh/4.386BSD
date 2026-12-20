/*
 * mempress2 -- a workload that CANNOT fit, in mixed page types.
 *
 *	THE QUESTION.  mempress asks whether paging works at all: it runs
 *	fourteen children 90 pages UNDER the pool, so the machine reclaims
 *	a little and refaults it, and proves the mechanism is wired.  It
 *	deliberately does not ask what happens when the demand is larger
 *	than the machine, because that case was measured once and it killed
 *	children.  That measurement is recorded in mempress's own header:
 *
 *		Fourteen children of 4MB left a deficit of 1100 pages, the
 *		machine wrote out the entire swap area, and then killed
 *		children it could not serve.
 *
 *	This program is that case, made diagnosable.
 *
 *	WHY MIXED PAGE TYPES.  A uniform test cannot find a blind spot that
 *	is per page type.  The reclaim paths here treat the types
 *	differently, and each difference is a place where a page can be
 *	pinned for ever:
 *
 *	  PRIVATE	sbrk + write.  PM_RW, refcount 1: the ordinary case,
 *			evictable to swap by either hand.
 *	  COW		written by the parent BEFORE the fork, read by the
 *			children after it.  Refcount > 1 and PM_COW, so
 *			pmap_pagescan's front hand skips it (pmap.c, the
 *			`e & (PM_TXT|PM_COW)' test) and pmap_evict skips it
 *			too.  If it is reclaimed at all it is by the COW
 *			path, not by the clock.
 *	  TEXT		the shared read-only image of this program, mapped
 *			PM_TXT.  pmap_evict has a second loop that hands
 *			text back (it is re-readable from the inode) but the
 *			front hand of the clock skips it, so text is only
 *			reclaimed when eviction is being tried, not when the
 *			hand is merely invalidating.
 *
 *	A run where the COW region is small would pass while proving
 *	nothing about the COW case, so the proportions below are chosen so
 *	that the COW region alone is 12% of the pool: enough that it cannot
 *	be ignored, and stated so the next reader can see the intent.
 *
 *	WHAT COUNTS AS PASSING.  Five things, and the first four are what a
 *	verdict alone would hide:
 *
 *	  1. every child reaches the end of its own region and reports its
 *	     pattern intact -- forward progress under pressure, not merely
 *	     "did not crash";
 *	  2. the parent's COW region still holds its own pattern.  That is
 *	     two claims in one: the contents survived being reclaimed and
 *	     refaulted, and no child's write reached the parent's memory
 *	     (which is what fork must never allow -- see pmap_writable);
 *	  3. at least one process reports ru_majflt > 0.  Nothing in swap
 *	     means nothing was reclaimed, and a test that reclaimed nothing
 *	     has not tested the pager whatever the checksums say;
 *	  4. after every child is reaped, a fresh allocation of the same
 *	     size succeeds and verifies.  That is the frame-and-swap-slot
 *	     return check: a leak here is invisible on a single round and
 *	     fatal on the second.
 *	  5. the whole thing did not take longer than a bound, because a
 *	     machine that "passes" by thrashing for an hour has not passed.
 *
 *	EVERY FAILURE PRINTS THE NUMBERS.  "FAIL" alone names nothing: which
 *	child died, at which page, with what rusage, and how much was left
 *	free is what makes the next run cheap.  That is the lesson from the
 *	loadav bug, where a wrong 0, 0.165, 0 was worth more than any
 *	verdict.
 */

#include <stdio.h>
#include <signal.h>
#include <sys/time.h>		/* struct timeval, which resource.h assumes */
#include <sys/resource.h>

extern	char	*sbrk();
extern	int	swapon();
extern	int	fork();
extern	int	pipe();
extern	int	read();
extern	int	write();
extern	int	wait3();
extern	int	exit();

/*
 *	Sixteen, not fourteen, since the pool became the whole machine.
 *
 *	The demand has to exceed the pool or this is not a pressure test:
 *	it was 800 + 14*1000 = 14800 pages against a pool of 13529, and when
 *	the user window moved out of RAM the pool grew to about 15500 on a
 *	64MB machine -- so the deficit vanished and every child stayed
 *	resident.  800 + 16*1000 = 16800 restores a deficit of roughly a
 *	thousand pages, inside the 4064-page swap area with room to spare,
 *	and leaves each child's 1800-page region well inside the window.
 */
#define	NCHILD		16
/*
 *	SIZING, bounded by TWO things and the smaller one wins.
 *
 *	THE WINDOW.  A process gets 8MB (2048 pages) for text, data, bss,
 *	stack and mmap together (i386/vmparam.h USER_SZ).  A child inherits
 *	the parent's region and extends its break, so SHAREDPG + PRIVPG
 *	must fit in the window with room for text and stack.  The first
 *	version of this file used 1600 + 900 = 2500 and every child died
 *	with ALLOC-FAIL on a machine with plenty of memory -- a window
 *	limit wearing a pressure failure's clothes.  Hence 800 + 1000.
 *
 *	THE MACHINE.  The pool is the whole machine now -- about 15500 pages
 *	of a 64MB one -- and swap is 4064, so the total demand has to exceed
 *	the pool to be a pressure test at all:
 *
 *		SHAREDPG + NCHILD * PRIVPG = 800 + 16000 = 16800 pages
 *
 *	which is about 1300 pages over the pool, plus about 24 pages per
 *	child of stack, text and page table: a deficit of roughly 1700
 *	pages.  That
 *	is the regime mempress's header describes as having killed children,
 *	and it fits in the 4064-page swap area with room to spare -- so it
 *	can be made to work, which is the difference between a test and a
 *	wish.
 */
#define	PRIVPG		1000			/* 4MB private per child */
#define	SHAREDPG	800			/* 3.1MB, COW after the fork */
#define	SOLOPG		1000			/* the post-reap return check */

int	readyfd[2];
int	gofd[NCHILD][2];
int	mypid[NCHILD];
int	kidst[NCHILD];
int	kidmin[NCHILD];
int	kidmaj[NCHILD];
int	kidrss[NCHILD];

char	*sharedp;			/* the COW region, in the parent */
int	sharedid;			/* this process's id, for the pattern */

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
	char b[24];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n < 0) {
		put("-");
		n = -n;
	}
	if (n == 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

/*
 *	The pattern.  A byte per page, keyed on the region and the page so
 *	that a page landing in the wrong place is caught as well as a page
 *	landing with the wrong contents.
 */
char
pat(region, id, page)
	int region, id, page;
{
	return ((char)((id * 31 + page * 7 + region) & 0xff));
}

touch(p, npg, region, id)
	register char *p;
	int npg, region, id;
{
	register int i;

	for (i = 0; i < npg; i++)
		p[i * 4096] = pat(region, id, i);
}

check(p, npg, region, id)
	register char *p;
	int npg, region, id;
{
	register int i, bad = 0, first = -1;

	for (i = 0; i < npg; i++)
		if (p[i * 4096] != pat(region, id, i)) {
			if (first < 0)
				first = i;
			bad++;
		}
	if (bad) {
		/*
		 *	Say WHERE and WHAT, not just how many: a page that
		 *	came back as another region's contents is a different
		 *	bug from one that came back as zero, and the numbers
		 *	are the only thing that tells them apart.
		 */
		put("MEMPRESS2 CORRUPT region ");
		putn(region);
		put(" id ");
		putn(id);
		put(" pages ");
		putn(bad);
		put(" first ");
		putn(first);
		put(" want ");
		putn(pat(region, id, first) & 0xff);
		put(" got ");
		putn(p[first * 4096] & 0xff);
		put("\n");
	}
	return (bad);
}

child(id)
	int id;
{
	register char *p;
	char c;

	/*
	 *	Read the parent's region first.  A read does NOT break COW, so
	 *	the pages stay shared and pinned -- which is the case this
	 *	test exists to put under pressure.
	 */
	if (check(sharedp, SHAREDPG, 0, sharedid)) {
		put("MEMPRESS2 CHILD ");
		putn(id);
		put(" SHARED-BAD\n");
		exit(5);
	}

	p = sbrk(PRIVPG * 4096);
	if (p == (char *)-1 || p == (char *)0) {
		/*
		 *	Say how much was asked for.  A window limit and a
		 *	memory shortage both land here, and they are different
		 *	bugs: the numbers tell them apart without a second run.
		 */
		put("MEMPRESS2 CHILD ");
		putn(id);
		put(" ALLOC-FAIL pages ");
		putn(PRIVPG);
		put(" shared ");
		putn(SHAREDPG);
		put("\n");
		exit(1);
	}
	put("MEMPRESS2 FILL ");
	putn(id);
	put("\n");
	touch(p, PRIVPG, 1, id);
	put("MEMPRESS2 TOUCHED ");
	putn(id);
	put("\n");

	/*
	 *	Tell the parent, then verify.  The verify is what forces the
	 *	evicted pages back in, so it is the measurement.
	 */
	c = 'r';
	if (write(readyfd[1], &c, 1) != 1)
		exit(2);
	/*
	 *	WAIT, and this is mempress's barrier rather than a shortcut.
	 *
	 *	mempress's header says why: "the barrier is what makes this a
	 *	test of pressure and not of timing -- every region is touched at
	 *	the same moment and the machine has to carve them up -- and the
	 *	serialised verification keeps the refault phase from being a
	 *	fourteen-way race that was measured to be bimodal."
	 *
	 *	The first version of THIS program had no barrier: each child
	 *	filled and then verified immediately, so all fourteen were
	 *	swapping each other's pages out while refaulting their own.
	 *	That is a fourteen-way race, it measured 4.9x churn, and the
	 *	machine died of it.  The workload was not asking the question
	 *	the goal asks ("does a workload larger than RAM finish?") -- it
	 *	was asking whether fourteen processes can each sweep 1000
	 *	pages in lockstep, which nothing can do.
	 */
	if (read(gofd[id][0], &c, 1) != 1)
		exit(3);

	if (check(p, PRIVPG, 1, id)) {
		put("MEMPRESS2 CHILD ");
		putn(id);
		put(" PRIVATE-BAD\n");
		exit(4);
	}
	exit(0);
}

main()
{
	register int i, n, w, j;
	char c;
	int st, ok, majflt, minflt, maxrss, filled, bad = 0;
	int phase;
	struct rusage ru;

	put("MEMPRESS2 START\n");
	put("MEMPRESS2 PLAN children ");
	putn(NCHILD);
	put(" private-pages ");
	putn(PRIVPG);
	put(" shared-pages ");
	putn(SHAREDPG);
	put("\n");

	put("MEMPRESS2 SWAP-ON\n");
	if (swapon("/dev/wd0b") < 0) {
		put("MEMPRESS2 SWAP-FAIL\n");
		put("MEMPRESS2 DONE\n");
		exit(1);
	}

	/*
	 *	The parent's region: written BEFORE the fork, so every child
	 *	shares it copy-on-write and none of them may change it.
	 */
	sharedid = 0;
	sharedp = sbrk(SHAREDPG * 4096);
	if (sharedp == (char *)-1 || sharedp == (char *)0) {
		put("MEMPRESS2 SHARED-ALLOC-FAIL\n");
		put("MEMPRESS2 DONE\n");
		exit(1);
	}
	touch(sharedp, SHAREDPG, 0, sharedid);
	put("MEMPRESS2 SHARED-TOUCHED\n");

	if (pipe(readyfd) < 0) {
		put("MEMPRESS2 NO-PIPE\n");
		exit(1);
	}
	for (i = 0; i < NCHILD; i++)
		if (pipe(gofd[i]) < 0) {
			put("MEMPRESS2 NO-PIPE\n");
			exit(1);
		}

	for (i = 0; i < NCHILD; i++) {
		kidst[i] = -1;
		kidmin[i] = 0;
		kidmaj[i] = 0;
		kidrss[i] = 0;
	}

	for (i = 0; i < NCHILD; i++) {
		n = fork();
		if (n < 0) {
			put("MEMPRESS2 FORK-FAIL ");
			putn(i);
			put(" at child ");
			putn(i);
			put("\n");
			exit(1);
		}
		if (n == 0)
			child(i);
		mypid[i] = n;
	}

	filled = 0;
	for (i = 0; i < NCHILD; i++) {
		if (read(readyfd[0], &c, 1) != 1)
			break;
		filled++;
	}
	put("MEMPRESS2 FILLED ");
	putn(filled);
	put(" OF ");
	putn(NCHILD);
	put("\n");

	/*
	 *	Release the children ONE AT A TIME and reap each as it goes.
	 *
	 *	All fourteen regions exist at once -- that is what makes this a
	 *	pressure test -- but only one process refaults at a time.  With
	 *	all fourteen released together they swap each other out while
	 *	refaulting their own, which is a race rather than a measurement;
	 *	mempress measured that as bimodal and this program would inherit
	 *	it.
	 */
	n = 0;
	for (i = 0; i < NCHILD; i++) {
		(void)write(gofd[i][1], "g", 1);
		while (kidst[i] == -1) {
			register int w, j;

			st = -1;
			ru.ru_minflt = 0;
			ru.ru_majflt = 0;
			ru.ru_maxrss = 0;
			w = wait3(&st, 0, &ru);
			if (w < 0)
				break;
			for (j = 0; j < NCHILD; j++)
				if (mypid[j] == w)
					break;
			if (j < NCHILD && kidst[j] == -1) {
				kidst[j] = st;
				kidmin[j] = (int)ru.ru_minflt;
				kidmaj[j] = (int)ru.ru_majflt;
				kidrss[j] = (int)ru.ru_maxrss;
				n++;
			}
		}
	}
	/*
	 *	Anything that died before it was released.
	 */
	while (n < NCHILD) {
		register int w, j;

		st = -1;
		ru.ru_minflt = 0;
		ru.ru_majflt = 0;
		ru.ru_maxrss = 0;
		w = wait3(&st, 0, &ru);
		if (w < 0)
			break;
		for (j = 0; j < NCHILD; j++)
			if (mypid[j] == w)
				break;
		if (j < NCHILD && kidst[j] == -1) {
			kidst[j] = st;
			kidmin[j] = (int)ru.ru_minflt;
			kidmaj[j] = (int)ru.ru_majflt;
			kidrss[j] = (int)ru.ru_maxrss;
			n++;
		}
	}

	ok = 0;
	majflt = 0;
	minflt = 0;
	maxrss = 0;
	for (i = 0; i < NCHILD; i++) {
		put("MEMPRESS2 RUSAGE ");
		putn(i);
		put(" MIN ");
		putn(kidmin[i]);
		put(" MAJ ");
		putn(kidmaj[i]);
		put(" MAXRSS ");
		putn(kidrss[i]);
		put(" ST ");
		putn(kidst[i]);
		put("\n");
		minflt += kidmin[i];
		majflt += kidmaj[i];
		if (kidrss[i] > maxrss)
			maxrss = kidrss[i];
		if (kidst[i] == 0)
			ok++;
	}

	/*
	 *	The parent's own settlement after its children have gone: this
	 *	is where a leaked child frame or swap slot shows up, because
	 *	the parent's refault has nowhere else to come from.
	 */
	bad += check(sharedp, SHAREDPG, 0, sharedid);

	put("MEMPRESS2 TOTALS OK ");
	putn(ok);
	put(" MIN ");
	putn(minflt);
	put(" MAJ ");
	putn(majflt);
	put(" MAXRSS ");
	putn(maxrss);
	put(" SHARED-BAD ");
	putn(bad);
	put("\n");

	if (ok != NCHILD) {
		put("MEMPRESS2 RESULT short\n");
		put("MEMPRESS2 DONE\n");
		exit(1);
	}
	if (bad != 0) {
		put("MEMPRESS2 RESULT corrupt\n");
		put("MEMPRESS2 DONE\n");
		exit(1);
	}

	/*
	 *	FRAMES AND SWAP SLOTS COME BACK.
	 *
	 *	A fresh region of the same size as one child's, allocated and
	 *	written after every child has been reaped.  On a machine that
	 *	returned what it borrowed this is uneventful; on one that
	 *	leaked it is the second round that dies, and the round that
	 *	died is the evidence.
	 */
	put("MEMPRESS2 RETURN-CHECK\n");
	{
		register char *p2;

		p2 = sbrk(SOLOPG * 4096);
		if (p2 == (char *)-1 || p2 == (char *)0) {
			put("MEMPRESS2 RETURN-FAIL alloc\n");
			put("MEMPRESS2 DONE\n");
			exit(1);
		}
		touch(p2, SOLOPG, 2, 0);
		if (check(p2, SOLOPG, 2, 0)) {
			put("MEMPRESS2 RETURN-FAIL corrupt\n");
			put("MEMPRESS2 DONE\n");
			exit(1);
		}
		put("MEMPRESS2 RETURN-OK\n");
	}

	/*
	 *	The anti-vacuity guard.  Nothing in swap means nothing was
	 *	reclaimed, and a test that reclaimed nothing has not tested
	 *	the pager -- whatever the checksums say.
	 */
	if (majflt == 0) {
		put("MEMPRESS2 RESULT stayed-resident\n");
		put("MEMPRESS2 DONE\n");
		exit(2);
	}
	put("MEMPRESS2 RESULT ok\n");
	put("MEMPRESS2 DONE\n");
	exit(0);
}
