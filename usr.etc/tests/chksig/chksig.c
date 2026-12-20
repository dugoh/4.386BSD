/*
 * chksig.c -- are signal handlers actually called, and is the context
 * restored when they return?
 *
 * The kernel recorded a disposition and, when the signal arrived, consumed
 * the pending bit and continued -- which is SIG_IGN, not a handler.  Nothing
 * could catch a signal, so sleep(3), alarm(3) and Ctrl-C all did nothing.
 *
 * This asks the question directly: install a handler, send the signal to
 * ourselves, and see whether the handler ran and whether this function
 * resumed with its own values intact.  The second half matters as much as
 * the first -- a handler that runs and returns into a corrupted frame is
 * worse than one that never ran.
 */

#include <signal.h>
#include <errno.h>		/* EINTR, for the SV_INTERRUPT test */

extern	int (*signal())();
extern	int getpid();
extern	int kill();
extern	int write();
extern	int killpg();
extern	int getpgrp();
extern	int sigstack();
extern	int sigvec();
extern	int setpgrp();
extern	int alarm();
extern	int sleep();
extern	int getppid();
extern	int read();
extern	int open();
extern	int close();
extern	int errno;
extern	int fork();
extern	int wait();
extern	int exit();
extern	int pause();

/*
 * SIGUSR1 and SIGUSR2 now come from <signal.h> with everything else.  The
 * file used to define SIGUSR1 itself because it included no header at all,
 * and an explicit redefinition of a macro the header already defines is an
 * error to 4.3BSD's cpp, not a harmless duplicate.
 */

int	ran;			/* set by the handler */
int	alarmed;		/* set by the SIGALRM handler */
int	nesting;		/* must go up by exactly one */
int	badword;

/*
 * A second, do-nothing handler: the SV_INTERRUPT test below must not
 * disturb `ran', which the tests above have already counted.
 */
alarmcatch()
{

	alarmed++;
}

/*
 * The restart test's child exits when *its* alarm fires, so that it dies at
 * a time the parent can rely on.  A child that timed itself with sleep()
 * could not: sleep(3) comes back early when a signal arrives, and the child
 * inherits the parent's alarm as well as its own.
 */
childexit()
{

	exit(7);
}

/*
 * The alternate stack, and a handler that reports where it ran.
 *
 * `here` is a local, so its address is inside whatever stack the kernel
 * gave the handler.  `onalt` is set to 1 only if that address is inside the
 * buffer below -- which is the whole claim SV_ONSTACK makes.
 */
char	altstack[2048];
int	onalt;

altonstack()
{
	char here;		/* not register: its address is the point */
	register int a;

	a = (int)&here;
	onalt = (a >= (int)&altstack[0] &&
		 a < (int)&altstack[sizeof altstack]);
	ran++;
}

putnum(v)
	long v;
{
	char b[24];
	register int n;

	if (v == 0) {
		write(1, "0", 1);
		return;
	}
	n = 0;
	while (v > 0) {
		b[n++] = '0' + (v % 10);
		v /= 10;
	}
	while (n > 0)
		write(1, &b[--n], 1);
}

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
	return (n);
}

catch()
{

	ran++;
	nesting++;
}

