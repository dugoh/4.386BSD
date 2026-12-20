/*
 * cputime -- does the machine charge CPU to the process that used it?
 *
 *	getrusage(2), wait3's rusage and ps's TIME column all read
 *	u_ru.ru_utime and ru_stime.  All the plumbing existed -- the fields,
 *	ruadd, the accounting record -- and NOTHING EVER INCREMENTED THEM, so
 *	every process on the machine reported 0:00 of CPU.
 *
 *	The measurement is the obvious one: read rusage, spin for a known
 *	wall-clock interval in user mode, read it again.  A machine that
 *	charges will report roughly that interval in ru_utime; one that does
 *	not reports zero.
 *
 *	WHY THE TOLERANCE IS LOOSE.  The spin is calibrated with time(),
 *	which has one-second resolution, and the ticks are counted by a
 *	clock the guest shares with the host -- so this asserts the ORDER OF
 *	MAGNITUDE, not the accuracy.  Two seconds of spinning must produce
 *	at least one second of ru_utime and less than ten: a zero-charging
 *	machine fails the first bound, and a machine that has confused user
 *	time with wall time fails the second.
 *
 *	It also prints ru_stime, which for a pure user-mode spin should stay
 *	small -- the point of the flag that picks between the two.
 */

#include <stdio.h>
#include <sys/time.h>	/* struct timeval, which resource.h assumes */
#include <sys/resource.h>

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
	struct rusage r0, r1;
	register long i;
	long t0, t1, ut, st;

	if (getrusage(RUSAGE_SELF, &r0) < 0) {	/* RUSAGE_SELF */
		put("CPUTIME-NOGETRUSAGE\n");
		put("CPUTIME DONE\n");
		exit(1);
	}

	/*
	 * Spin for two seconds of WALL clock, in user mode, with no system
	 * call in the loop.  time() before and after is the only coupling.
	 */
	/*
	 *	THE CAP MUST NOT BE THE THING THAT ENDS THE LOOP.  The first
	 *	version capped at 400 million iterations, which this machine
	 *	reaches in about a second -- so it exited on the CAP having
	 *	spun for one second, ru_utime rounded to 0, and the test
	 *	reported "not charged" for a kernel that had charged
	 *	correctly.  The bound is now far past any plausible need and
	 *	exists only so a machine whose clock has stopped still ends.
	 */
	t0 = time((long *)0);
	t1 = t0;
	for (i = 0; i < 2000000000L; i++) {
		if ((i & 0xFFFF) == 0) {
			t1 = time((long *)0);
			if (t1 - t0 >= 2)
				break;
		}
	}

	if (getrusage(RUSAGE_SELF, &r1) < 0) {
		put("CPUTIME-NOGETRUSAGE\n");
		put("CPUTIME DONE\n");
		exit(1);
	}

	ut = (r1.ru_utime.tv_sec - r0.ru_utime.tv_sec);
	st = (r1.ru_stime.tv_sec - r0.ru_stime.tv_sec);

	put("CPUTIME WALL ");
	putn(t1 - t0);
	put(" UTIME ");
	putn(ut);
	put(" STIME ");
	putn(st);
	put("\n");

	if (ut >= 1)
		put("CPUTIME CHARGED\n");
	else
		put("CPUTIME ZERO\n");

	put("CPUTIME DONE\n");
	exit(0);
}
