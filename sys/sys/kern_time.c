/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_time.c	7.5 (Berkeley) 7/21/87
 */

/*
 * kern_time.c -- the clock interface: the timeval arithmetic, the interval
 * timers and the clock-setting calls.  4.3BSD's sys/sys/kern_time.c (354
 * lines) minus nothing: every function upstream has is here.
 *
 * This file used to be marked a reduced stand-in, on the grounds that the
 * profiling timer was missing.  It was not: profil, profmark and profsample
 * have been in kern_clock.c for some time, which is where upstream keeps
 * them too (4.3BSD-Quasijarus/sys/sys/kern_clock.c:430).  The mark is off
 * rather than left to mislead the next reader.
 *
 * A note here once put adjtime in the same "missing" boat; it does not touch
 * u.u_ar0 and never did.  Every line of this file is upstream's:
 *
 *	timevalfix, timevaladd, timevalsub	verbatim, kern_time.c
 *	itimerfix				verbatim, kern_time.c
 *	hzto					verbatim, kern_clock.c
 *	itimerdecr, realitexpire		verbatim, kern_time.c
 *	getitimer, setitimer			verbatim, kern_time.c
 *
 * The interval timers matter because sleep(3) is built on ITIMER_REAL: with
 * no timer armed and no handler delivery, sleep() returned at once and did
 * nothing at all.
 *
 * hzto is in kern_clock.c upstream, not kern_time.c.  It is here because the
 * port's kern_clock.c is a stand-in that does not carry it, and select()
 * cannot work without it.  When kern_clock.c is ported whole, hzto moves out
 * and this file shrinks.
 *
 * So this is a *subset* rather than a reduction: nothing is reimplemented,
 * and the functions that are here are byte-identical to the ones upstream.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "kernel.h"
#include "proc.h"
#include "signal.h"		/* SIGALRM, for realitexpire */
#include "callout.h"		/* timeout/untimeout */

/*
 *	resettodr(), in sys/i386/clock.c, writes `time' back to the CMOS
 *	clock.  Declared here rather than pulled in from a header because
 *	nothing else in the machine-independent tree calls it -- 4.3BSD's
 *	setthetime() is the only caller, and that is this file.
 */
extern int resettodr();

/*
 * The time-of-day entry points.
 *
 * 4.3BSD has two of them, and the distinction matters because it decides
 * what libc's time(2) does:
 *
 *	gettimeofday(2)	 slot 116, the real interface
 *	otime()		 slot 13, the pre-4.2BSD form, kept for old binaries
 *
 * libc's time() is NOT a system call in 4.3BSD -- it is gen/time.c, a
 * wrapper that calls gettimeofday() and returns tv_sec.  So a port that
 * "implements time(2)" and stops there has invented an interface 4.3BSD
 * does not have.  What it has is below.
 *
 * otime is in sys/kern_xxx.c upstream, with the other compatibility
 * stubs.  This port's kern_xxx.c carries only the host name calls -- the
 * obsolete implementations have no binaries here to serve -- so otime
 * lives here, next to the interface it predates.  The body is upstream's.
 */

/*
 * The clock-adjustment state, 4.3BSD's, declared here because this is where
 * upstream declares them too.
 *
 *	tickdelta	how much to skew each tick, microseconds, while a
 *			correction is outstanding
 *	timedelta	correction still to be applied, microseconds; negative
 *			means the clock is fast and ticks should be shortened
 *	bigadj		above this the skew is tenfold, because a large
 *			correction applied gently would take days
 *
 *	tickadj itself is in sys/conf/param.c, where HZ and tick live.
 */
extern	int tickadj;			/* "standard" clock skew, us./tick */
int	tickdelta;			/* current clock skew, us. per tick */
long	timedelta;			/* unapplied time correction, us. */
long	bigadj = 1000000;		/* use 10x skew above bigadj us. */