main()
{
	register int guard1, guard2, guard3;
	register int rc;
	int pid;

	guard1 = 0x1111;
	guard2 = 0x2222;
	guard3 = 0x3333;

	rc = (int)signal(SIGUSR1, catch);
	if (rc == -1) {
		put("SIG-FAIL signal() refused\n");
		return (1);
	}

	pid = getpid();
	ran = 0;
	nesting = 0;

	if (kill(pid, SIGUSR1) < 0) {
		put("SIG-FAIL kill() refused\n");
		return (1);
	}

	/*
	 * Reaching here at all is the first result: with no delivery the
	 * signal is consumed and the process continues, so `ran' stays 0.
	 */
	if (ran != 1) {
		put("SIG-NOHANDLER handler did not run\n");
		return (1);
	}
	put("SIG-HANDLER handler ran\n");

	/*
	 * And the context.  The handler is called between the kill() and
	 * this line, so a frame that is not restored shows up as one of
	 * these words changing.
	 */
	if (guard1 != 0x1111 || guard2 != 0x2222 || guard3 != 0x3333 || pid <= 0) {
		put("SIG-BADFRAME context was not restored\n");
		return (1);
	}
	put("SIG-CONTEXT context restored\n");

	/*
	 * The mask must be back too: a second signal has to be deliverable,
	 * or a handler that blocks its own signal would never run again.
	 */
	if (kill(pid, SIGUSR1) < 0 || ran != 2) {
		put("SIG-MASK a second signal was not delivered\n");
		return (1);
	}
	put("SIG-REPEAT a second signal was delivered\n");

	if (nesting != 2) {
		put("SIG-FAIL nesting changed wrong\n");
		return (1);
	}

	/*
	 * killpg -- the same delivery, addressed to an explicit group.
	 *
	 * Two behaviours, and the first is not a formality: killpg(0, ...)
	 * means "group 0", which is not a real group, and 4.3BSD answers
	 * ESRCH for it exactly as kill(0) does.  A program started as the
	 * init program has no group at all, so that is the state this test
	 * begins in -- measured, getpgrp() returns 0 here.
	 *
	 * Then become our own group leader with setpgrp, which is also what
	 * a shell does before it starts a job, and deliver for real.
	 */
	if ((int)killpg(0, SIGUSR1) >= 0) {
		put("SIG-FAIL killpg of group 0 succeeded\n");
		return (1);
	}
	put("SIG-KILLPG0 killpg of no group is refused\n");

	if ((int)setpgrp(0, pid) < 0 || getpgrp() != pid) {
		put("SIG-FAIL setpgrp did not make us a group\n");
		return (1);
	}
	put("SIG-SETPGRP setpgrp made us a group leader\n");

	/*
	 * Delivery itself cannot be asserted from here, and that is worth
	 * saying rather than working around: killpg1() passes over any
	 * process whose p_ppid is 0, which is 4.3BSD's rule for the kernel's
	 * own processes (killpg1 in kern_sig.c).  In the boot check this
	 * program IS the init program, so it has no parent and its own group
	 * signal skips it; kill() reaches it because kill()'s single-process
	 * path does not carry that exclusion, which is why the handler tests
	 * above work.
	 *
	 * What is asserted is that the call is wired and answers: ESRCH for
	 * a group that does not exist, and the same for our own group
	 * because we are a system process.  A real delivery needs a group
	 * member with a parent, which is a forked child; that is exercised
	 * on the running machine instead.
	 */
	if ((int)killpg(pid, SIGUSR1) >= 0 || ran != 2) {
		put("SIG-FAIL killpg reached a system process\n");
		return (1);
	}
	put("SIG-KILLPG killpg skips system processes, as 4.3BSD does\n");

	/*
	 * sigstack -- the alternate stack a marked signal is taken on.
	 *
	 * Nothing has set one, so ss_sp must read back as zero and the
	 * on-stack flag as 0.  What is being tested is that the call exists
	 * and answers rather than returning EINVAL from the dispatcher.
	 */
	{
		struct sigstack ss;

		ss.ss_sp = (char *)0x12345678;
		ss.ss_onstack = -1;
		if ((int)sigstack((struct sigstack *)0, &ss) < 0) {
			put("SIG-FAIL sigstack did not report\n");
			return (1);
		}
		if (ss.ss_sp != (char *)0 || ss.ss_onstack != 0) {
			put("SIG-FAIL sigstack reported a stack never set\n");
			return (1);
		}
	}
	/*
	 * And then actually take a signal on an alternate stack.
	 *
	 *	The call above only proves sigstack() answers.  SV_ONSTACK is
	 *	recorded, and says what it means only if sendsig() switches
	 *	stacks -- so send a marked signal and check where the handler
	 *	ran from.  Without a valid stack this would be a deliberate
	 *	fault, which is why the stack is set up first and the handler
	 *	is installed with the flag only afterwards.
	 *
	 *	ss_sp is the *top*: sendsig() builds the frame downwards from
	 *	it, which is 4.3BSD's convention.
	 */
	{
		struct sigstack ss;
		struct sigvec v;

		ss.ss_sp = &altstack[sizeof altstack - 4];
		ss.ss_onstack = 0;
		if ((int)sigstack(&ss, (struct sigstack *)0) < 0) {
			put("SIG-FAIL sigstack refused a stack\n");
			return (1);
		}
		v.sv_handler = altonstack;
		v.sv_mask = 0;
		v.sv_flags = SV_ONSTACK;
		if ((int)sigvec(SIGUSR2, &v, (struct sigvec *)0) < 0) {
			put("SIG-FAIL sigvec refused SV_ONSTACK\n");
			return (1);
		}
		onalt = 0;
		ran = 0;
		if (kill(pid, SIGUSR2) < 0) {
			put("SIG-FAIL kill for the on-stack test\n");
			return (1);
		}
		if (ran != 1) {
			put("SIG-FAIL the SV_ONSTACK handler did not run\n");
			return (1);
		}
		if (onalt != 1) {
			put("SIG-FAIL the handler did not run on the alternate stack\n");
			return (1);
		}
		put("SIG-ONSTACK the handler ran on the alternate stack\n");
	}

	/*
	 * sv_flags is recorded and handed back.
	 *
	 * SV_INTERRUPT is the one with teeth: rwuio() reads it to decide
	 * between EINTR and restarting the interrupted call.  It was never
	 * recorded, so every caught signal restarted instead -- and a
	 * program that installs a handler meaning to break out of a read()
	 * could not.  SV_ONSTACK is recorded here too, and not exercised:
	 * no signal marked with it is sent, because doing so without a
	 * sigstack would be a deliberate fault.
	 */
	{
		struct sigvec v, o;

		v.sv_handler = catch;
		v.sv_mask = 0;
		v.sv_flags = SV_INTERRUPT | SV_ONSTACK;
		if ((int)sigvec(SIGUSR2, &v, (struct sigvec *)0) < 0) {
			put("SIG-FAIL sigvec refused SV_INTERRUPT\n");
			return (1);
		}
		o.sv_flags = 0;
		if ((int)sigvec(SIGUSR2, (struct sigvec *)0, &o) < 0) {
			put("SIG-FAIL sigvec would not report\n");
			return (1);
		}
		if ((o.sv_flags & (SV_INTERRUPT | SV_ONSTACK)) !=
		    (SV_INTERRUPT | SV_ONSTACK)) {
			put("SIG-FAIL sigvec lost the flags\n");
			return (1);
		}
	}
	put("SIG-FLAGS sv_flags round-trips\n");

	/*
	 * A signal delivered to a process blocked in a sleep.
	 *
	 *	The child signals its parent two seconds in; the parent is
	 *	inside a blocking sleep and the handler must run.  That is real
	 *	interruption of a real sleep, and it is asserted because it
	 *	works and would be missed if delivery regressed.
	 *
	 *	It uses sleep(3) rather than wait(2): wait1()'s inner label was
	 *	reverted after it panicked the machine on ^C (MISCTODO), so
	 *	wait() is not a fair subject here.  sleep(3) is the alarm-and-
	 *	pause shape and exercises the same delivery path.
	 */
	{
		struct sigvec v;
		int kid, w;

		while ((w = (int)wait((int *)0)) > 0)
			;

		v.sv_handler = alarmcatch;
		v.sv_mask = 0;
		v.sv_flags = 0;
		if ((int)sigvec(SIGUSR1, &v, (struct sigvec *)0) < 0) {
			put("SIG-FAIL sigvec refused SIGUSR1\n");
			return (1);
		}
		kid = (int)fork();
		if (kid < 0) {
			put("SIG-FAIL fork for the sleep test failed\n");
			return (1);
		}
		if (kid == 0) {
			(void)sleep(1);
			(void)kill(getppid(), SIGUSR1);
			exit(0);
			/*NOTREACHED*/
		}
		alarmed = 0;
		(void)sleep(5);
		if (alarmed == 0) {
			put("SIG-FAIL no handler ran during the sleep\n");
			return (1);
		}
		put("SIG-SLEEP a signal interrupted a blocking sleep\n");
		do
			w = (int)wait((int *)0);
		while (w > 0 && w != kid);
	}

	/*
	 * And the half of SV_INTERRUPT that decides *what a blocked call
	 * does*, which is the part that was never measured.
	 *
	 *	The signal runs the handler either way.  What the flag decides
	 *	is whether the call the process was blocked in comes back with
	 *	EINTR or is restarted after the handler returns.  Until this
	 *	existed, every interruption returned EINTR -- sleep() had no
	 *	notion of u_sigintr at all, so a program could not ask to be
	 *	left alone.
	 *
	 *	wait() is the subject, and it is a fair one here even though
	 *	this program is init: wait() has nothing to do with the
	 *	console, so the process-group problem that makes a read()
	 *	unusable in this context does not apply.  The child sleeps for
	 *	a long time, so there is nothing to reap and the call has to
	 *	block.
	 */
	{
		struct sigvec v;
		int kid, w;

		/*
		 * Case 1: SV_INTERRUPT set.  wait() must come back -1 with
		 * EINTR, with the handler having run.
		 */
		v.sv_handler = alarmcatch;
		v.sv_mask = 0;
		v.sv_flags = SV_INTERRUPT;
		if ((int)sigvec(SIGALRM, &v, (struct sigvec *)0) < 0) {
			put("SIG-FAIL sigvec refused SIGALRM\n");
			return (1);
		}
		kid = (int)fork();
		if (kid < 0) {
			put("SIG-FAIL fork for the wait test failed\n");
			return (1);
		}
		if (kid == 0) {
			/*
			 *	Sleeps a long time so the parent has
			 *	something to block on, and NOT for ever.
			 *
			 *	This used to be `for (;;) sleep(30)' with the
			 *	child never killed.  Two costs.  It left a
			 *	process asleep on the machine for the rest
			 *	of the boot, which is a test polluting what
			 *	it measures.  And its 30-second quantum is
			 *	what the restart test below was observed
			 *	waiting on in the SLOW mode -- 81s and
			 *	111s against 18s when the wakeup went
			 *	right.  The child is killed by the parent
			 *	as soon as the EINTR arrives; the 60
			 *	seconds here only bounds how long it can
			 *	outlive a parent that died.
			 */
			for (;;)
				(void)sleep(60);
			/*NOTREACHED*/
		}
		alarmed = 0;
		(void)alarm(1);
		errno = 0;
		w = (int)wait((int *)0);
		(void)alarm(0);
		if (alarmed == 0) {
			put("SIG-FAIL no SIGALRM handler ran during wait\n");
			return (1);
		}
		if (w != -1 || errno != EINTR) {
			put("SIG-FAIL wait did not return EINTR (w=");
			putnum(w);
			put(" errno=");
			putnum(errno);
			put(")\n");
			return (1);
		}
		put("SIG-EINTR SV_INTERRUPT makes a blocked wait fail with EINTR\n");
		/*
		 *	The child has done its job, and leaving it asleep would
		 *	leave a process behind for every later test on this
		 *	machine to trip over.  SIGKILL, then reap it, so the
		 *	slot and the address space come back.
		 */
		(void)kill(kid, SIGKILL);
		while (wait((int *)0) != kid)
			;

		/*
		 * Case 2: SV_INTERRUPT clear.  The same timing, and the call
		 * must *not* fail: the handler runs, wait() resumes, and it
		 * returns the child's pid once that child exits.
		 *
		 *	The sequence is: the alarm interrupts the parent's wait
		 *	at one second, the parent's handler runs and returns,
		 *	wait() is restarted and blocks again -- and several
		 *	seconds later the child finishes its own sleeps and
		 *	exits.  A restarted wait reaps it and returns its pid.
		 *	An interrupted one would have returned -1 long before.
		 */
		v.sv_handler = alarmcatch;
		v.sv_mask = 0;
		v.sv_flags = 0;
		if ((int)sigvec(SIGALRM, &v, (struct sigvec *)0) < 0) {
			put("SIG-FAIL sigvec refused SIGALRM (restart)\n");
			return (1);
		}
		kid = (int)fork();
		if (kid < 0) {
			put("SIG-FAIL fork for the restart test failed\n");
			return (1);
		}
		if (kid == 0) {
			(void)signal(SIGALRM, childexit);
			/*
			 * Two seconds, one after the parent's own alarm.
			 * The boot check gives the whole program 45
			 * seconds of wall clock, and every test before this
			 * one has already spent it.
			 */
			(void)alarm(2);
			for (;;)
				(void)pause();
			/*NOTREACHED*/
		}
		alarmed = 0;
		(void)alarm(1);
		errno = 0;
		w = (int)wait((int *)0);
		(void)alarm(0);
		if (alarmed == 0) {
			put("SIG-FAIL no SIGALRM handler ran during the restart\n");
			return (1);
		}
		if (w != kid) {
			put("SIG-FAIL wait was not restarted (w=");
			putnum(w);
			put(" errno=");
			putnum(errno);
			put(")\n");
			return (1);
		}
		put("SIG-RESTART wait resumes after a handler that did not ask for EINTR\n");
	}

	put("SIG-OK\n");
	badword = 0;
	return (0);
}
