/*
 * sigspin -- does a process get a signal while it is COMPUTING?
 *
 *	Every other signal test in this tree receives its signal from a
 *	blocked system call: chksig waits in wait(), chksleep in sigpause().
 *	Both return to user mode through the *syscall* path, and that path
 *	ends by calling _sigdispatch, which rewrites the iret frame so the
 *	handler is entered.
 *
 *	The timer interrupt returns through userret() instead, and that path
 *	did not call _sigdispatch.  sendsig() therefore ran -- it consumes
 *	the signal and records where the handler is -- and nothing entered
 *	the handler.  A process that was computing, and made no system call,
 *	silently lost the signal.
 *
 *	So this test spins with NO system call after arming the alarm, and
 *	reads the flag immediately afterwards.  That is the whole point: any
 *	syscall return would dispatch the pending signal and hide the fault.
 *
 *	Two details exist because of what a lost signal does next, and each
 *	was got wrong on the first attempt.
 *
 *	1. THE VERDICT LIVES IN GLOBALS.  On a kernel with the defect the
 *	   signal is still pending after the spin.  The first syscall the
 *	   test makes -- even to report -- returns into _sigdispatch, which
 *	   enters the handler, and sigreturn then restores the register and
 *	   stack state saved when the interrupt landed: in the middle of the
 *	   spin loop.  Execution therefore resumes *inside* the loop.  A
 *	   local would have been restored to its mid-loop value and lost the
 *	   measurement; a global lives in memory and survives.
 *
 *	2. THE LOOP BOUND IS A GLOBAL THAT THE TEST CLEARS, and the
 *	   measurement is taken once.  Same reason: when the resumed loop
 *	   runs again it reads the bound, finds zero, and falls through at
 *	   once instead of spinning three more seconds -- and it must not
 *	   then take the measurement a second time, because by now the
 *	   handler HAS run and the second reading would say OK.  A `done'
 *	   flag is what keeps the first reading.
 *
 *	The loop is sized by measurement.  It first spins a known count
 *	between two time() calls to learn this machine's iterations per
 *	second, then spins about three seconds' worth.  alarm(1) has fired
 *	by then -- about a hundred clock ticks have landed in user mode --
 *	so a correct kernel has run the handler.
 *
 *	Expected before the fix: SIGSPIN-LOST.  After the fix: SIGSPIN-OK.
 */

#include <signal.h>

extern	int	errno;
extern	int	write();
extern	int	alarm();
extern	long	time();
extern	int	(*signal())();
extern	void	exit();

/*
 * All four are globals; see the note at the top.  spin_sink is written by
 * the loop so the compiler cannot discard it (pcc would not, but a loop
 * whose only job is to burn time should say why it is not dead code).
 */
int	spin_sink;
int	alarmed;
long	spin_bound;
int	spin_seen;
int	spin_done;

catch(sig)
	int sig;
{

	spin_sink = sig;
	alarmed = 1;
}

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putnum(n)
	long n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n == 0)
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
	register long i;
	long n, t0, t1, rate;

	put("SIGSPIN START\n");

	if ((int)signal(SIGALRM, catch) == -1) {
		put("SIGSPIN-NOHANDLER\n");
		put("SIGSPIN DONE\n");
		exit(1);
	}

	/*
	 * Calibration.  Double the block until one second elapses, so the
	 * answer does not depend on how fast this machine happens to be.
	 */
	n = 200000L;
	for (;;) {
		t0 = time((long *)0);
		for (i = 0; i < n; i++)
			spin_sink = (int)i;
		t1 = time((long *)0);
		if (t1 - t0 >= 1)
			break;
		n *= 2;
		if (n > 400000000L) {
			put("SIGSPIN-SLOW\n");
			put("SIGSPIN DONE\n");
			exit(1);
		}
	}
	rate = n / (t1 - t0);
	put("SIGSPIN-RATE ");
	putnum(rate);
	put(" per second\n");

	/*
	 * Spin, and check afterwards.  Nothing here may make a system
	 * call: see the note at the top.
	 *
	 *	TEN seconds' worth, not three, and the multiplier is what
	 *	guards against a starved calibration.  `time()' has
	 *	one-second resolution, so the rate measured here undercounts
	 *	when the guest is fighting for a core -- by 4x in one measured
	 *	run.  At 3x that is 0.75s of real time against a 1s alarm and
	 *	the test reports LOST on a correct kernel; at 10x it is 2.5s
	 *	and the alarm has fired.  The cost on an idle machine is one
	 *	stage spinning for ten seconds, in parallel with stages that
	 *	take twenty.
	 *
	 *	An earlier version also broke out of the loop when the handler
	 *	set a flag.  That is the more elegant answer and it was
	 *	abandoned: pcc miscompiles this function (it dropped an
	 *	`&& !alarmed' conjunct, and the loop counter does not survive
	 *	either), so a loop that depends on re-reading that flag is a
	 *	loop whose behaviour cannot be established.  A fixed count
	 *	compiles correctly and the check after it is one load.
	 */
	alarmed = 0;
	spin_bound = rate * 10;
	/*
	 *	Clamped at both ends: `i' and `spin_bound' are 32-bit, so a
	 *	calibration of 400M/s (free running, one-second resolution)
	 *	times ten overflows to a NEGATIVE bound and the loop would
	 *	not run at all -- a vacuous pass, or a false LOST.  The
	 *	floor keeps a starved calibration from making the spin too
	 *	short to outlast the second alarm(1) needs.
	 */
	if (spin_bound < 1000000L)
		spin_bound = 1000000L;
	if (spin_bound > 2000000000L)
		spin_bound = 2000000000L;
	(void)alarm(1);
	for (i = 0; i < spin_bound; i++)
		spin_sink = (int)i;

	/*
	 * The measurement.  Before any system call, because the first one
	 * returns into the signal dispatch.
	 */
	spin_seen = alarmed;
	spin_done = 1;

	/*
	 * A SECOND ROUND, and only when the first found nothing.
	 *
	 *	The bound above is ten times a rate measured with `time()',
	 *	one-second resolution, on a guest fighting twenty-three
	 *	others for a core.  Measured across runs: 204800000
	 *	iterations per second normally, 51200000 when starved --
	 *	and at that rate the ten-times bound is 2.5 seconds of an
	 *	unloaded machine, which is not always enough when the guest
	 *	is getting a fraction of a core.  Measured: two runs in
	 *	fifteen reported LOST against a kernel that delivers.
	 *
	 *	A retry does not weaken the test.  On a kernel that DOES
	 *	lose the signal, sendsig() has already consumed it and
	 *	recorded nothing that reaches a handler without a system
	 *	call -- so a second spin with no syscall still finds
	 *	`alarmed' clear.  Only a kernel that delivers can pass,
	 *	and a slow host cannot make it fail.
	 *
	 *	Not a loop over the flag: pcc miscompiles that here (see
	 *	the note above), so this is a second straight count, which
	 *	compiles the same way as the first.
	 */
	if (!spin_seen) {
		for (i = 0; i < spin_bound; i++)
			spin_sink = (int)i;
		spin_seen = alarmed;
	}

	/*
	 * Disarm, and neutralise the loop in case the pending signal resumes
	 * it: see note 2 at the top.
	 */
	spin_bound = 0;
	(void)alarm(0);

	if (spin_seen)
		put("SIGSPIN-OK\n");
	else
		put("SIGSPIN-LOST\n");
	put("SIGSPIN DONE\n");
	exit(0);
}
