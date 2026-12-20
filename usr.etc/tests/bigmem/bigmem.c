/*
 * bigmem -- more than a megabyte of address space, and limits that bite.
 *
 *	Three questions, each of which the machine answered "no" to before
 *	the window was four megabytes and the limits were real:
 *
 *	  1. can a program GROW past one megabyte?  It could not: the
 *	     window was 1MB, so malloc failed at about 900KB and a
 *	     compiler on a large file died with what looked like a
 *	     compiler bug.
 *
 *	  2. does RLIMIT_DATA stop a break?  4.3BSD refuses a break that
 *	     makes the data segment larger than the limit; this port
 *	     stored the limit and ignored it.
 *
 *	  3. does RLIMIT_STACK stop a runaway stack?  4.3BSD's grow()
 *	     refuses to make a stack page below USRSTACK - limit; this
 *	     port made one wherever the fault was.
 *
 *	The recursion is deliberately not inlined away: the array is
 *	volatile and touched after the recursive call, so the frame has to
 *	exist for the compiler to keep.
 *
 *	NO TIMING and no measurement of how fast anything is.  Each answer is
 *	a value the kernel returns.
 */
extern	int sbrk();
extern	int fork();
extern	int wait();
extern	int wait3();
extern	int exit();
extern	int getrlimit();
extern	int setrlimit();
extern	int write();
extern	int getpid();

#define	WNOHANG		1
#define	RLIMIT_DATA	2
#define	RLIMIT_STACK	3
#define	RLIMIT_CORE	4

struct rlimit {
	int	rlim_cur;
	int	rlim_max;
};

#define	HALFMB		(512 * 1024)
#define	GROWBY		(6 * 1024 * 1024)	/* past the old 4MB ceiling */
#define	STACKLIMIT	(64 * 1024)
#define	STACKARRAY	4096

put(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	(void) write(1, s, n);
}

putn(v)
	int v;
{
	char b[12];
	register int i = 0, neg = 0;

	if (v < 0) {
		neg = 1;
		v = -v;
	}
	do {
		b[i++] = '0' + v % 10;
		v /= 10;
	} while (v);
	if (neg)
		b[i++] = '-';
	while (i--)
		(void) write(1, &b[i], 1);
}

/*
 * spender -- use STACKARRAY bytes of stack per frame, then recurse.
 *
 *	Returns the sum so the frame cannot be discarded, and takes the depth
 *	from what is already there.  `volatile' is a lie this compiler does
 *	not know, so the touch after the call is what keeps the array.
 */
spender(depth)
	int depth;
{
	char pad[STACKARRAY];
	register int i, sum = 0;

	for (i = 0; i < STACKARRAY; i += 64)
		pad[i] = (char)(i + depth);
	sum = spender(depth + 1);
	for (i = 0; i < STACKARRAY; i += 512)
		sum += (unsigned char)pad[i];
	return (sum);
}

main()
{
	struct rlimit rl;
	int pid, st, i, ok;
	char *p, *base;

	put("BIGMEM START\n");

	/*
	 *	The drain, as jobctl and datatest do: the boot self-test leaves
	 *	init with a reaped-able child and the first wait() would take
	 *	that one.
	 */
	for (i = 0; i < 64; i++) {
		st = 0;
		if (wait3(&st, WNOHANG, 0) <= 0)
			break;
	}

	/*
	 *	(1) Grow PAST 4MB and touch every page.  Six megabytes is a
	 *	megabyte and a half beyond the largest address a one-page-table
	 *	window could describe, so this fails outright on a 4MB window --
	 *	which is exactly what it is here to rule out.  Each page write
	 *	is a demand fault in a fresh frame.
	 */
	base = sbrk(0);
	p = sbrk(GROWBY);
	put("BIGMEM SBRK ");
	putn(p == (char *)-1 ? -1 : GROWBY);
	put(" AT ");
	putn((int)base);
	put("\n");
	if (p == (char *)-1) {
		put("BIGMEM BUG-SBRK\n");
		exit(1);
	}
	for (i = 0; i < GROWBY; i += 4096)
		p[i] = (char)(i >> 12);
	for (i = 0, ok = 1; i < GROWBY; i += 4096)
		if (p[i] != (char)(i >> 12))
			ok = 0;
	if (!ok) {
		put("BIGMEM BUG-TOUCH\n");
		exit(1);
	}
	put("BIGMEM TOUCHED ");
	putn(GROWBY / 1024);
	put("K\n");

	/*
	 *	(2) RLIMIT_DATA enforced.  Set it to 512KB, then ask for more
	 *	than that above the current break.  The break is already past
	 *	512KB of data, so the FIRST growth past the limit must fail --
	 *	which means the limit must be checked against the total size,
	 *	not the increment.
	 */
	rl.rlim_cur = HALFMB;
	rl.rlim_max = HALFMB;
	if (setrlimit(RLIMIT_DATA, &rl) != 0) {
		put("BIGMEM BUG-SETRLIMIT\n");
		exit(1);
	}
	if (getrlimit(RLIMIT_DATA, &rl) != 0 || rl.rlim_cur != HALFMB) {
		put("BIGMEM BUG-GETRLIMIT\n");
		exit(1);
	}
	p = sbrk(4096);
	put("BIGMEM DATA-PAST-LIMIT ");
	putn(p == (char *)-1 ? -1 : 0);
	put("\n");
	if (p != (char *)-1) {
		put("BIGMEM BUG-DATA-LIMIT-IGNORED\n");
		exit(1);
	}
	put("BIGMEM DATA-LIMITED\n");

	/*
	 *	(3) RLIMIT_STACK enforced, in a child so the SIGSEGV is the
	 *	child's and the parent can report what happened.
	 */
	pid = fork();
	if (pid < 0) {
		put("BIGMEM BUG-FORK\n");
		exit(1);
	}
	if (pid == 0) {
		/*
		 *	No core from this crash: it would write the 2.5MB heap
		 *	to disk for a test that only needs the signal, and a
		 *	slow write is the one thing that can make a gate flaky.
		 */
		rl.rlim_cur = 0;
		rl.rlim_max = 0;
		(void) setrlimit(RLIMIT_CORE, &rl);
		rl.rlim_cur = STACKLIMIT;
		rl.rlim_max = STACKLIMIT;
		if (setrlimit(RLIMIT_STACK, &rl) != 0)
			exit(2);
		(void) spender(0);
		/* If it returns, the limit did not stop it. */
		exit(3);
	}
	st = 0;
	if (wait(&st) != pid) {
		put("BIGMEM BUG-WAIT\n");
		exit(1);
	}
	put("BIGMEM STACK-STATUS ");
	putn(st);
	put("\n");
	/*
	 *	Killed by SIGSEGV, with no core bit: status 11, or 0x8b with a
	 *	core.  Exit code 3 means the recursion returned, which is the
	 *	failure this test exists for.
	 */
	if ((st & 0x7f) != 11) {
		put("BIGMEM BUG-STACK-LIMIT-IGNORED\n");
		exit(1);
	}
	put("BIGMEM STACK-LIMITED\n");

	put("BIGMEM DONE\n");
	exit(0);
}