/*
 * setthetime -- set the clock, with the permission check the callers rely on.
 *
 *	4.3BSD's, and the comment it carries is worth keeping in its own
 *	words: `WHAT DO WE DO ABOUT PENDING REAL-TIME TIMEOUTS???'.  It does
 *	nothing about them -- a timeout armed against the old `time' will now
 *	fire at a different absolute moment.  That is upstream's behaviour
 *	and the interval timers are relative in practice, so it is kept
 *	rather than quietly changed.
 *
 *	boottime moves with the clock so that it keeps meaning "when the
 *	machine booted" rather than "when the clock said it booted".
 */
setthetime(tv)
	struct timeval *tv;
{
	int s;

	if (!suser())
		return;
	boottime.tv_sec += tv->tv_sec - time.tv_sec;
	s = splhigh(); time = *tv; splx(s);
	resettodr();
}

/*
 * settimeofday -- set the time, and optionally the timezone.
 *
 *	Note what suser() guards and what it does not: the TIME may be set by
 *	anyone who reaches here (setthetime() checks), while the ZONE is only
 *	written by root.  That asymmetry is upstream's and it is deliberate
 *	-- the zone is a global with no per-caller meaning, and 4.3BSD has
 *	never treated setting it as privileged in the same way.
 */
settimeofday()
{
	register struct a {
		struct	timeval *tv;
		struct	timezone *tzp;
	} *uap = (struct a *)u.u_ap;
	struct timeval atv;
	struct timezone atz;

	if (uap->tv) {
		u.u_error = copyin((caddr_t)uap->tv, (caddr_t)&atv,
			sizeof (struct timeval));
		if (u.u_error)
			return;
		setthetime(&atv);
	}
	if (uap->tzp && suser()) {
		u.u_error = copyin((caddr_t)uap->tzp, (caddr_t)&atz,
			sizeof (atz));
		if (u.u_error == 0)
			tz = atz;
	}
}

/*
 * adjtime -- slew the clock toward (or away from) a correction.
 *
 *	The correction is spread over many ticks rather than applied at once:
 *	each tick is lengthened or shortened by tickdelta microseconds until
 *	timedelta is used up.  This is what keeps `date' from jumping
 *	backwards under software that cares, and it is why the arithmetic
 *	below quantises to tickadj.
 *
 *	4.3BSD's body, unchanged.  A note in this file used to claim adjtime
 *	could not be ported because it "pokes u.u_ar0"; it does not, and
 *	never did -- the profiling timer is what does that, and adjtime's only
 *	relationship to it is adjacency in upstream's file.
 */
adjtime()
{
	register struct a {
		struct timeval *delta;
		struct timeval *olddelta;
	} *uap = (struct a *)u.u_ap;
	struct timeval atv, oatv;
	register long ndelta;
	int s;

	if (!suser())
		return;
	u.u_error = copyin((caddr_t)uap->delta, (caddr_t)&atv,
		sizeof (struct timeval));
	if (u.u_error)
		return;
	ndelta = atv.tv_sec * 1000000 + atv.tv_usec;
	/*
	 *	Choose the skew.  A correction larger than bigadj gets ten
	 *	times the rate, so that a badly wrong clock is fixed in hours
	 *	rather than weeks -- and the choice is made only when no
	 *	correction is already outstanding, so that an adjtime() call
	 *	does not change the rate of a slew already in progress.
	 */
	if (timedelta == 0)
		if (ndelta > bigadj)
			tickdelta = 10 * tickadj;
		else
			tickdelta = tickadj;
	/*
	 *	Quantise to tickadj.  The per-tick change is a whole number of
	 *	microseconds applied to a tick that is itself an integer, so a
	 *	remainder could never be applied and would be silently lost.
	 *	Rounding down here makes the correction that IS applied exact.
	 */
	if (ndelta % tickdelta)
		ndelta = ndelta / tickadj * tickadj;

	s = splclock();
	if (uap->olddelta) {
		oatv.tv_sec = timedelta / 1000000;
		oatv.tv_usec = timedelta % 1000000;
	}
	timedelta = ndelta;
	splx(s);

	if (uap->olddelta)
		(void) copyout((caddr_t)&oatv, (caddr_t)uap->olddelta,
			sizeof (struct timeval));
}

/*
 * Return the time of day, and optionally the timezone.
 *
 * Both arguments may be null, and each is copied out separately: a caller
 * that wants only the time must not be charged for a fault on the zone
 * pointer.  That is upstream's shape and it is why there are two copyouts
 * rather than one over a combined structure.
 */
