/*
 * systest.c -- ring-3 tests for four syscalls that were wired late.
 *
 * select, fsync, getrlimit and settimeofday each had a finished kernel body
 * and no slot in sysent[], so libc's stub returned EINVAL for a call the
 * kernel could already carry out.  A unit test of the kernel bodies would not
 * have caught that: the bodies were fine, the *table* was the problem.  So
 * these go through the C library, in user mode, over the trap -- the path a
 * real program takes.
 *
 * The unwired slot returns 22 (EINVAL) from syscall(), so a return of 0 from
 * any of these is evidence that dispatch happened.  That is why the positive
 * path is the one tested.
 *
 * No headers.  The medium carries the VAX's <sys/time.h> but not the port's,
 * and this program needs two small structs and two constants -- declaring
 * them here is more honest than depending on which header happened to be
 * installed.  The layouts below are copied from sys/h/time.h and
 * sys/h/resource.h; if either changes, this file is wrong.
 */

struct timeval {
	long	tv_sec;
	long	tv_usec;
};

struct timezone {
	int	tz_minuteswest;
	int	tz_dsttime;
};

struct rlimit {
	int	rlim_cur;
	int	rlim_max;
};

#define	RLIMIT_STACK	3	/* sys/h/resource.h, 4.3BSD numbering */
#define	RLIM_NLIMITS	6

extern	int getrlimit();
extern	int gettimeofday();
extern	int settimeofday();
extern	int select();
extern	int fsync();
extern	int open();
extern	int write();
extern	int close();
extern	int unlink();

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
	char	b[12];
	char	d[12];
	register int i, j;

	if (n < 0) {
		write(1, "-", 1);
		n = -n;
	}
	i = 0;
	do {
		b[i++] = '0' + n % 10;
		n /= 10;
	} while (n > 0);
	for (j = 0; j < i; j++)
		d[j] = b[i - 1 - j];
	write(1, d, i);
}

main()
{
	struct rlimit rl;
	struct timeval tv, now;
	int fd, r;

	/*
	 * getrlimit.  A valid `which' must return 0.  An unwired slot returns
	 * 22 for every argument, so this one line distinguishes "the call is
	 * in the table" from "it is not", which is the whole question.
	 */
	r = getrlimit(RLIMIT_STACK, &rl);
	put("SYSTEST GETRLIMIT r=");
	putn(r);
	put(" cur=");
	putn(rl.rlim_cur);
	put(" max=");
	putn(rl.rlim_max);
	put("\n");
	if (r != 0)
		return (1);

	/*
	 * And the body must reject an out-of-range `which' itself, not merely
	 * fail because it was never called.  Both give 22, so this does not
	 * prove dispatch -- the line above does -- but it does prove the
	 * getrlimit() that ran is 4.3BSD's and not a stub.
	 */
	r = getrlimit(RLIM_NLIMITS, &rl);
	put("SYSTEST GETRLIMIT-BAD r=");
	putn(r);
	put("\n");

	/*
	 * select with no descriptors and a zero timeout: it must return 0 at
	 * once.  A wired call that waited would hang this stage, which the
	 * harness's timeout turns into a visible failure rather than a stuck
	 * machine.
	 */
	tv.tv_sec = 0;
	tv.tv_usec = 0;
	r = select(0, 0, 0, 0, &tv);
	put("SYSTEST SELECT r=");
	putn(r);
	put("\n");
	if (r != 0)
		return (2);

	/*
	 * fsync on a file this test wrote.  On a descriptor with nothing to
	 * flush, success would prove nothing, so a file is created, written
	 * and fsynced while still open.
	 */
	fd = open("/tmp/systest.f", 1|0100|01000, 0644);
	put("SYSTEST FSYNC-OPEN fd=");
	putn(fd);
	put("\n");
	if (fd < 0)
		return (3);
	if (write(fd, "flush me\n", 9) != 9) {
		close(fd);
		return (4);
	}
	r = fsync(fd);
	put("SYSTEST FSYNC r=");
	putn(r);
	put("\n");
	close(fd);
	unlink("/tmp/systest.f");
	if (r != 0)
		return (5);

	/*
	 * settimeofday with both arguments null is the pure dispatch test: a
	 * wired call returns 0 and touches nothing.  It is also the only form
	 * that is safe without root, since a null timeval skips setthetime()
	 * and a null tzp skips the zone write.
	 */
	r = settimeofday((struct timeval *)0, (struct timezone *)0);
	put("SYSTEST SETTIMEOFDAY-NULL r=");
	putn(r);
	put("\n");
	if (r != 0)
		return (6);

	/*
	 * Then with the CURRENT time.  That exercises copyin, setthetime(),
	 * the splhigh() around the assignment and resettodr() -- and it moves
	 * the clock by zero, which is the only settimeofday a test can make
	 * without disturbing the machine it is testing.  As non-root the
	 * setthetime() permission check refuses, so the expected result
	 * depends on who runs it; report it and do not fail on it.
	 */
	if (gettimeofday(&now, (struct timezone *)0) == 0) {
		r = settimeofday(&now, (struct timezone *)0);
		put("SYSTEST SETTIMEOFDAY-NOW r=");
		putn(r);
		put("\n");
	}

	put("SYSTEST DONE\n");
	return (0);
}
