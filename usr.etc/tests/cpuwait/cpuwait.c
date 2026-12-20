/*
 * cpuwait -- does wait3(2) report the CPU a CHILD used, and does
 *	getrusage(2) count the context switches a process makes?
 *
 *	getrusage(RUSAGE_SELF) is covered by cputime.  The other half of the
 *	plumbing is the child's usage: exit() copies u_ru into the zombie's
 *	p_ru, wait1() hands that struct back through wait3's third argument
 *	and folds it into the parent's u_cru for later RUSAGE_CHILDREN.
 *
 *	None of that was observable while the clock charged nothing -- the
 *	struct was faithfully carried and contained zeros.  So this asserts
 *	the number now that there is one: a child spins two seconds of wall
 *	clock, and the parent requires at least one second of ru_utime back.
 *
 *	The third argument to wait3 is a POINTER, and on i386 the syscall
 *	result registers are eax and edx -- so a port that saves only eax
 *	around the return loses the second half of a two-result call.  This
 *	does not test that directly (wait3 returns its pid in one register
 *	and writes the struct through the pointer), but a zero reading here
 *	with a nonzero RUSAGE_SELF reading would point at exactly that kind
 *	of plumbing break.
 *
 *	The second question is ru_nvcsw.  trap.c charges ru_nivcsw where the
 *	scheduler takes the processor away; nothing charged the VOLUNTARY
 *	half, so a process that had done nothing but sleep reported 0.  Both
 *	halves are asserted here because it is the same wait3: the parent
 *	blocks in it and must show at least one, and the child never blocks
 *	at all and must still show none.
 */

#include <stdio.h>
#include <sys/time.h>
#include <sys/resource.h>

extern	int	fork();
extern	int	wait3();
extern	int	getrusage();
extern	long	time();
extern	void	exit();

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

main()
{
	struct rusage ru;	/* the child's, handed back by wait3 */
	struct rusage ru0;	/* ours, before we block */
	struct rusage ru1;	/* ours, after */
	register long i, t0, t1;
	long dn;
	int kid, st, w;

	put("CPUWAIT START\n");

	/*
	 *	ru_nvcsw, the voluntary half of the context-switch count.
	 *
	 *	Taken before the fork, so this measures the wait3 below and
	 *	nothing the process did on the way to main().  The child is
	 *	the other half of the assertion: it only spins, so however
	 *	many times the scheduler preempts it (ru_nivcsw), its
	 *	voluntary count must stay 0.  One number alone cannot tell
	 *	"charges voluntary switches" from "charges every switch".
	 */
	ru0.ru_nvcsw = 0;
	if (getrusage(RUSAGE_SELF, &ru0) < 0)
		put("CPUWAIT SELF-RUSAGE-FAIL\n");

	kid = fork();
	if (kid < 0) {
		put("CPUWAIT FORK-FAIL\n");
		put("CPUWAIT DONE\n");
		exit(1);
	}
	if (kid == 0) {
		/*
		 * Two seconds of user-mode work.  Same shape as cputime's
		 * spin and for the same reason: the cap is far above what
		 * the clock test needs, so the CLOCK ends the loop and not
		 * the counter.
		 */
		t0 = time((long *)0);
		for (i = 0; i < 2000000000L; i++) {
			if ((i & 0xFFFF) == 0 &&
			    time((long *)0) - t0 >= 2)
				break;
		}
		/*
		 *	Read it BEFORE printing: writing to the console can
		 *	sleep, which would charge the very counter this is
		 *	measuring and turn a true 0 into a 1.
		 */
		ru1.ru_nvcsw = -1;
		(void)getrusage(RUSAGE_SELF, &ru1);
		put("CPUWAIT CHILD-NVCSW ");
		putn(ru1.ru_nvcsw);
		put("\n");
		exit(0);
	}

	/*
	 *	Reap until OUR child is the one that came back.  wait() and
	 *	wait3() return the first child that changed state, and this
	 *	machine has children older than the test -- init forked
	 *	several during boot -- so taking the first answer was taking a
	 *	stranger's, and its rusage with it.  Measured: a run that
	 *	reported WRONG-PID on a kernel that charges correctly.
	 */
	st = 0;
	for (i = 0; i < 64; i++) {
		w = wait3(&st, 0, &ru);
		if (w == kid)
			break;
		if (w < 0)
			break;
	}
	if (w != kid) {
		put("CPUWAIT WRONG-PID\n");
		put("CPUWAIT DONE\n");
		exit(1);
	}

	put("CPUWAIT CHILD-UTIME ");
	putn(ru.ru_utime.tv_sec);
	put(" STIME ");
	putn(ru.ru_stime.tv_sec);
	put("\n");

	if (ru.ru_utime.tv_sec >= 1)
		put("CPUWAIT CHARGED\n");
	else
		put("CPUWAIT ZERO\n");

	/*
	 *	We blocked in wait3 for two seconds, so our count must have
	 *	risen by at least one.  The child's is printed by the child.
	 */
	ru1.ru_nvcsw = 0;
	if (getrusage(RUSAGE_SELF, &ru1) < 0)
		put("CPUWAIT SELF-RUSAGE-FAIL\n");
	dn = ru1.ru_nvcsw - ru0.ru_nvcsw;
	put("CPUWAIT PARENT-NVCSW ");
	putn(dn);
	put("\n");
	if (dn >= 1)
		put("CPUWAIT NVCSW-CHARGED\n");
	else
		put("CPUWAIT NVCSW-ZERO\n");

	put("CPUWAIT DONE\n");
	exit(0);
}
