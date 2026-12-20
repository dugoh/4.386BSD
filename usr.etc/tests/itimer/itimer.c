/*
 * itimer -- do ITIMER_VIRTUAL, ITIMER_PROF and RLIMIT_CPU fire?
 *
 *	Three things that are all driven from hardclock's CPU charge and
 *	were therefore all dead while the charge was absent:
 *
 *	  ITIMER_VIRTUAL	SIGVTALRM after N seconds of USER time
 *	  ITIMER_PROF	SIGPROF after N seconds of user+system time
 *	  RLIMIT_CPU	SIGXCPU at the soft limit, SIGKILL at the hard one
 *
 *	setitimer() already accepted which == ITIMER_VIRTUAL and
 *	ITIMER_PROF -- it stores them in u_timer[] -- and nothing ever
 *	decremented them.  RLIMIT_CPU was stored, inherited across exec and
 *	compared against nothing.
 *
 *	Each case runs in a FORKED CHILD, so one failure does not take the
 *	test with it, and the parent reports what happened to each.  A signal
 *	that is caught sets a flag; SIGKILL cannot be caught, so that case is
 *	judged by how the child died.
 *
 *	Every case spins with no system call in the loop for the same reason
 *	cputime's does: a syscall would turn user time into system time and
 *	make ITIMER_VIRTUAL's whole distinction untestable.
 */

#include <stdio.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/resource.h>

extern	int	fork();
extern	int	wait();
extern	int	setitimer();
extern	int	setrlimit();
extern	int	getrusage();	/* declared here: the K&R header does not */
extern	long	time();
extern	void	exit();

int	vtalrm, prof, xcpu;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	int n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + n % 10;
			n /= 10;
		}
	put(&b[i]);
}

onvtalrm(sig) { vtalrm = 1; }
onprof(sig)   { prof = 1; }
onxcpu(sig)   { xcpu = 1; }

/*
 * Spin until `secs' seconds of wall clock have gone, with no system call
 * inside the loop body beyond the clock read.
 */
/*
 * spin -- burn CPU until this process has USED `secs' seconds of it.
 *
 *	It used to spin for `secs' of WALL clock, and that is not the same
 *	quantity: RLIMIT_CPU and the interval timers count time the process
 *	CONSUMED.  On an oversubscribed machine a process spinning for eight
 *	wall seconds may accumulate less than three seconds of CPU, so the
 *	hard limit never fires and the test reports a limit that is not
 *	broken.  Measured: "ITIMER CPU-SURVIVED 1 / CPU-STATUS 2304" -- 2304
 *	is exit(9), the test's own "reaching here means no hard limit", where
 *	the same test printed "CPU-STATUS 9" (killed) on a quieter run.
 *
 *	So the loop reads its own CPU time and stops at `secs' of it, with a
 *	wall-clock cap so a machine that never runs the process cannot hang
 *	the stage for ever.
 */
spin(secs)
	int secs;
{
	register long i, t0;
	struct rusage ru;

	t0 = time((long *)0);
	for (i = 0; i < 2000000000L; i++)
		if ((i & 0xFFFF) == 0) {
			if (time((long *)0) - t0 > 90)
				break;		/* never gets the CPU: say so */
			(void)getrusage(RUSAGE_SELF, &ru);
			if ((int)ru.ru_utime.tv_sec +
			    (int)ru.ru_stime.tv_sec >= secs)
				break;
		}
}

/*
 * Reap until this child comes back.
 */
reap(kid)
	int kid;
{
	register int i, w;
	int st;			/* not register: wait() takes its address */

	for (i = 0; i < 64; i++) {
		st = 0;
		w = wait(&st);
		if (w == kid)
			return (st);
		if (w < 0)
			break;
	}
	return (-1);
}

main()
{
	struct itimerval itv;
	struct rlimit rl;
	register int kid, st;

	put("ITIMER START\n");

	/*
	 * 1. ITIMER_VIRTUAL.  One second of USER time must raise SIGVTALRM.
	 */
	kid = fork();
	if (kid == 0) {
		(void)signal(SIGVTALRM, onvtalrm);
		itv.it_interval.tv_sec = 0;
		itv.it_interval.tv_usec = 0;
		itv.it_value.tv_sec = 1;
		itv.it_value.tv_usec = 0;
		if (setitimer(ITIMER_VIRTUAL, &itv, (struct itimerval *)0) < 0) {
			put("ITIMER VIRTUAL-SET-FAIL\n");
			exit(1);
		}
		spin(3);
		put("ITIMER VIRTUAL-FLAG ");
		putn(vtalrm);
		put("\n");
		exit(vtalrm ? 0 : 1);
	}
	st = reap(kid);
	put("ITIMER VIRTUAL-STATUS ");
	putn(st);
	put("\n");
	if (st == 0)
		put("ITIMER VIRTUAL OK\n");
	else
		put("ITIMER VIRTUAL FAIL\n");

	/*
	 * 2. ITIMER_PROF.  One second of user+system time must raise SIGPROF.
	 */
	kid = fork();
	if (kid == 0) {
		(void)signal(SIGPROF, onprof);
		itv.it_interval.tv_sec = 0;
		itv.it_interval.tv_usec = 0;
		itv.it_value.tv_sec = 1;
		itv.it_value.tv_usec = 0;
		if (setitimer(ITIMER_PROF, &itv, (struct itimerval *)0) < 0) {
			put("ITIMER PROF-SET-FAIL\n");
			exit(1);
		}
		spin(3);
		put("ITIMER PROF-FLAG ");
		putn(prof);
		put("\n");
		exit(prof ? 0 : 1);
	}
	st = reap(kid);
	put("ITIMER PROF-STATUS ");
	putn(st);
	put("\n");
	if (st == 0)
		put("ITIMER PROF OK\n");
	else
		put("ITIMER PROF FAIL\n");

	/*
	 * 3. RLIMIT_CPU.  Soft 1s, hard 3s.  The child catches SIGXCPU and
	 * keeps spinning, so the hard limit must then kill it.
	 */
	kid = fork();
	if (kid == 0) {
		(void)signal(SIGXCPU, onxcpu);
		rl.rlim_cur = 1;
		rl.rlim_max = 3;
		if (setrlimit(RLIMIT_CPU, &rl) < 0) {
			put("ITIMER CPU-SET-FAIL\n");
			exit(1);
		}
		spin(8);
		put("ITIMER CPU-SURVIVED ");
		putn(xcpu);
		put("\n");
		exit(9);		/* reaching here means no hard limit */
	}
	st = reap(kid);
	put("ITIMER CPU-STATUS ");
	putn(st);
	put("\n");
	/*
	 * Killed by SIGKILL: status low byte 9.  Captured by the parent,
	 * so the corpus of the case is that the child did NOT survive.
	 */
	if ((st & 0177) == 9)
		put("ITIMER CPU KILLED\n");
	else
		put("ITIMER CPU FAIL\n");

	put("ITIMER DONE\n");
	exit(0);
}
