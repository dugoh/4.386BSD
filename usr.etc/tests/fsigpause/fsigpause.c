/*
 * fsigpause -- does sigpause(2) pause, and does it restore the right mask?
 *
 *	sigpause(mask) installs `mask` and blocks until a signal arrives, so
 *	that a signal cannot be delivered between testing a flag and going to
 *	sleep.  The classic use is sleep(3): block SIGALRM, arm the timer,
 *	pause with it unblocked, and be sure that coming back has not lost it.
 *
 *	Three things have to be true, and this port had none of them:
 *
 *	1. IT MUST ACTUALLY PAUSE.  The port slept `while (p_sig == 0)', so
 *	   a signal that was already pending but still blocked by the pause
 *	   mask ended the pause immediately.  A program that paused with
 *	   SIGALRM blocked while it dealt with SIGINT would return from
 *	   every pause at once, and the usual `while (!flag) sigpause(m)'
 *	   becomes a spin.  The measurement here is the clock: the pause
 *	   must stay asleep for about as long as the alarm is set for.
 *
 *	2. IT MUST RETURN -1/EINTR.  Upstream never returns at all -- the
 *	   signal is taken out of the sleep by issig() and longjmps -- so
 *	   the value comes from the calling convention, and a pause
 *	   interrupted by a signal is EINTR.  This port returned 0.
 *
 *	3. THE OLD MASK MUST COME BACK.  After the handler has run, the
 *	   mask in force must be the one from BEFORE the pause, not the one
 *	   the pause installed.  That is 4.3BSD's SOMASK, and without it a
 *	   program that blocked SIGINT around a pause would come out of it
 *	   with SIGINT unblocked -- the very window sigpause exists to
 *	   close.
 *
 *	The test therefore leaves SIGUSR1 pending AND blocked across the
 *	pause, waits for SIGALRM, and checks all three afterwards.
 */

#include <stdio.h>
#include <signal.h>

extern	int	kill();
extern	int	getpid();
extern	int	alarm();
extern	int	errno;
extern	int	sigblock();
extern	int	sigsetmask();
extern	int	sigpause();
extern	long	time();
extern	void	exit();

#define	EINTR		4		/* sys/errno.h */

int	alrm_seen;
int	usr_seen;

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
	char b[24];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n < 0) {
		put("-");
		n = -n;
	}
	if (n == 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

onalrm(sig)
	int sig;
{

	alrm_seen++;
	(void)sig;
}

onusr(sig)
	int sig;
{

	usr_seen++;
	(void)sig;
}

main()
{
	long t0, t1, el;
	int r, e, cur, old, bad;

	put("FSIGPAUSE START\n");
	bad = 0;

	(void)signal(SIGALRM, onalrm);
	(void)signal(SIGUSR1, onusr);

	/*
	 *	SIGUSR1 pending and blocked; it must NOT be able to end the
	 *	pause below.
	 */
	old = sigblock(sigmask(SIGUSR1));
	(void)kill(getpid(), SIGUSR1);
	put("FSIGPAUSE PENDING\n");

	/*
	 *	Pause with everything blocked except SIGALRM: the alarm ends
	 *	it, and the blocked SIGUSR1 must not.
	 */
	t0 = time((long *)0);
	(void)alarm(2);
	errno = 0;
	r = sigpause(~sigmask(SIGALRM));
	e = errno;
	t1 = time((long *)0);
	el = t1 - t0;

	put("FSIGPAUSE ELAPSED ");
	putn(el);
	put(" r ");
	putn(r);
	put(" errno ");
	putn(e);
	put(" alrm ");
	putn(alrm_seen);
	put(" usr ");
	putn(usr_seen);
	put("\n");

	if (alrm_seen != 1) {
		put("FSIGPAUSE BUG-NO-ALARM\n");
		bad++;
	}
	/*
	 *	It must have slept.  One second of slack: time() has
	 *	one-second resolution and this guest may be sharing a core.
	 */
	if (el < 1) {
		put("FSIGPAUSE BUG-DID-NOT-PAUSE\n");
		bad++;
	}
	if (r != -1 || e != EINTR) {
		put("FSIGPAUSE BUG-NO-EINTR\n");
		bad++;
	}
	if (usr_seen != 0) {
		put("FSIGPAUSE BUG-USR-DELIVERED-EARLY\n");
		bad++;
	}

	/*
	 *	The mask restoration: SIGUSR1 must STILL be blocked, and
	 *	SIGALRM must not be.
	 */
	cur = sigblock(0);
	put("FSIGPAUSE MASKS ");
	putn(cur & (sigmask(SIGUSR1) | sigmask(SIGALRM) | sigmask(SIGINT)));
	put("\n");
	if ((cur & sigmask(SIGUSR1)) == 0) {
		put("FSIGPAUSE BUG-MASK-LOST\n");
		bad++;
	}
	/*
	 *	SIGINT is the signal that tells the two masks apart: the pause
	 *	blocked it (only SIGALRM was unblocked) and the mask from
	 *	BEFORE the pause did not.  Without 4.3BSD's SOMASK the handler's
	 *	sigreturn restores the pause mask, so SIGINT stays blocked --
	 *	which is the bug, and the first version of this check did not
	 *	look at it because it only examined a signal that both masks
	 *	blocked.
	 */
	if (cur & sigmask(SIGINT)) {
		put("FSIGPAUSE BUG-SOMASK\n");
		bad++;
	}

	/*
	 *	And with SIGUSR1 unblocked, the signal left pending all this
	 *	time must be delivered now.
	 */
	(void)sigsetmask(old);
	put("FSIGPAUSE USR ");
	putn(usr_seen);
	put("\n");
	if (usr_seen != 1) {
		put("FSIGPAUSE BUG-PENDING-LOST\n");
		bad++;
	}

	if (bad) {
		put("FSIGPAUSE RESULT wrong\n");
		put("FSIGPAUSE DONE\n");
		exit(1);
	}
	put("FSIGPAUSE RESULT ok\n");
	put("FSIGPAUSE DONE\n");
	exit(0);
}