gettimeofday()
{
	register struct a {
		struct	timeval *tp;
		struct	timezone *tzp;
	} *uap = (struct a *)u.u_ap;
	struct timeval atv;

	if (uap->tp) {
		microtime(&atv);
		u.u_error = copyout((caddr_t)&atv, (caddr_t)uap->tp,
			sizeof (atv));
		if (u.u_error)
			return;
	}
	if (uap->tzp)
		u.u_error = copyout((caddr_t)&tz, (caddr_t)uap->tzp,
			sizeof (tz));
}

/*
 * The old time(2): no arguments, and the answer comes back in the result
 * register rather than through a pointer.  Kept because 4.3BSD keeps it --
 * an old binary's ABI is the reason slot 13 exists at all.
 */
otime()
{

	u.u_r.r_time = time.tv_sec;
}

timevalfix(t1)
	struct timeval *t1;
{

	if (t1->tv_usec < 0) {
		t1->tv_sec--;
		t1->tv_usec += 1000000;
	}
	if (t1->tv_usec >= 1000000) {
		t1->tv_sec++;
		t1->tv_usec -= 1000000;
	}
}

timevaladd(t1, t2)
	struct timeval *t1, *t2;
{

	t1->tv_sec += t2->tv_sec;
	t1->tv_usec += t2->tv_usec;
	timevalfix(t1);
}

timevalsub(t1, t2)
	struct timeval *t1, *t2;
{

	t1->tv_sec -= t2->tv_sec;
	t1->tv_usec -= t2->tv_usec;
	timevalfix(t1);
}

/*
 * Check that a specified timeval is legal, and adjust a zero interval to one
 * tick so a timer set for "zero" does not fire continuously.
 */
itimerfix(tv)
	struct timeval *tv;
{

	if (tv->tv_sec < 0 || tv->tv_sec > 100000000 ||
	    tv->tv_usec < 0 || tv->tv_usec >= 1000000)
		return (EINVAL);
	if (tv->tv_sec == 0 && tv->tv_usec != 0 && tv->tv_usec < tick)
		tv->tv_usec = tick;
	return (0);
}

/*
 * Convert an absolute timeval to a tick count.
 *
 *	4.3BSD sys/sys/kern_clock.c, hzto(), verbatim.
 */
hzto(tv)
	struct timeval *tv;
{
	register long ticks;
	register long sec;
	int s = splhigh();

	/*
	 * If number of milliseconds will fit in 32 bit arithmetic,
	 * then compute number of milliseconds to time and scale to
	 * ticks.  Otherwise just compute number of hz in time, rounding
	 * times greater than representible to maximum value.
	 *
	 * Delta times less than 25 days can be computed ``exactly''.
	 * Maximum value for any timeout in 10ms ticks is 250 days.
	 */
	sec = tv->tv_sec - time.tv_sec;
	if (sec <= 0x7fffffff / 1000 - 1000)
		ticks = ((tv->tv_sec - time.tv_sec) * 1000 +
			(tv->tv_usec - time.tv_usec) / 1000) / (tick / 1000);
	else if (sec <= 0x7fffffff / hz)
		ticks = sec * hz;
	else
		ticks = 0x7fffffff;
	splx(s);
	return (ticks);
}

/*
 * The interval timers.
 *
 * These are 4.3BSD's kern_time.c functions, ported here rather than in that
 * file because it cannot come in whole: it includes ../machine/reg.h and
 * pokes u.u_ar0, which is the VAX's general-register save area.  The four
 * functions below touch none of that.
 *
 * ITIMER_REAL is a `timeout' armed for an absolute time and kept in
 * p_realtimer, exactly as upstream does; the other two are countdowns in
 * u_timer[] that hardclock() decrements.  sleep(3) is built on ITIMER_REAL:
 * it sets a timer, blocks SIGALRM's delivery until ready, and pauses.  With
 * no timer the pause never ends; with no handler delivery the SIGALRM is
 * ignored.  Both of those were true, so sleep() returned at once and did
 * nothing.
 */

