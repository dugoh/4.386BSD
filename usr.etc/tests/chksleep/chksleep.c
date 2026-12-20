/*
 * chksleep.c -- does sleep(3) actually sleep?
 *
 * sleep() is 4.3BSD's, built on setitimer(ITIMER_REAL) plus a SIGALRM
 * handler and sigpause().  All three were missing or unwired at some point:
 * setitimer (83) and sigpause (111) answered EINVAL, and a signal marked
 * caught never ran its handler.  So sleep() returned immediately and
 * anything that waited on it spun.
 *
 * This measures the clock instead of trusting the call: time() before and
 * after must differ by at least the number of seconds asked for.  The
 * machine's clock is the QEMU start date plus ticks, so this is a real
 * measurement and not a loop-counter guess.
 */

extern	unsigned alarm();
extern	int sleep();
extern	long time();
extern	int write();

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
	return (n);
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

main()
{
	long t0, t1;
	int r;

	t0 = time((long *)0);
	r = sleep(2);
	t1 = time((long *)0);

	put("SLEEP t0 ");
	putnum(t0);
	put(" t1 ");
	putnum(t1);
	put("\n");

	/*
	 * Two seconds asked for; the clock must show it.  One second of slack
	 * for a tick arriving just after t1 is read.
	 */
	if (t1 - t0 < 2) {
		put("SLEEP-NOWAIT sleep returned without sleeping\n");
		return (1);
	}
	if (r != 0) {
		put("SLEEP-RESIDUE sleep returned a residual\n");
	}
	put("SLEEP-OK\n");
	return (0);
}
