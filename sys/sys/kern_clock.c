/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_clock.c	7.2 (Berkeley) 11/3/86
 */

/*
 * kern_clock.c -- the timeout queue.
 *
 * timeout(), untimeout() and softclock() are 4.3BSD's, from
 * sys/kern_clock.c.  They live here rather than in i386/clock.c because
 * nothing in them knows what a machine is: they walk a sorted list and call
 * functions, and the sorted list is data.
 *
 * softclock() is what runs a due timeout.  On the VAX it is called from
 * hardclock() at the end of the tick; here clkintr() calls it.
 *
 * hardclock() is also here now, which is where 4.3BSD keeps it: the tick is
 * a machine event, but what a tick *means* -- charging time to the running
 * process, ramping its cpu estimate, recomputing its priority, advancing the
 * time of day -- is not.  i386/clock.c's clkintr() is the interrupt; this is
 * what it does with the tick.
 *
 * Not here yet: statclock()/gatherstats(), which need a statistical profiler.
 */

/*
 * The VAX half of hardclock() below takes pc and ps and tests PSL_IPL, so
 * it needs machine/reg.h, psl.h, mtpr.h and clock.h, plus vm.h and
 * text.h and dkstat.h -- the includes 4.3BSD's kern_clock.c opens with
 * (text.h after proc.h, because struct text holds a struct proc
 * pointer; dkstat.h because gatherstats() charges per-drive time).
 * This machine's half takes a flags word and reads none of them, so
 * they were dropped with the signature.
 */
#if defined(vax) || defined(tahoe)
#include <machine/reg.h>
#include <machine/psl.h>
#include <machine/mtpr.h>
#include <machine/clock.h>
#include "vm.h"
#include "dkstat.h"		/* DK_NDRIVE, dk_busy, dk_time: gatherstats */
#endif
#if defined(i386)
#include "dkstat.h"		/* cp_time, dk_busy, dk_time: the tick samples them */
/*
 * dk_ndrive -- the number of drive slots iostat(1) and vmstat(1) read.
 *
 *	Upstream defines this beside gatherstats() in the VAX half; the
 *	i386 half needs the same value, or both programs exit with
 *	"dk_ndrive 0" before reading anything.  The dk arrays themselves
 *	are DK_NDRIVE long and the wd driver uses the unit number as the
 *	dk slot (wd0 is slot 0).
 */
int	dk_ndrive = DK_NDRIVE;
#endif

#include "param.h"
#include "systm.h"
#include "callout.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#if defined(vax) || defined(tahoe)
#include "text.h"		/* x_rssize, which the VAX half sums */
#endif
#include "time.h"
#include "kernel.h"

/*
 * profil(2) and the sampling it sets up.
 *
 *	profil() itself is upstream's and is three assignments: it records
 *	where the buffer is, how big, and how to map a pc onto it.  The
 *	sampling is addupc()'s, and 4.3BSD calls it from two places -- the
 *	clock, with the pc the interrupt interrupted, and trap() for a fault
 *	a user program took.
 *
 *	THE PORT'S ONE DEPARTURE, and why it is not a shortcut.  Upstream
 *	writes the sample into the user's buffer from inside the clock
 *	interrupt, guarded by the VAX's `probew'.  This port's equivalent of
 *	probew is copyin/copyout, which work by arming u.u_copylab and taking
 *	a fault on purpose -- and arming that label in interrupt context
 *	would overwrite the label of a process that is inside a copyin of its
 *	own.  So the pc is RECORDED at the tick and the write is done a
 *	moment later, in userret(), which runs in the process's own context
 *	and is where sendsig() already does its copyout for exactly this
 *	reason.
 *
 *	The sample is therefore attributed to the pc that was interrupted at
 *	the tick, which is what a sampling profiler wants; it is written one
 *	dispatch later.  Nothing observable differs, and the write can no
 *	longer corrupt a copyin's recovery point.
 */
int	prof_pc;		/* pc to charge on the next userret() */
int	prof_pending;		/* and whether there is one */

/*
 * profil -- syscall 44.
 */
profil()
{
	register struct a {
		short	*bufbase;
		unsigned bufsize;
		unsigned pcoffset;
		unsigned pcscale;
	} *uap = (struct a *)u.u_ap;
	register struct uprof *upp = &u.u_prof;

	upp->pr_base = uap->bufbase;
	upp->pr_size = uap->bufsize;
	upp->pr_off = uap->pcoffset;
	upp->pr_scale = uap->pcscale;
	prof_pending = 0;

	/*
	 * Turning profiling off (scale 0) also stops a sample that was
	 * recorded but not yet written, which is what upstream gets by
	 * doing the work in one place.
	 */
}

