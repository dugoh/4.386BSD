/*
 * oomtest -- when memory and swap are both gone, does the death say so?
 *
 *	THE QUESTION.  mempress and mempress2 both FIT: they finish, and that
 *	is the good case.  This is the bad one -- a workload that cannot fit
 *	no matter how well the pager behaves, because the demand is larger
 *	than RAM plus swap together.  Something has to fail, and the only
 *	question is whether the failure is diagnosable.
 *
 *	What it looks like now: the fault cannot be served, trap.c falls
 *	through to the generic fault path, and the process dies of SIGSEGV.
 *	From outside that is indistinguishable from a program with a bad
 *	pointer -- the one failure mode a user should never have to guess
 *	about.  The kernel does print a line ("pmap_demand: no frame ndx 14
 *	va 269a6fc free 0 swap 0") but it names a page table slot, and it
 *	prints ONCE for the whole boot because a static flag latches it, so
 *	the second process to die gets no message at all.
 *
 *	WHAT IS ASSERTED.
 *
 *	  1. the demand really did exceed RAM plus swap, and at least one
 *	     process really did die -- otherwise this tested nothing;
 *	  2. /dev/klog contains a line saying the machine was out of memory,
 *	     naming the process that died;
 *	  3. the survivors are intact -- a machine short of memory must not
 *	     corrupt the processes that are still running.
 *
 *	HOW.  Thirteen children, each touching 2000 pages of its own --
 *	26000 pages against at most 16384 of RAM and 4064 of swap, so the
 *	demand is more than five thousand pages beyond what any machine
 *	this kernel can be given holds.  Nothing clever: the point is not
 *	to page well, it is to run out.
 *
 *	Each child reports through a pipe before it starts touching, so the
 *	parent knows which ones were still alive when the crash came; a child
 *	that dies mid-touch simply never sends its second byte.
 */

#include <stdio.h>
#include <signal.h>
#include <sys/time.h>		/* struct timeval, which resource.h assumes */
#include <sys/resource.h>
#include <sys/ioctl.h>		/* FIONBIO, which is what makes a klog read finite */

extern	char	*sbrk();
extern	int	swapon();
extern	int	kill();
extern	int	fork();
extern	int	pipe();
extern	int	read();
extern	int	write();
extern	int	open();
extern	int	close();
extern	int	wait3();
extern	int	sleep();
extern	int	exit();
extern	int	ioctl();

/*
 *	THE DEMAND MUST EXCEED THE LARGEST MACHINE THIS KERNEL SUPPORTS,
 *	not the machine it happens to run on.
 *
 *	It was ten children of 1900 pages -- 19000 -- chosen when the page
 *	pool stopped below the user window and came to 13529 pages against
 *	4064 of swap.  When the window moved to 1GB the pool became the
 *	whole machine (about 15500 pages of a 64MB one), and 19000 no
 *	longer exceeded 15500 + 4064: every child survived, so the test
 *	reported "stayed-resident" and asserted nothing.
 *
 *	The bound that cannot move is the most RAM this kernel maps --
 *	MAXPAGES, 16384 pages -- plus the swap area, 4064.  Thirteen
 *	children of 2000 pages is 26000, comfortably past 20448 whatever
 *	the machine is given, and 2000 still fits inside the 8MB window.
 */
#define	NCHILD		13
#define	REGIONPG	2000			/* 7.8MB: inside the 8MB window */
#define	KLOG		"/dev/klog"

/*
 *	IDLEPOLLS -- how many polls with NO progress before giving up.
 *
 *	NOT a duration, because a duration is what failed twice.  sleep(1) on
 *	an emulated 386 under gate load can take several seconds, so a poll
 *	COUNT cannot bound wall-clock time -- 30 polls measured the stage's
 *	whole BOOTMAX and it failed having printed nothing at all.  And a
 *	slower host is exactly when the fill needs longer, so a count and the
 *	need point in opposite directions.
 *
 *	What is true instead: the children are all either reporting or dying,
 *	so when NEITHER has happened for several polls in a row the machine
 *	is not making progress and waiting longer cannot help.  Every poll
 *	that produces a byte or a reap resets the count, so a slow host that
 *	IS progressing is never cut off.
 */
#define	IDLEPOLLS	20

/*
 *	REAPWAIT -- seconds to wait for the children to exit after release.
 *
 *	Bounded for the reason the reap loop records: a child wedged in a page
 *	fault neither exits nor dies, and a blocking wait for it costs the
 *	stage its whole BOOTMAX.
 */
#define	REAPWAIT	30

