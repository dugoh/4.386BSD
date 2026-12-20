/*
 * vforktest -- is a vfork parent released when its child EXECs?
 *
 *	4.3BSD releases the parent at exec: the child clears SVFORK, wakes
 *	the parent, and waits for SVFDONE.  This port cleared SVFORK only in
 *	exit(), so a vfork child that exec'd left the parent asleep until
 *	the exec'd program FINISHED.  `cc' runs every stage under vfork(),
 *	so its pipeline serialised instead of overlapping -- invisible,
 *	because everything still worked, just one stage at a time.
 *
 *	The measurement is the wall clock the parent sees.  It reads the
 *	time, calls vfork, and reads it again as soon as vfork returns.  The
 *	child execs a program that takes three seconds:
 *
 *		VFORKTEST RESUME 0     released at exec -- correct
 *		VFORKTEST RESUME 3     released at exit    -- the bug
 *
 *	A tolerance of one second, because the clock has one-second
 *	resolution and the parent resumes on a tick boundary.
 *
 *	The child runs FIRST under vfork, so the parent's first read is
 *	before the fork and its second is after the handshake.  The
 *	variables it uses across that gap live in the parent's memory, which
 *	the child shares -- so the child touches none of them and execs
 *	immediately.
 */

#include <stdio.h>

extern	int	errno;
extern	int	vfork();
extern	int	wait();
extern	long	time();
extern	int	execv();
extern	void	exit();

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putnum(n)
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

main()
{
	register int kid;
	int st;
	long t0, t1;
	char *av[2];
	char *ev[1];

	put("VFORKTEST START\n");

	t0 = time((long *)0);
	kid = vfork();
	if (kid < 0) {
		put("VFORKTEST FORK-FAIL\n");
		exit(1);
	}
	if (kid == 0) {
		/*
		 * Nothing here but the exec: the child shares the parent's
		 * memory and its stack, so it must not touch either.
		 */
		av[0] = "/usr/bin/slowprog";
		av[1] = (char *)0;
		ev[0] = (char *)0;
		(void)execv("/usr/bin/slowprog", av);
		exit(1);
	}
	t1 = time((long *)0);

	put("VFORKTEST RESUME ");
	putnum((int)(t1 - t0));
	put("\n");

	/*
	 * And let the child finish, so the machine has nothing left over
	 * when the next test runs.
	 */
	st = 0;
	while (wait(&st) != kid)
		;
	put("VFORKTEST DONE\n");
	exit(0);
}