/*
 * profmark -- remember a pc to sample at the next return to user mode.
 *
 *	Called from the clock (through irq0, which knows the interrupted
 *	eip) and from trap() for a user-mode fault.  Cheap enough for an
 *	interrupt: two stores, and it does nothing at all unless somebody
 *	asked to be profiled.
 */
profmark(pc)
	int pc;
{

	if (u.u_prof.pr_scale == 0 || u.u_prof.pr_base == (short *)0)
		return;
	prof_pc = pc;
	prof_pending = 1;
}

/*
 * profsample -- charge the recorded pc to the process's profile buffer.
 *
 *	The scaling is upstream's exactly: offset the pc, halve it, multiply
 *	by half the scale, shift down 14, force even, and range-check against
 *	pr_size.  The arithmetic is done in two pieces so it cannot overflow
 *	a 32-bit int; see the note in the body.
 *
 *	A fault writing the buffer turns profiling OFF rather than killing
 *	the process -- 4.3BSD's rule, and the sensible one: a program that
 *	freed its own buffer should stop being profiled, not die.
 */
profsample()
{
	register struct uprof *prof = &u.u_prof;
	register unsigned off, i, idx;
	short	v;

	if (!prof_pending)
		return;
	prof_pending = 0;
	if (prof->pr_scale == 0 || prof->pr_base == (short *)0)
		return;

	off = (unsigned)prof_pc - prof->pr_off;
	if ((int)off < 0)
		return;
	off >>= 1;
	i = prof->pr_scale >> 1;
	/*
	 *	off * i >> 14, without a 64-bit multiply.
	 *
	 *	pr_scale is a fraction in 65536ths, so i <= 0x8000; the low
	 *	half of off is < 2^14, so the second term cannot overflow.
	 *	The first term can -- and when it does the index is far past
	 *	any buffer, so it is dropped there rather than computed.
	 */
	if ((off >> 14) >= prof->pr_size)
		return;
	idx = ((off >> 14) * i) + (((off & 0x3fff) * i) >> 14);
	idx &= ~1;
	if (idx >= prof->pr_size)
		return;
	/*
	 *	A short, two-byte aligned and wholly inside the buffer.  Read,
	 *	increment, write -- through copyin/copyout so a bad address is
	 *	a clean failure and not a fault inside the kernel.
	 */
	if (copyin((caddr_t)prof->pr_base + idx, (caddr_t)&v, sizeof (v)))
		goto fault;
	v += 1;
	if (copyout((caddr_t)&v, (caddr_t)prof->pr_base + idx, sizeof (v)))
		goto fault;
	return;
fault:
	prof->pr_scale = 0;
}

/*
 * Bump a timeval by a small number of usec's.  4.3BSD's macro, from the top
 * of its kern_clock.c.
 */
#define BUMPTIME(t, usec) { \
	register struct timeval *tp = (t); \
 \
	tp->tv_usec += (usec); \
	if (tp->tv_usec >= 1000000) { \
		tp->tv_usec -= 1000000; \
		tp->tv_sec++; \
	} \
}

/*
 * hardclock -- the tick.
 *
 * Called from clkintr() with interrupts already off.  The order is
 * 4.3BSD's, and the two halves each matter:
 *
 *   - the timeout queue ages and due callouts run (softclock);
 *   - the running process is charged for the tick, and its user priority
 *     recomputed every fourth tick.
 *
 * The second half is what makes the scheduler fair.  p_cpu ramps up
 * linearly while a process runs and decays exponentially in schedcpu(), so
 * a process that has been using the cpu drops to a worse run queue and
 * eventually loses to one that has not.  Without this charging, every
 * process keeps the priority it started with and round-robin has nothing to
 * round-robin on.
 *
 * The `noproc' test is 4.3BSD's: noproc is 1 exactly when there is no
 * current process (before init exists), and charging a process that is not
 * running would be fiction.
 */
/*
 * hardclock -- the 100Hz tick.  BOTH HALVES.
 *
 *	The two signatures are the machine difference stated plainly: the VAX
 *	takes the interrupted pc and ps because its clock device interrupts with
 *	them; this machine's timer pushes a flags word.  Everything else in the
 *	function -- the callouts, the CPU accounting, the profiling -- is shared
 *	logic.  Within it, 4.3BSD reads p_rssize (which its vm code keeps)
 *	and this port counts mapped pages instead, because p_rssize was never
 *	written here.
 */