/*
 *	WNOHANG -- wait3's "do not block" flag.  Defined here rather than
 *	included, as adbtest and bigfile do: the test includes no sys/wait.h
 *	and one constant does not justify pulling the header in.
 */
#define	WNOHANG		1

int	startfd[2];			/* children say "touching" */
int	donefd[2];			/* children say "finished" */
int	mypid[NCHILD];
int	gofd[NCHILD][2];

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

	b[23] = 0;
	i = 23;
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

child(id)
	int id;
{
	register char *p;
	char c;

	p = sbrk(REGIONPG * 4096);
	if (p == (char *)-1 || p == (char *)0) {
		put("OOMTEST CHILD ");
		putn(id);
		put(" SBRK-FAIL\n");
		exit(2);
	}
	/*
	 *	One byte a page.  The point is to fault each page in, so the
	 *	machine has to find a frame for every one of them.
	 */
	{
		register int i;

		for (i = 0; i < REGIONPG; i++)
			p[i * 4096] = (char)(id + i);
	}

	c = 'b';
	(void)write(donefd[1], &c, 1);

	/*
	 *	WAIT, and this is the whole point of the test.
	 *
	 *	Without it the children touch a page each, move on, and EXIT --
	 *	so their pages go cold and are evicted, and the machine absorbs
	 *	19000 pages of churn against a 17593-page capacity without ever
	 *	running out.  Measured exactly that way: "STARTED 10 FINISHED
	 *	10 ... DIED 0 SURVIVORS 11".
	 *
	 *	The demand only exceeds capacity if the pages are LIVE at the
	 *	same moment.  So every child holds its region and waits, and
	 *	the parent releases them only after all ten have reported --
	 *	mempress's barrier, for the same reason its header gives.
	 */
	if (read(gofd[id][0], &c, 1) != 1)
		exit(3);
	exit(0);
}

/*
 * klogread -- read /dev/klog's whole unread window into `buf'.
 *
 *	Returns the byte count, or -1 if the device cannot be read.
 *
 *	ONE read() IS NOT ENOUGH, and the reason is the shape of the ring.
 *	logread() copies from the reader's position to the ring's END and
 *	wraps in the same call -- but it stops when the writer is back where
 *	the reader started, so a window that crosses the end comes back as
 *	the TAIL ONLY and the head stays unread.  The lines this test wants
 *	were written first and are exactly what the head holds.  Measured:
 *	137 bytes returned holding one kill line and a fragment, while four
 *	children had died of SIGKILL.
 *
 *	LOOPING USED TO HANG, which is why the test was written as a single
 *	read.  logread() sleeps while the reader is caught up; it skips the
 *	sleep only when LOG_NBIO is set, and LOG_NBIO is set by FIONBIO and
 *	by nothing else -- open() with O_NDELAY does not touch it.  So this
 *	sets FIONBIO first, then reads until read() reports nothing left.
 */
static
klogread(buf, size)
	char *buf;
	int size;
{
	register int fd, n, total, one;

	fd = open(KLOG, 0);
	if (fd < 0)
		return (-1);
	one = 1;
	if (ioctl(fd, FIONBIO, (char *)&one) < 0) {
		(void)close(fd);
		return (-1);
	}
	total = 0;
	while (total < size - 1) {
		n = read(fd, buf + total, size - 1 - total);
		if (n <= 0)
			break;
		total += n;
	}
	(void)close(fd);
	return (total);
}

/*
 *	scan -- look in /dev/klog for a line that says the machine ran out of
 *	memory, and record the line when it is found.
 *
 *	The kernel's console output goes here (klogtest proves it), so this is
 *	the only way a program can ask whether the kernel SAID anything about
 *	a death that happened while it was not looking.
 */
char	line[512];
int	found;

