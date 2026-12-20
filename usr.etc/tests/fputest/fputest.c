/*
 * fputest -- each process keeps its own x87 state.
 *
 *	THE CLAIM THIS TESTS is that the FPU is switched, not shared.  Before
 *	the kernel had any FPU state, two processes using floating point at
 *	once shared one x87: each saw the other's control word, tag word and
 *	rounding mode.  A rounding mode is the cheapest thing to observe --
 *	it is one 16-bit word, it survives a switch only if the kernel saves
 *	and restores it, and two different values are trivially distinguishable.
 *
 *	The parent rounds toward zero (0x0F7F), the child rounds to nearest
 *	(0x037F, the hardware default).  Each sleeps, which guarantees the
 *	other runs and uses the FPU, and then reads the control word back.
 *	If the state is switched, each gets its own; if it is shared, both get
 *	whichever ran last -- and the parent, having asked for a non-default
 *	mode, is the one that fails.
 *
 *	A signal is raised in the middle of the loop, because the signal path
 *	touches the u area and copyout and must not disturb the FPU either.
 */
extern	int fork();
extern	int wait();
extern	int wait3();
extern	int exit();
extern	int write();
extern	int kill();
extern	int pipe();
extern	int read();
extern	int getpid();
extern	int signal();
extern	int fpu_getcw();
extern	int fpu_setcw();
extern	int work();		/* defined below; the handler calls it */

#define	WNOHANG		1
#define	SIGINT		2
#define	CW_NEAREST	0x037F		/* extend, round to nearest, masked */
#define	CW_ZERO		0x0F7F		/* extend, round toward zero */
#define	ROUNDS		4

int	sig_seen;
int	h_cw;			/* the control word the handler computed with */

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

putx(v)
	int v;
{
	char b[5];
	register int i;

	for (i = 0; i < 4; i++)
		b[i] = "0123456789abcdef"[(v >> (12 - 4 * i)) & 0xf];
	b[4] = '\n';
	(void) write(1, b, 5);
}

/*
 * handler -- does float work of its own, then returns.
 *
 *	It deliberately does NOT set its own control word: the handler shares
 *	the interrupted process's FPU state, which is what POSIX intends.  The
 *	test is that the state SURVIVES the delivery -- that the kernel's
 *	signal path neither clears it nor loses it.
 *
 *	This body used to be `sig_seen++' and nothing else, while the comment
 *	above claimed it did float work.  A comment describing work the code
 *	does not do is worse than no comment: it makes a vacuous test look
 *	like a real one.  So the handler now does the arithmetic -- work() is
 *	the same division chain the caller uses, and dividing by 3.0 is not
 *	something the compiler can fold away -- and it reads the control word
 *	it computed with, which must be the interrupted process's own.
 */
handler(sig)
	int sig;
{

	(void)sig;
	(void)work(9);
	h_cw = 0;
	fpu_getcw(&h_cw);
	h_cw &= 0xffff;
	sig_seen++;
}

/*
 * work -- force the x87 to be used, so the kernel knows this process is an
 *	FP user and has something to save.
 */
work(seed)
	int seed;
{
	register double d;
	register int i;

	d = (double)seed;
	for (i = 0; i < 20; i++)
		d = d / 3.0 + 1.0;
	return ((int)d);
}

int
main()
{
	unsigned short cw;
	int pid, st, i, bad;
	int tochild[2], toparent[2];
	char ch;

	put("FPUTEST START\n");

	for (;;) {
		int d = 0;

		if (wait3(&d, WNOHANG, 0) <= 0)
			break;
	}

	/*
	 *	The parent takes round-toward-zero, which is NOT the default --
	 *	so a lost control word is visible rather than coincidentally
	 *	right.
	 */
	cw = CW_ZERO;
	fpu_setcw(&cw);
	work(1);

	if (pipe(tochild) < 0 || pipe(toparent) < 0) {
		put("FPUTEST BUG-NO-PIPE\n");
		exit(1);
	}

	pid = fork();
	if (pid < 0) {
		put("FPUTEST BUG-FORK\n");
		exit(1);
	}
	if (pid == 0) {
		/*
		 *	The child asks for the default, so if the FPU were shared
		 *	the parent would be left rounding to nearest.
		 *
		 *	The handshake is a PIPE, not sleep(1).  sleep() is built on
		 *	setitimer + sigpause, and a forked child that takes that
		 *	path spins in user mode instead of waking -- see
		 *	MISCTODO.  A blocking read is the same guarantee -- the
		 *	other process MUST run for this one to continue -- without
		 *	depending on the clock at all.
		 */
		for (i = 0; i < ROUNDS; i++) {
			if (read(tochild[0], &ch, 1) != 1) {
				put("FPUTEST BUG-CHILD-READ\n");
				exit(4);
			}
			cw = CW_NEAREST;
			fpu_setcw(&cw);
			work(2);
			cw = 0;
			fpu_getcw(&cw);
			put("FPUTEST CHILD-CW ");
			putx((int)cw);
			if (cw != CW_NEAREST) {
				put("FPUTEST BUG-CHILD-CW\n");
				exit(3);
			}
			work(3);
			if (write(toparent[1], "b", 1) != 1) {
				put("FPUTEST BUG-CHILD-WRITE\n");
				exit(5);
			}
		}
		put("FPUTEST CHILD-DONE\n");
		exit(0);
	}

	/*
	 *	The parent interleaves with the child.  Each handshake makes the
	 *	child run and use the FPU with a different control word; each
	 *	read-back has to find the parent's own mode again.
	 */
	bad = 0;
	for (i = 0; i < ROUNDS; i++) {
		if (i == 1) {
			/*
			 *	A signal during float work.  The handler runs at
			 *	the next return to user mode -- the kill() below --
			 *	and sig_seen proves it ran, rather than the test
			 *	silently not delivering anything.
			 */
			(void)signal(SIGINT, handler);
			(void)work(7);
			(void)kill(getpid(), SIGINT);
			if (sig_seen != 1) {
				put("FPUTEST BUG-NO-SIGNAL\n");
				exit(1);
			}
			/*
			 *	And it computed with OUR rounding mode, not
			 *	with something the delivery left behind.
			 */
			if (h_cw != CW_ZERO) {
				put("FPUTEST BUG-SIGNAL-CW ");
				putx(h_cw);
				exit(1);
			}
			put("FPUTEST SIGNALLED\n");
		}
		work(4);
		if (write(tochild[1], "a", 1) != 1) {
			put("FPUTEST BUG-PARENT-WRITE\n");
			exit(1);
		}
		if (read(toparent[0], &ch, 1) != 1) {
			put("FPUTEST BUG-PARENT-READ\n");
			exit(2);
		}
		cw = 0;
		fpu_getcw(&cw);
		put("FPUTEST PARENT-CW ");
		putx((int)cw);
		if (cw != CW_ZERO)
			bad++;
		work(5);
	}
	if (bad != 0) {
		put("FPUTEST BUG-PARENT-CW-LOST\n");
		exit(1);
	}
	put("FPUTEST PARENT-KEPT\n");

	st = 0;
	if (wait(&st) != pid) {
		put("FPUTEST BUG-WAIT\n");
		exit(1);
	}
	put("FPUTEST CHILD-STATUS ");
	putn(st);
	put("\n");
	if (st != 0) {
		put("FPUTEST BUG-CHILD-CW-LOST\n");
		exit(1);
	}
	put("FPUTEST DONE\n");
	exit(0);
}
