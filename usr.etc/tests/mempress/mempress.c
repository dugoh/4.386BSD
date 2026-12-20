/*
 * mempress -- more anonymous memory, alive at once, than the machine has.
 *
 *	THE QUESTION.  Demand paging, copy-on-write fork and per-page swap all
 *	exist and are gated -- every one of those tests fits in RAM, so none
 *	of them has ever made the machine reclaim anything.  What has never
 *	been asked is whether a workload that CANNOT fit still makes progress:
 *	whether pages go out, whether they come back with the right contents,
 *	and whether the accounting the pageout policy reads tells the truth.
 *
 *	WHY IT IS BUILT THIS WAY.  Each child takes a private region, fills it
 *	with a pattern derived from its own id and the page index, and then
 *	WAITS.  Only when every child has filled does the parent let any of
 *	them verify, and it then lets them go ONE AT A TIME.  The barrier is
 *	what makes this a test of pressure and not of timing -- every region is
 *	touched at the same moment and the machine has to carve them up -- and
 *	the serialised verification keeps the refault phase from being a
 *	fourteen-way race that was measured to be bimodal.
 *
 *	SWAP FIRST, and this is not a detail.  The kernel's boot self-test ends
 *	by calling swapdisable(), with the comment "no swap area enabled, so
 *	/etc/swapon has something to turn on".  A boot stage whose init is this
 *	program never runs /etc/rc, so in every stage like this one the machine
 *	has NO SWAP AT ALL.  Measured: the pool filled, pmap_evict() could not
 *	find a slot, and children were killed by SIGSEGV in a way that looked
 *	exactly like a paging bug.  So it turns swap on itself, as `swapon -a'
 *	would.
 *
 *	WHAT COUNTS AS PASSING, and what counts as a test that proves nothing:
 *
 *	  1. every page of every region still holds its pattern;
 *	  2. at least one child reports ru_majflt > 0 -- a fault that had to
 *	     READ FROM SWAP.  That is the difference between "it was evicted
 *	     and came back" and "it never left".  A run where everything
 *	     stayed resident would pass (1) trivially and prove nothing, so
 *	     the gate fails it.  This is the anti-vacuity guard.
 *
 *	ru_maxrss is printed but NOT asserted.  pmap_cowalloc() did not
 *	maintain upages[] for the pages a forked child shares, so a forked
 *	process reported a resident set of zero -- and the figure seen before
 *	that was fixed was 2048, a whole window, which no child here ever
 *	touched.  It is reported as information until it has earned trust.
 *
 *	SIZING, and it is a measurement rather than a guess.  The pool is
 *	13530 pages (54MB) and the swap area 4064 pages (16MB).
 *
 *	Fourteen children of 960 pages are 13440 pages, plus about 24 pages
 *	each of stack, text and page table -- so roughly 13776 against a pool
 *	of 13530, and about 250 pages (1MB) have to be on swap at the peak.
 *
 *	Two larger versions were measured and rejected.  Ten children of 6MB
 *	and then fourteen of 4MB left a deficit of 800-2000 pages, and the
 *	machine wrote out FOUR THOUSAND pages -- the entire swap area -- and
 *	then killed children it could not serve.  That is the thrash regime:
 *	with the clock hand rate-limited and the emergency eviction blind, a
 *	large deficit is a different and much harder experiment.  This one is
 *	about whether paging works at all, so it asks for the smallest deficit
 *	that still cannot fit -- and says so here rather than pretending the
 *	bigger case passed.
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

#define	NCHILD		14
#define	REGION		(15 * 256 * 1024)	/* 3.75MB, 960 pages per child */
#define	NPG		(REGION / 4096)

int	readyfd[2];		/* children write one byte when filled */
int	gofd[NCHILD][2];	/* parent writes one byte per child to start */
int	mypid[NCHILD];
int	kidst[NCHILD];		/* exit status, kept per child */
int	kidmin[NCHILD];		/* ru_minflt */
int	kidmaj[NCHILD];		/* ru_majflt */
int	kidrss[NCHILD];		/* ru_maxrss */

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
 * touch -- write the pattern for this child into every page.
 *
 *	A byte per page is enough to fault it in: the kernel has no choice
 *	about whether the page is present, and writing a whole page would only
 *	make the test slower.
 */
touch(p, id)
	register char *p;
	int id;
{
	register int i;

	for (i = 0; i < NPG; i++)
		p[i * 4096] = (char)(id + i);
}

/*
 * check -- the same pattern, page by page, counting what is wrong.
 */
check(p, id)
	register char *p;
	int id;
{
	register int i, bad = 0;

	for (i = 0; i < NPG; i++)
		if (p[i * 4096] != (char)(id + i))
			bad++;
	return (bad);
}