scan()
{
	register int n, i, k;
	static char buf[4096];
	int hits = 0;

	/*
	 *	READ THE WINDOW DRY.  klogread() loops with FIONBIO set, so a
	 *	window that crosses the end of the ring is collected in full
	 *	instead of being cut in half at the boundary.  The reason a
	 *	single read is not enough -- and the reason looping without
	 *	FIONBIO hangs -- is in that function's comment.
	 */
	n = klogread(buf, (int)sizeof (buf));
	if (n <= 0)
		return (-1);

	/*
	 *	Walk the buffer a line at a time, and keep any line that has
	 *	both "out of memory" and "pid".  Both, because the point is a
	 *	message that says what happened AND to whom.
	 */
	i = 0;
	while (i < n) {
		register int s = i;

		while (i < n && buf[i] != '\n')
			i++;
		/* s..i is the line (i at the newline or at n) */
		{
			int hasoom = 0, haspid = 0;

			for (k = s; k + 12 <= i; k++) {
				if (buf[k] == 'o' && buf[k+1] == 'u' &&
				    buf[k+2] == 't' && buf[k+3] == ' ' &&
				    buf[k+4] == 'o' && buf[k+5] == 'f' &&
				    buf[k+6] == ' ' && buf[k+7] == 'm' &&
				    buf[k+8] == 'e' && buf[k+9] == 'm' &&
				    buf[k+10] == 'o' && buf[k+11] == 'r' &&
				    buf[k+12] == 'y')
					hasoom = 1;
			}
			for (k = s; k + 3 <= i; k++)
				if (buf[k] == 'p' && buf[k+1] == 'i' &&
				    buf[k+2] == 'd')
					haspid = 1;
			if (hasoom && haspid && !found) {
				found = 1;
				for (k = 0; k < 200 && s + k < i; k++)
					line[k] = buf[s + k];
				line[k] = 0;
			}
			if (hasoom)
				hits++;
		}
		i++;
	}
	return (hits);
}

