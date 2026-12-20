/*
 * forktest.c -- how many processes can this machine actually run?
 *
 *	The port used to answer "61" by construction: every process was given
 *	a contiguous 1MB window up front, so the page pool divided by 256
 *	was the limit, and a fork past it left the child with no memory at
 *	all.  Demand paging removed that: a process now holds only the pages
 *	it has touched, and a fork copies only those.
 *
 *	So the old number is meaningless and the new one has to be measured
 *	rather than derived -- per-process usage depends on what the
 *	programs do.  This forks until fork() refuses, which is the question
 *	the limit is the answer to.
 *
 *	Children pause rather than exit: a child that exits immediately
 *	gives its memory back and the count would measure nothing but the
 *	loop.
 *
 *	Reports:
 *	  FORKLIMIT <n>       how many children were created
 *	  FORKREFUSED <errno> the error from the fork that failed
 *	  FORKLIMIT-OK        the failure was EAGAIN (11), not a crash
 *
 *	EAGAIN is the 4.3BSD idiom for a full table and is what a program
 *	already handles.  Anything else -- a crash, a hang, a child with no
 *	memory -- is the bug this is looking for.
 */

#define	MAXKIDS	200
#define	EAGAIN	11

extern int	errno;

static int	kids[MAXKIDS];

putsA(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	write(2, s, n);
}

putnumA(n)
	register int n;
{
	char b[12];
	register int i;

	if (n < 0) {
		write(2, "-", 1);
		n = -n;
	}
	if (n == 0) {
		write(2, "0", 1);
		return;
	}
	i = 0;
	while (n > 0) {
		b[i++] = '0' + n % 10;
		n = n / 10;
	}
	while (i > 0)
		write(2, &b[--i], 1);
}

main()
{
	register int nkids, pid, e, i;

	putsA("FORKTEST-START\n");

	nkids = 0;
	e = 0;
	for (i = 0; i < MAXKIDS; i++) {
		pid = fork();
		if (pid == 0) {
			/*
			 * A child.  Pause forever so its memory stays
			 * allocated; the parent kills it at the end.
			 */
			for (;;)
				pause();
		}
		if (pid < 0) {
			e = errno;
			break;
		}
		kids[nkids] = pid;
		nkids++;
	}

	putsA("FORKLIMIT ");
	putnumA(nkids);
	putsA("\nFORKREFUSED ");
	putnumA(e);
	putsA("\n");
	if (e == EAGAIN)
		putsA("FORKLIMIT-OK\n");
	else
		putsA("FORKLIMIT-UNEXPECTED\n");

	/*
	 * Take the children down.  They are paused forever, and leaving a
	 * hundred of them behind would make the next check's timing
	 * meaningless -- init would spend its time in the scheduler.
	 */
	for (i = 0; i < nkids; i++)
		(void) kill(kids[i], 9);
	(void) sleep(1);
	putsA("FORKTEST-DONE\n");
	return (0);
}