#if defined(i386)

hardclock(usermode)
	int usermode;		/* the interrupted frame was in ring 3 */
{
	register struct callout *p1;
	register struct proc *p;
	register int delta;
	int needsoft = 0;

	extern int tickdelta, hardticks;
	extern long timedelta;

	hardticks++;

	p1 = calltodo.c_next;
	while (p1) {
		if (--p1->c_time > 0)
			break;
		needsoft = 1;
		if (p1->c_time == 0)
			break;
		p1 = p1->c_next;
	}

	/*
	 *	Advance the time of day.
	 *
	 *	A correction from adjtime(2) is applied by SKEWING the tick
	 *	rather than by jumping the clock: a tick is lengthened or
	 *	shortened by tickdelta microseconds until timedelta is used
	 *	up.  Software that measures intervals therefore never sees the
	 *	clock go backwards, which is the whole reason adjtime exists
	 *	next to settimeofday.
	 *
	 *	timedelta is signed: positive means the clock is slow and ticks
	 *	must be lengthened, negative means fast and shortened.  Both
	 *	branches move the correction toward zero by exactly the amount
	 *	they apply, so the slew ends when the correction is gone.
	 */
	if (timedelta == 0)
		BUMPTIME(&time, tick)
	else {
		if (timedelta < 0) {
			delta = tick - tickdelta;
			timedelta += tickdelta;
		} else {
			delta = tick + tickdelta;
			timedelta -= tickdelta;
		}
		BUMPTIME(&time, delta)
	}

	/*
	 *	CHARGE THE TICK TO THE PROCESS, on the side it was running on.
	 *
	 *	4.3BSD's rule (kern_clock.c:38-56): `if (USERMODE(ps))' bump
	 *	ru_utime, else bump ru_stime -- and the else is guarded by
	 *	noproc, because a tick that lands while the scheduler is
	 *	idling belongs to no process and must not be charged to
	 *	whatever u.u_procp happens to hold.
	 *
	 *	Nothing did this before, and the noise it made was in three
	 *	places at once: getrusage(2) returned zeros, wait3's rusage
	 *	described a child that had used no CPU, and ps's TIME column
	 *	read 0:00 for every process on the machine.  All of the
	 *	plumbing was already there -- u_ru, ruadd, the accounting
	 *	record -- and the counter they all read was simply never
	 *	incremented.
	 *
	 *	WHY THE FLAG COMES FROM THE INTERRUPT STUB: by the time this
	 *	runs the CPU is in ring 0 whatever it was doing, so the mode
	 *	has to be captured where the hardware recorded it.  See
	 *	i386/locore.s, _irq0.
	 */
	/*
	 *	Braces around each arm, and no semicolon after BUMPTIME: the
	 *	macro expands to a `{ ... }' block, so `if (x) { ... }; else'
	 *	is a syntax error.  The two existing uses above have no
	 *	semicolon for the same reason.
	 */
	if (usermode) {
		BUMPTIME(&u.u_ru.ru_utime, tick)
		/*
		 *	ITIMER_VIRTUAL counts CPU time the process actually
		 *	spent in USER mode, which is why it lives in this arm
		 *	and not after the branch: a system call must not
		 *	advance a virtual timer.
		 */
		if (timerisset(&u.u_timer[ITIMER_VIRTUAL].it_value) &&
		    itimerdecr(&u.u_timer[ITIMER_VIRTUAL], tick) == 0)
			psignal(u.u_procp, SIGVTALRM);
	} else if (!noproc) {
		BUMPTIME(&u.u_ru.ru_stime, tick)
	}

	/*
	 *	ITIMER_PROF counts user PLUS system time, so it advances on
	 *	every tick that has a process behind it, whichever side the
	 *	tick landed on.  RLIMIT_CPU is the same quantity and is
	 *	checked in the same place.
	 *
	 *	4.3BSD's rule for the limit (kern_clock.c:67-83): at the SOFT
	 *	limit the process gets SIGXCPU and the soft limit moves up by
	 *	five seconds, so a program that handles the signal is not
	 *	killed for the sin of continuing; at the HARD limit it gets
	 *	SIGKILL, which cannot be caught.  Both compare against
	 *	`used + 1' so that a limit of zero means "one second".
	 */
	if (!noproc) {
		register long used;

		used = u.u_ru.ru_utime.tv_sec + u.u_ru.ru_stime.tv_sec;

		if (used + 1 > u.u_rlimit[RLIMIT_CPU].rlim_cur) {
			psignal(u.u_procp, SIGXCPU);
			if (u.u_rlimit[RLIMIT_CPU].rlim_cur <
			    u.u_rlimit[RLIMIT_CPU].rlim_max)
				u.u_rlimit[RLIMIT_CPU].rlim_cur += 5;
		}
		if (used + 1 > u.u_rlimit[RLIMIT_CPU].rlim_max)
			psignal(u.u_procp, SIGKILL);

		if (timerisset(&u.u_timer[ITIMER_PROF].it_value) &&
		    itimerdecr(&u.u_timer[ITIMER_PROF], tick) == 0)
			psignal(u.u_procp, SIGPROF);

		/*
		 *	Resident set, sampled on the same tick and for the same
		 *	reason: this is the one process that is certainly
		 *	running, so its window can be counted now rather than
		 *	waiting for vmmeter()'s once-a-second sweep, and the
		 *	setpri() call a few lines down needs a current value to
		 *	decide whether to charge the "over its resident limit"
		 *	penalty.
		 *
		 *	ru_idrss is the integral of p_rssize over CPU time and
		 *	ru_maxrss its peak; both were declared in <resource.h>
		 *	and never written.  Text is included in both -- see the
		 *	note in vmmeter() -- which is a superset of upstream's
		 *	p_rssize+x_rssize split, and is stated here so the
		 *	number is not mistaken for the VAX one.
		 */
		{
			extern int pmap_slotpages();
			register long s;

			s = u.u_procp->p_rssize =
			    pmap_slotpages(u.u_procp->p_ndx);
			u.u_ru.ru_idrss += s;
			/*
			 *	ru_ixrss stays 0: it is meant to be the text
			 *	share alone, and the number above already
			 *	counts text.  Adding a separate text figure
			 *	would double-count it, and inventing one to
			 *	fill the field would be worse than a zero that
			 *	is explained.
			 */
			if (s > u.u_ru.ru_maxrss)
				u.u_ru.ru_maxrss = s;
		}
	}

	if (!noproc) {
		p = u.u_procp;
		/*
		 * p_cpu is a signed char and wraps at 128; 4.3BSD decrements
		 * it rather than letting it go negative, so that a process
		 * that has run for a very long time does not suddenly look
		 * like one that has run for none.
		 */
		p->p_cpticks++;
		if (++p->p_cpu == 0)
			p->p_cpu--;
		if ((p->p_cpu & 3) == 0) {
			(void) setpri(p);
			if (p->p_pri >= PUSER)
				p->p_pri = p->p_usrpri;
		}
	}

	/*
	 *	CPU AND DISK STATISTICS, 4.3BSD's gatherstats().
	 *
	 *	The VAX gathers these under an alternate statistics clock, or
	 *	from hardclock when there is none.  This machine has one
	 *	clock and no alternate, so the accounting runs here on every
	 *	tick: charge the tick to user, nice, system or idle, and
	 *	sample every drive whose dk_busy bit is set into dk_time[].
	 *
	 *	idlehalt is set by idle() around its hlt(), because the tick
	 *	that wakes a halted processor interrupted no process and is
	 *	idle time rather than kernel time.
	 */
	{
		extern int idlehalt;
		register int cpstate, s;

		if (usermode) {
			if (!noproc && u.u_procp->p_nice > NZERO)
				cpstate = CP_NICE;
			else
				cpstate = CP_USER;
		} else if (idlehalt)
			cpstate = CP_IDLE;
		else
			cpstate = CP_SYS;
		cp_time[cpstate]++;
		for (s = 0; s < DK_NDRIVE; s++)
			if (dk_busy & (1 << s))
				dk_time[s]++;
	}

	if (needsoft)
		softclock((caddr_t)0, 0);
}
#else /* vax, tahoe -- 4.3BSD's hardclock, verbatim */