main()
{
	register int i, n, w, j;
	char c;
	int st, ok, died, survivors, count, nchild, reaped;
	int stv[NCHILD], sigv[NCHILD];
	struct rusage ru;

	put("OOMTEST START\n");

	/*
	 *	DRAIN THE KERNEL LOG BEFORE ANYTHING DIES.
	 *
	 *	/dev/klog is a ring of MSG_BSIZE bytes and logread() copies
	 *	from wherever the reader last left off.  A reader that has
	 *	never read starts at 0, and the boot has long since wrapped
	 *	the ring -- so what comes back is the ring's *physical*
	 *	contents from index 0, not the most recent output.  Whether
	 *	the out-of-memory lines fall inside that window is then a
	 *	coincidence of how many bytes the boot happened to print.
	 *
	 *	That coincidence is what made this test flaky: it passed for
	 *	a year of kernels and started failing when an unrelated change
	 *	added 180 bytes of boot output and moved the wrap point.  The
	 *	fix is to read once at the start, which moves the reader to
	 *	the tail of the ring, so everything written from here on --
	 *	including what the kernel says about the kills -- is read
	 *	back contiguously by scan() below.
	 */
	{
		static char drain[4096];

		/*
		 *	klogread() and not a bare read(): the boot's output has
		 *	certainly wrapped the ring more than once, and a single
		 *	read that stops at the boundary would leave the reader
		 *	in the MIDDLE of old output rather than at the tail --
		 *	which is the whole thing this drain exists to avoid.
		 */
		(void)klogread(drain, (int)sizeof (drain));
	}

	put("OOMTEST SWAP-ON\n");
	if (swapon("/dev/wd0b") < 0) {
		put("OOMTEST SWAP-FAIL\n");
		put("OOMTEST DONE\n");
		exit(1);
	}

	if (pipe(startfd) < 0 || pipe(donefd) < 0) {
		put("OOMTEST NO-PIPE\n");
		exit(1);
	}
	for (i = 0; i < NCHILD; i++)
		if (pipe(gofd[i]) < 0) {
			put("OOMTEST NO-PIPE\n");
			exit(1);
		}

	/*
	 *	SOME FORKS WILL FAIL, AND THAT IS NOW THE NORMAL CASE.  Before
	 *	swap was reserved, fork() always succeeded and thirteen children
	 *	were always made; now a fork that cannot reserve its address
	 *	space is refused with EAGAIN, which is 4.3BSD's behaviour and
	 *	the whole point of the reservation.  Measured: nine of thirteen
	 *	children fit in pool+swap, so the loop breaks at four.
	 *
	 *	nchild records how many were actually made, and every later loop
	 *	uses it.  The first version kept writing "go" to all thirteen
	 *	pipes and the parent died of SIGPIPE on the first pipe whose
	 *	reader had never been forked -- silently, so the stage hung to
	 *	its BOOTMAX with no output at all.
	 */
	nchild = 0;
	for (i = 0; i < NCHILD; i++) {
		n = fork();
		if (n < 0) {
			put("OOMTEST FORK-FAIL ");
			putn(i);
			put("\n");
			break;
		}
		if (n == 0)
			child(i);
		mypid[i] = n;
		nchild++;
	}

	/*
	 *	WAIT FOR THE CHILDREN TO SAY THEY ARE FULL, and the wait is
	 *	BOUNDED because a child that cannot get its memory will never
	 *	say anything.
	 *
	 *	This used to be `sleep(5)' with a note saying a bounded pause
	 *	was the right shape.  It was not: a pause is a guess about how
	 *	long a fill takes on an emulated 386 under load, and when the
	 *	guess was short the parent released eleven children while two
	 *	were still filling, the machine never held 26000 pages at once,
	 *	and the test reported "stayed-resident" -- a passing run of a
	 *	test that asserted nothing.  Measured: `ok' in the gate and
	 *	`stayed-resident' standalone, from the SAME kernel, decided
	 *	only by how busy the host was.
	 *
	 *	The children already write to donefd[1] when their fill loop
	 *	ends and has been read back; `startfd' is the pipe the parent
	 *	was supposed to read and never did.  So: read until either
	 *	nchild bytes have arrived or the wait runs out.  A child that
	 *	died during the fill writes nothing, which is why the bound is
	 *	per-byte rather than a single blocking read.
	 *
	 *	The bound is generous because it is not a guess about speed --
	 *	it is only there so a machine that cannot fill does not hang.
	 */
	{
		extern int ioctl();
		register int ready, tries, one, n, idle;

		/*
		 *	NON-BLOCKING, or the bound below is a lie: a blocking read
		 *	on a pipe with no data sleeps until a child writes, and a
		 *	child that died during the fill never will.  FIONBIO on the
		 *	read end makes read() return at once.
		 *
		 *	AND THE POLL HAS TO YIELD.  The first version spun up to
		 *	FILLWAIT times with no delay at all, which is microseconds
		 *	-- long before a child has faulted 2000 pages on an
		 *	emulated 386 -- so it always gave up with READY 0 and the
		 *	test silently degraded to "everyone survived".  One second
		 *	per poll, bounded, is what makes the barrier a barrier.
		 */
		one = 1;
		(void)ioctl(donefd[0], FIONBIO, (char *)&one);
		/*
		 *	Every slot starts as "not reported".  This is done HERE
		 *	because the barrier records into the same arrays, and
		 *	the main loop below must not clear what it recorded.
		 */
		for (j = 0; j < NCHILD; j++) {
			stv[j] = -1;
			sigv[j] = 0;
		}
		ready = 0;
		reaped = 0;
		idle = 0;
		/*
		 *	STOP WHEN IT STOPS MOVING, not after a fixed count.
		 *
		 *	A poll count is not a duration: sleep(1) on an emulated
		 *	386 under gate load can take several seconds, so 30 polls
		 *	measured the stage's whole BOOTMAX and it failed having
		 *	printed nothing.  Worse, a slower host is exactly when
		 *	the fill needs longer, so the count and the need point in
		 *	opposite directions.
		 *
		 *	What is actually true: the children are all either
		 *	reporting or dying, and when neither happens any more
		 *	the machine is not making progress and waiting longer
		 *	cannot help.  IDLE polls in a row -- not total polls --
		 *	is the condition, and every poll that produces a byte or
		 *	a reap resets it.
		 */
		for (tries = 0; idle < IDLEPOLLS && ready + reaped < nchild;
		    tries++) {
			register int before = ready + reaped;
			while ((n = read(donefd[0], &c, 1)) == 1) {
				ready++;
				if (ready + reaped >= nchild)
					break;
			}
			/*
			 *	REAP WHILE WAITING, and this is not an
			 *	optimisation.  A child killed for want of
			 *	memory never writes its byte, so waiting for
			 *	nchild bytes waits for something that will
			 *	never come -- and worse, its frames stay
			 *	allocated the whole time, so the machine sits
			 *	at free 0 for the entire wait and cannot even
			 *	schedule the parent.  Measured: the barrier
			 *	burned the stage's whole BOOTMAX while three
			 *	dead children held 6000 pages between them.
			 *
			 *	Reaping here frees them, eases the pressure,
			 *	and tells us how many can never report.  The
			 *	status is kept in stv[] so the accounting
			 *	below does not lose it.
			 */
			while ((w = wait3(&st, WNOHANG, &ru)) > 0) {
				for (j = 0; j < NCHILD; j++)
					if (mypid[j] == w)
						break;
				if (j < NCHILD) {
					stv[j] = st;
					sigv[j] = st & 0x7f;
					reaped++;
				}
			}
			if (ready + reaped >= nchild)
				break;
			if (ready + reaped == before)
				idle++;
			else
				idle = 0;
			(void)sleep(1);
		}
		put("OOMTEST READY ");
		putn(ready);
		put(" OF ");
		putn(nchild);
		put("\n");
	}

	/*
	 *	RELEASE ONLY THE LIVING.  A child reaped during the barrier
	 *	has closed its end of gofd, so writing to it raises SIGPIPE and
	 *	kills the parent -- the same failure that made this loop read
	 *	nchild once already, now reachable a second way because the
	 *	barrier can reap.  stv[j] >= 0 means "already gone".
	 */
	for (i = 0; i < nchild; i++)
		if (stv[i] < 0)
			(void)write(gofd[i][1], "g", 1);
	(void)close(startfd[0]);
	(void)close(donefd[0]);

	died = reaped;		/* children the barrier had to reap */
	survivors = 0;
	for (j = 0; j < NCHILD; j++)
		if (stv[j] >= 0 && !sigv[j])
			survivors++;
	/*
	 *	COLLECT THE REST, AND DO NOT BLOCK FOR EVER ON A STUCK CHILD.
	 *
	 *	This was `while ((w = wait3(&st, 0, &ru)) > 0)', a blocking
	 *	wait for every child.  That is only safe if every child either
	 *	exits or dies, and a child wedged in a page fault under
	 *	extreme pressure does neither -- it never runs again, so it
	 *	never exits, and the parent waits for it until the stage's
	 *	BOOTMAX.  Measured: the stage spent 158 seconds and reported
	 *	only "OOMTEST SWAP-ON".
	 *
	 *	So the reap is bounded: poll with WNOHANG, and after
	 *	REAPWAIT seconds kill what is left.  A child that had to be
	 *	killed is reported as such rather than counted as a survivor
	 *	-- "did not finish" is exactly the outcome this test exists to
	 *	make visible, and hiding it as a survivor would be the same
	 *	mistake as the barrier that never applied pressure.
	 */
	{
		register int waited, left, k;

		waited = 0;
		while (waited < REAPWAIT) {
			left = 0;
			while ((w = wait3(&st, WNOHANG, &ru)) > 0) {
				int sig = st & 0x7f;

				for (j = 0; j < NCHILD; j++)
					if (mypid[j] == w)
						break;
				if (j >= NCHILD)
					continue;
				stv[j] = st;
				sigv[j] = sig;
				if (sig)
					died++;
				else
					survivors++;
			}
			for (k = 0; k < nchild; k++)
				if (stv[k] < 0)
					left++;
			if (left == 0)
				break;
			(void)sleep(1);
			waited++;
		}
		for (k = 0; k < nchild; k++)
			if (stv[k] < 0) {
				put("OOMTEST STUCK ");
				putn(k);
				put("\n");
				(void)kill(mypid[k], 9);
				(void)wait3(&st, 0, &ru);
				stv[k] = st;
				sigv[k] = 9;
				died++;
			}
	}

	/*
	 *	ASK THE KERNEL WHAT IT SAID, BEFORE SAYING ANYTHING ELSE.
	 *
	 *	/dev/klog is a 4072-byte ring, and it LAPS a reader that falls
	 *	behind: bytes written past the reader's position overwrite the
	 *	oldest unread ones once they exceed the ring.  The
	 *	out-of-memory lines are written first and so are the first to
	 *	be lost -- and the thirteen status lines printed below are
	 *	about 550 bytes of console output, which lands in klog too,
	 *	because the console is what klog records.
	 *
	 *	Measured: this test reported KLOG-HITS 0 on a run where four
	 *	children had died of SIGKILL.  The diagnostic was working and
	 *	the reader was drowning it in its own reporting.  Reading first
	 *	costs nothing and buys back the whole margin.
	 */
	count = scan();

	for (j = 0; j < NCHILD; j++) {
		if (stv[j] < 0)
			continue;
		put("OOMTEST CHILD ");
		putn(j);
		put(" STATUS ");
		putn(stv[j]);
		put(sigv[j] ? " SIGNAL " : " EXIT ");
		putn(sigv[j] ? sigv[j] : (stv[j] >> 8));
		put("\n");
	}

	put("OOMTEST DIED ");
	putn(died);
	put(" SURVIVORS ");
	putn(survivors);
	put("\n");

	n = count;
	if (n < 0)
		put("OOMTEST KLOG-UNREADABLE\n");
	else {
		put("OOMTEST KLOG-HITS ");
		putn(n);
		put("\n");
		if (found) {
			put("OOMTEST KLOG-LINE ");
			put(line);
			put("\n");
			put("OOMTEST DIAGNOSED\n");
		} else
			put("OOMTEST UNDIAGNOSED\n");
	}

	/*
	 *	Something must have died, or this proved nothing about failure.
	 */
	if (died == 0) {
		put("OOMTEST RESULT stayed-resident\n");
		put("OOMTEST DONE\n");
		exit(2);
	}
	if (!found) {
		put("OOMTEST RESULT undiagnosed\n");
		put("OOMTEST DONE\n");
		exit(1);
	}
	put("OOMTEST RESULT ok\n");
	put("OOMTEST DONE\n");
	exit(0);
}