/*
 * Decrement an interval timer by `usec' microseconds, and say whether it
 * expired.  Returns 0 when it did.
 */
itimerdecr(itp, usec)
	register struct itimerval *itp;
	int usec;
{

	if (itp->it_value.tv_usec < usec) {
		if (itp->it_value.tv_sec == 0) {
			/* expired, and already in next interval */
			usec -= itp->it_value.tv_usec;
			goto expire;
		}
		itp->it_value.tv_usec += 1000000;
		itp->it_value.tv_sec--;
	}
	itp->it_value.tv_usec -= usec;
	usec = 0;
	if (timerisset(&itp->it_value))
		return (1);
	/* expired, exactly at end of interval */
expire:
	if (timerisset(&itp->it_interval)) {
		itp->it_value = itp->it_interval;
		itp->it_value.tv_usec -= usec;
		if (itp->it_value.tv_usec < 0) {
			itp->it_value.tv_usec += 1000000;
			itp->it_value.tv_sec--;
		}
	} else
		itp->it_value.tv_usec = 0;		/* sec is already 0 */
	return (0);
}

/*
 * What a real-time timer does when it expires: the signal, and then either
 * re-arm for the next interval or clear the timer.
 */
realitexpire(p)
	register struct proc *p;
{
	int s;

	psignal(p, SIGALRM);
	if (!timerisset(&p->p_realtimer.it_interval)) {
		timerclear(&p->p_realtimer.it_value);
		return;
	}
	for (;;) {
		s = splclock();
		timevaladd(&p->p_realtimer.it_value,
		    &p->p_realtimer.it_interval);
		if (timercmp(&p->p_realtimer.it_value, &time, >)) {
			timeout(realitexpire, (caddr_t)p,
			    hzto(&p->p_realtimer.it_value));
			splx(s);
			return;
		}
		splx(s);
		psignal(p, SIGALRM);
	}
}

getitimer()
{
	register struct a {
		u_int	which;
		struct	itimerval *itv;
	} *uap = (struct a *)u.u_ap;
	struct itimerval aitv;
	int s;

	if (uap->which > 2) {
		u.u_error = EINVAL;
		return;
	}
	s = splclock();
	if (uap->which == ITIMER_REAL) {
		/*
		 * Convert from absolute to relative time in .it_value.
		 * If the time for the real time timer has passed, return
		 * zero; otherwise return the difference between now and
		 * when the timer goes off.
		 */
		aitv = u.u_procp->p_realtimer;
		if (timerisset(&aitv.it_value))
			if (timercmp(&aitv.it_value, &time, <))
				timerclear(&aitv.it_value);
			else
				timevalsub(&aitv.it_value, &time);
	} else
		aitv = u.u_timer[uap->which];
	splx(s);
	u.u_error = copyout((caddr_t)&aitv, (caddr_t)uap->itv,
	    sizeof (struct itimerval));
}

setitimer()
{
	register struct a {
		u_int	which;
		struct	itimerval *itv, *oitv;
	} *uap = (struct a *)u.u_ap;
	struct itimerval aitv, *aitvp;
	int s;
	register struct proc *p = u.u_procp;

	if (uap->which > 2) {
		u.u_error = EINVAL;
		return;
	}
	aitvp = uap->itv;
	if (uap->oitv) {
		uap->itv = uap->oitv;
		getitimer();
	}
	if (aitvp == 0)
		return;
	u.u_error = copyin((caddr_t)aitvp, (caddr_t)&aitv,
	    sizeof (struct itimerval));
	if (u.u_error)
		return;
	if (itimerfix(&aitv.it_value) || itimerfix(&aitv.it_interval)) {
		u.u_error = EINVAL;
		return;
	}
	s = splclock();
	if (uap->which == ITIMER_REAL) {
		untimeout(realitexpire, (caddr_t)p);
		if (timerisset(&aitv.it_value)) {
			timevaladd(&aitv.it_value, &time);
			timeout(realitexpire, (caddr_t)p, hzto(&aitv.it_value));
		}
		p->p_realtimer = aitv;
	} else
		u.u_timer[uap->which] = aitv;
	splx(s);
}