hardclock(pc, ps)
	caddr_t pc;
	int ps;
{
	register struct callout *p1;
	register struct proc *p;
	register int s;
	int needsoft = 0;
	extern int tickdelta;
	extern long timedelta;

	/*
	 * Update real-time timeout queue.
	 * At front of queue are some number of events which are ``due''.
	 * The time to these is <= 0 and if negative represents the
	 * number of ticks which have passed since it was supposed to happen.
	 * The rest of the q elements (times > 0) are events yet to happen,
	 * where the time for each is given as a delta from the previous.
	 * Decrementing just the first of these serves to decrement the time
	 * to all events.
	 */
	p1 = calltodo.c_next;
	while (p1) {
		if (--p1->c_time > 0)
			break;
		needsoft = 1;
		if (p1->c_time == 0)
			break;
		p1 = p1->c_next;
	}

	/*
	 * Charge the time out based on the mode the cpu is in.
	 * Here again we fudge for the lack of proper interval timers
	 * assuming that the current state has been around at least
	 * one tick.
	 */
	if (USERMODE(ps)) {
		if (u.u_prof.pr_scale)
			needsoft = 1;
		/*
		 * CPU was in user state.  Increment
		 * user time counter, and process process-virtual time
		 * interval timer. 
		 */
		BUMPTIME(&u.u_ru.ru_utime, tick);
		if (timerisset(&u.u_timer[ITIMER_VIRTUAL].it_value) &&
		    itimerdecr(&u.u_timer[ITIMER_VIRTUAL], tick) == 0)
			psignal(u.u_procp, SIGVTALRM);
	} else {
		/*
		 * CPU was in system state.
		 */
		if (!noproc)
			BUMPTIME(&u.u_ru.ru_stime, tick);
	}

	/*
	 * If the cpu is currently scheduled to a process, then
	 * charge it with resource utilization for a tick, updating
	 * statistics which run in (user+system) virtual time,
	 * such as the cpu time limit and profiling timers.
	 * This assumes that the current process has been running
	 * the entire last tick.
	 */
	if (noproc == 0) {
		if ((u.u_ru.ru_utime.tv_sec+u.u_ru.ru_stime.tv_sec+1) >
		    u.u_rlimit[RLIMIT_CPU].rlim_cur) {
			psignal(u.u_procp, SIGXCPU);
			if (u.u_rlimit[RLIMIT_CPU].rlim_cur <
			    u.u_rlimit[RLIMIT_CPU].rlim_max)
				u.u_rlimit[RLIMIT_CPU].rlim_cur += 5;
		}
		if (timerisset(&u.u_timer[ITIMER_PROF].it_value) &&
		    itimerdecr(&u.u_timer[ITIMER_PROF], tick) == 0)
			psignal(u.u_procp, SIGPROF);
		s = u.u_procp->p_rssize;
		u.u_ru.ru_idrss += s;
#ifdef notdef
		u.u_ru.ru_isrss += 0;		/* XXX (haven't got this) */
#endif
		if (u.u_procp->p_textp) {
			register int xrss = u.u_procp->p_textp->x_rssize;

			s += xrss;
			u.u_ru.ru_ixrss += xrss;
		}
		if (s > u.u_ru.ru_maxrss)
			u.u_ru.ru_maxrss = s;
	}

	/*
	 * We adjust the priority of the current process.
	 * The priority of a process gets worse as it accumulates
	 * CPU time.  The cpu usage estimator (p_cpu) is increased here
	 * and the formula for computing priorities (in kern_synch.c)
	 * will compute a different value each time the p_cpu increases
	 * by 4.  The cpu usage estimator ramps up quite quickly when
	 * the process is running (linearly), and decays away exponentially,
	 * at a rate which is proportionally slower when the system is
	 * busy.  The basic principal is that the system will 90% forget
	 * that a process used a lot of CPU time in 5*loadav seconds.
	 * This causes the system to favor processes which haven't run
	 * much recently, and to round-robin among other processes.
	 */
	if (!noproc) {
		p = u.u_procp;
		p->p_cpticks++;
		if (++p->p_cpu == 0)
			p->p_cpu--;
		if ((p->p_cpu&3) == 0) {
			(void) setpri(p);
			if (p->p_pri >= PUSER)
				p->p_pri = p->p_usrpri;
		}
	}

	/*
	 * If the alternate clock has not made itself known then
	 * we must gather the statistics.
	 */
	if (phz == 0)
		gatherstats(pc, ps);

	/*
	 * Increment the time-of-day, and schedule
	 * processing of the callouts at a very low cpu priority,
	 * so we don't keep the relatively high clock interrupt
	 * priority any longer than necessary.
	 */
	if (timedelta == 0)
		BUMPTIME(&time, tick)
	else {
		register delta;

		if (timedelta < 0) {
			delta = tick - tickdelta;
			timedelta += tickdelta;
		} else {
			delta = tick + tickdelta;
			timedelta -= tickdelta;
		}
		BUMPTIME(&time, delta);
	}
	if (needsoft) {
		if (BASEPRI(ps)) {
			/*
			 * Save the overhead of a software interrupt;
			 * it will happen as soon as we return, so do it now.
			 */
			(void) splsoftclock();
			softclock(pc, ps);
		} else
			setsoftclock();
	}
}