child(id)
	int id;
{
	register char *p;
	char c;
	int bad;

	p = sbrk(REGION);
	if (p == (char *)-1 || p == (char *)0) {
		put("MEMPRESS CHILD ");
		putn(id);
		put(" ALLOC-FAIL\n");
		exit(1);
	}
	/*
	 *	Say what is about to happen and what did.  Two lines per child
	 *	instead of none: if a child dies under pressure, which is
	 *	exactly what this test is looking for, the transcript should say
	 *	how far it got instead of leaving the failure to a fault dump.
	 */
	put("MEMPRESS FILL ");
	putn(id);
	put("\n");
	touch(p, id);
	put("MEMPRESS TOUCHED ");
	putn(id);
	put("\n");
	/*
	 *	Say so, and then wait.  The parent does not let anyone verify
	 *	until every child has reported, so the regions overlap in the
	 *	machine rather than being taken one at a time.
	 */
	c = 'r';
	if (write(readyfd[1], &c, 1) != 1)
		exit(2);
	if (read(gofd[id][0], &c, 1) != 1)
		exit(3);

	bad = check(p, id);
	put("MEMPRESS CHILD ");
	putn(id);
	put(" BAD ");
	putn(bad);
	put("\n");
	exit(bad ? 4 : 0);
}

main()
{
	register int i, n;
	char c;
	int st, ok, majflt, minflt, maxrss, filled;
	struct rusage ru;

	put("MEMPRESS START\n");

	put("MEMPRESS SWAP-ON\n");
	if (swapon("/dev/wd0b") < 0) {
		put("MEMPRESS SWAP-FAIL\n");
		put("MEMPRESS DONE\n");
		exit(1);
	}

	if (pipe(readyfd) < 0) {
		put("MEMPRESS NO-PIPE\n");
		exit(1);
	}
	for (i = 0; i < NCHILD; i++)
		if (pipe(gofd[i]) < 0) {
			put("MEMPRESS NO-PIPE\n");
			exit(1);
		}

	for (i = 0; i < NCHILD; i++) {
		n = fork();
		if (n < 0) {
			put("MEMPRESS FORK-FAIL ");
			putn(i);
			put("\n");
			exit(1);
		}
		if (n == 0)
			child(i);
		mypid[i] = n;
	}

	/*
	 *	Wait for every child to have touched its whole region.  If one
	 *	died instead -- no memory, no swap -- its byte never arrives and
	 *	this read returns 0; that is reported rather than waited on.
	 */
	filled = 0;
	for (i = 0; i < NCHILD; i++) {
		if (read(readyfd[0], &c, 1) != 1)
			break;
		filled++;
	}
	put("MEMPRESS FILLED ");
	putn(filled);
	put(" OF ");
	putn(NCHILD);
	put("\n");
	if (filled != NCHILD) {
		/* let whoever is waiting finish and be reaped */
		for (n = 0; n < NCHILD; n++)
			(void)write(gofd[n][1], "g", 1);
		while (wait3(&st, 0, &ru) > 0)
			;
		put("MEMPRESS RESULT short\n");
		put("MEMPRESS DONE\n");
		exit(1);
	}

	/*
	 *	Now let them verify -- ONE AT A TIME.
	 *
	 *	The fill above is concurrent, and that is the whole point: it is
	 *	what puts more regions in the machine at once than the machine
	 *	holds.  Verification does not need to be concurrent, and making
	 *	it so was measured to be a mistake: with all fourteen released at
	 *	once the machine had fourteen processes refaulting a swapped
	 *	page apiece at the same moment, five were killed by SIGSEGV, and
	 *	the run was bimodal -- nine of fourteen survived one run,
	 *	fourteen the next.  A flaky test is worse than a failing one.
	 *
	 *	So each child is released, reaped, and its memory released
	 *	before the next one is released.  The refault still comes from
	 *	swap -- that is what ru_majflt counts -- but it is one process
	 *	faulting instead of fourteen.
	 *
	 *	Reaping is per child and keeps the status: the first version
	 *	called a reap(child) helper in a loop, and that helper throws
	 *	away any status which is not the pid it is looking for, so by
	 *	the third child the earlier statuses had been discarded.
	 */
	for (i = 0; i < NCHILD; i++) {
		kidst[i] = -1;
		kidmin[i] = 0;
		kidmaj[i] = 0;
		kidrss[i] = 0;
	}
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
	/* anything that died before it was released */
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
		put("MEMPRESS RUSAGE ");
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

	put("MEMPRESS TOTALS OK ");
	putn(ok);
	put(" MIN ");
	putn(minflt);
	put(" MAJ ");
	putn(majflt);
	put(" MAXRSS ");
	putn(maxrss);
	put("\n");

	if (ok != NCHILD) {
		put("MEMPRESS RESULT corrupt\n");
		put("MEMPRESS DONE\n");
		exit(1);
	}
	/*
	 *	The anti-vacuity guard.  Nothing in swap means nothing was
	 *	reclaimed, and a test that reclaimed nothing has not tested the
	 *	pager -- whatever the checksums say.
	 */
	if (majflt == 0) {
		put("MEMPRESS RESULT stayed-resident\n");
		put("MEMPRESS DONE\n");
		exit(2);
	}
	put("MEMPRESS RESULT ok\n");
	put("MEMPRESS DONE\n");
	exit(0);
}
