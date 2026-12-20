/*
 * slowprog -- occupy about three seconds, then exit.
 *
 *	For vforktest and exectrace to exec: the difference between "the
 *	parent was released now" and "three seconds from now" is the whole
 *	measurement.
 *
 *	IT BUSY-WAITS ON time(), DELIBERATELY, AND MUST NOT SLEEP.
 *
 *	sleep(3) is implemented with alarm(3) -- see libc's sleep.c, which
 *	arms ITIMER_REAL and sigpauses -- and A TRACED PROCESS STOPS FOR
 *	EVERY SIGNAL.  So the sleeping version of this program handed its
 *	debugger a SIGALRM stop three seconds into the run, which the test
 *	then had to tell apart from the exec stop it was actually looking
 *	for.  It could not, reliably, and reported an unrelated signal as
 *	the answer.
 *
 *	Polling the clock makes three seconds pass with no signals at all,
 *	so the only stop a debugger sees is the one under test.
 *
 *	The loop is bounded in case the clock never advances; a test that
 *	cannot fail its way out of a broken clock is a hang.
 */

extern	long	time();
extern	int	write();
extern	void	exit();

main()
{
	register long t0, t1, i;

	write(1, "SLOWPROG START\n", 15);
	t0 = time((long *)0);
	for (i = 0; i < 20000000L; i++) {
		t1 = time((long *)0);
		if (t1 - t0 >= 3)
			break;
	}
	write(1, "SLOWPROG END\n", 13);
	exit(0);
}