/*
 * gatherstats -- charge the tick to user, nice, system or idle.
 *
 *	4.3BSD's, verbatim.  hardclock() calls it when no alternate clock has
 *	claimed the statistics; it is machine-independent apart from the ps
 *	word its caller passes, and the VAX half of hardclock() has one.
 */

gatherstats(pc, ps)
	caddr_t pc;
	int ps;
{
	register int cpstate, s;

	/*
	 * Determine what state the cpu is in.
	 */
	if (USERMODE(ps)) {
		/*
		 * CPU was in user state.
		 */
		if (u.u_procp->p_nice > NZERO)
			cpstate = CP_NICE;
		else
			cpstate = CP_USER;
	} else {
		/*
		 * CPU was in system state.  If profiling kernel
		 * increment a counter.  If no process is running
		 * then this is a system tick if we were running
		 * at a non-zero IPL (in a driver).  If a process is running,
		 * then we charge it with system time even if we were
		 * at a non-zero IPL, since the system often runs
		 * this way during processing of system calls.
		 * This is approximate, but the lack of true interval
		 * timers makes doing anything else difficult.
		 */
		cpstate = CP_SYS;
		if (noproc && BASEPRI(ps))
			cpstate = CP_IDLE;
#ifdef GPROF
		s = pc - s_lowpc;
		if (profiling < 2 && s < s_textsize)
			kcount[s / (HISTFRACTION * sizeof (*kcount))]++;
#endif
	}
	/*
	 * We maintain statistics shown by user-level statistics
	 * programs:  the amount of time in each cpu state, and
	 * the amount of time each of DK_NDRIVE ``drives'' is busy.
	 */
	cp_time[cpstate]++;
	for (s = 0; s < DK_NDRIVE; s++)
		if (dk_busy&(1<<s))
			dk_time[s]++;
}
#endif /* i386 */


/*
 * Arrange that (*fun)(arg) is called in t/hz seconds.
 */
timeout(fun, arg, t)
	int (*fun)();
	caddr_t arg;
	register int t;
{
	register struct callout *p1, *p2, *pnew;
	register int s = splhigh();

	if (t <= 0)
		t = 1;
	pnew = callfree;
	if (pnew == NULL)
		panic("timeout table overflow");
	callfree = pnew->c_next;
	pnew->c_arg = arg;
	pnew->c_func = fun;
	for (p1 = &calltodo; (p2 = p1->c_next) && p2->c_time < t; p1 = p2)
		if (p2->c_time > 0)
			t -= p2->c_time;
	p1->c_next = pnew;
	pnew->c_next = p2;
	pnew->c_time = t;
	if (p2)
		p2->c_time -= t;
	splx(s);
}

/*
 * untimeout is called to remove a function timeout call
 * from the callout structure.
 */
untimeout(fun, arg)
	int (*fun)();
	caddr_t arg;
{
	register struct callout *p1, *p2;
	register int s;

	s = splhigh();
	for (p1 = &calltodo; (p2 = p1->c_next) != 0; p1 = p2) {
		if (p2->c_func == fun && p2->c_arg == arg) {
			if (p2->c_next && p2->c_time > 0)
				p2->c_next->c_time += p2->c_time;
			p1->c_next = p2->c_next;
			p2->c_next = callfree;
			callfree = p2;
			break;
		}
	}
	splx(s);
}

/*
 * Run periodic events from timeout queue.
 */
/*ARGSUSED*/
softclock(pc, ps)
	caddr_t pc;
	int ps;
{

	for (;;) {
		register struct callout *p1;
		register caddr_t arg;
		register int (*func)();
		register int a, s;

		s = splhigh();
		if ((p1 = calltodo.c_next) == 0 || p1->c_time > 0) {
			splx(s);
			break;
		}
		arg = p1->c_arg; func = p1->c_func; a = p1->c_time;
		calltodo.c_next = p1->c_next;
		p1->c_next = callfree;
		callfree = p1;
		splx(s);
		(*func)(arg, a);
	}
}
