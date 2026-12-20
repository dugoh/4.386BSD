/*
 * Copyright (c) 1982, 1986, 1988 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)clock.c	7.5 (Berkeley) 3/13/90
 */

/*
 * clock.c -- the system clock, after 4.3BSD's vax/clock.c.
 *
 * On the VAX the clock is a piece of hardware with its own vector, and
 * clock() is the interrupt handler that charges system time, drives the
 * callout queue and wakes anything sleeping on lbolt.  The i386's nearest
 * equivalent is the 8254 channel 0 through the 8259.
 *
 * What is here is the machine's HALF: the interrupt arrives, lbolt
 * advances, the tick counter advances, and the PIC is acknowledged.  All the
 * accounting the tick implies is hardclock()'s (kern_clock.c): ageing the
 * timeout queue, running due callouts, charging the tick to the running
 * process, and advancing the time of day.  That split is 4.3BSD's.
 *
 * It used to do more, and none of it belonged here: cnpoll(), compoll(),
 * wepoll() and netintr() were called from this handler because the kernel
 * had no dispatch for any interrupt except the timer's, so every device was
 * serviced by being asked once a tick.  All four are gone -- the drivers are
 * interrupt driven now, and the network's deferred input is delivered on the
 * way out of an interrupt, as the VAX's `rei' delivers it.  What is left is
 * what a clock handler is for.
 *
 * statclock() is the piece that is still not wired: nothing calls profil()
 * sampling from a separate statistical clock, so `profil` samples on
 * whatever tick it can and the sampling rate is the system tick's.
 *
 * A note that matters for correctness, from kernel-porting.md section 4:
 * under -M isapc the 8254 counts as fast as the guest executes, so a tick
 * is *not* a wall-clock interval.  That is fine for a scheduler and wrong
 * for a clock; the RTC is the wall clock.
 */

#include "param.h"
#include <machine/i386.h>
#include "systm.h"
#include "callout.h"
#include "time.h"		/* struct timeval, which kernel.h needs */
#include "kernel.h"		/* hz and tick, which sys/conf/param.c defines */
#include "proc.h"		/* through hardclock(), which is in kern_clock.c */
#include <machine/clock.h>	/* CMOS registers, SECDAY, SECYR */


/*
 * hz and tick are defined once, in sys/conf/param.c, from HZ -- which is
 * where 4.3BSD defines them and why.  This file used to define them too; two
 * definitions of the same tunable is how they came to disagree (tick was 1
 * here while param.c computed 10000), and the linker only noticed because
 * both were reaching the same object.
 */
int	lbolt;			/* awoken once a second */
int	clkticks;		/* raw tick count since start */

/*
 * The 8254's input clock, in Hz.  Programming a divisor of this divided by
 * `hz` gives `hz` interrupts a second of guest time.
 */
#define	PIT_CLOCK	1193182

/*
 * clkintr() -- the timer interrupt.
 *
 * Called from the stub in locore.s with interrupts already masked by the
 * interrupt gate.  It must be short: there is no scheduler to switch to, so
 * it runs on whatever stack it interrupted.
 */
clkintr(usermode)
	int usermode;			/* CS&3 of the interrupted frame == 3 */
{

	clkticks++;

	/*
	 * Everything else is hardclock()'s: ageing the timeout queue, running
	 * due callouts, charging the tick to the running process, advancing
	 * the time of day.  That split is 4.3BSD's -- clkintr() is the
	 * machine's interrupt and hardclock() is what a tick means -- and
	 * nothing else runs here now that the devices have their own lines.
	 *
	 * lbolt still advances here because it is a machine-independent
	 * awaiter's clock, and nothing else in the tree increments it.
	 */
	hardclock(usermode);



	if (++lbolt >= hz)
		lbolt -= hz;
}

/*
 * startrtclock() -- 4.3BSD's name for bringing the clock up.
 *
 * Programs the 8254 for hz and unmasks IRQ0.  It is the last thing main()
 * does before the scheduler would take over.
 */
startrtclock()
{
	int	div = PIT_CLOCK / hz;

	outb(0x43, 0x36);		/* ch0, lobyte/hibyte, mode 3 */
	outb(0x40, div & 0xff);
	outb(0x40, (div >> 8) & 0xff);

	/*
	 *	The clock joins the priority ladder before it is unmasked:
	 *	otherwise spl_apply(), which opens only the lines it knows
	 *	about, would mask IRQ0 on the first spl call and stop time.
	 */
	{
		extern int intr_claim();

		(void)intr_claim(0);
	}

	/* Unmask IRQ0 and nothing else. */
	outb(0x21, inb(0x21) & 0xfe);
}

/*
 * microtime -- the current time, to better than a tick.
 *
 * Called by gettimeofday(2) and, through that, by libc's time(2).  4.3BSD
 * keeps this in the machine-dependent file because only the machine knows
 * how far into the current tick it is.
 *
 * On the VAX that means reading the interval counter (vax/machdep.c); here
 * there is no readable counter, so the resolution is one tick, which is what
 * 386BSD does for the same reason.  `time' is the whole-second timeval that
 * hardclock() advances, and the residue-of-a-tick accumulator `tick' carries
 * the microseconds already counted but not yet a second.
 *
 * The guarantee worth keeping from the VAX version: the value never goes
 * backwards.  A caller looping on gettimeofday to measure an interval would
 * otherwise see a negative interval when the residue is added twice within
 * one tick.
 */
microtime(tvp)
	register struct timeval *tvp;
{
	int s = splhigh();
	static struct timeval lasttime;

	*tvp = time;
	tvp->tv_usec += tick;
	while (tvp->tv_usec >= 1000000) {
		tvp->tv_sec++;
		tvp->tv_usec -= 1000000;
	}
	if (tvp->tv_sec == lasttime.tv_sec &&
	    tvp->tv_usec <= lasttime.tv_usec &&
	    (tvp->tv_usec = lasttime.tv_usec + 1) >= 1000000) {
		tvp->tv_sec++;
		tvp->tv_usec -= 1000000;
	}
	lasttime = *tvp;
	splx(s);
}

/*
 * The time-of-day clock: the CMOS/RTC behind ports 0x70 and 0x71.
 *
 * 4.3BSD keeps inittodr() in the machine-dependent clock file (vax/clock.c,
 * tahoe/clock.c) because only the machine knows how to read its own clock,
 * and it keeps the *policy* there too -- what to do when the clock and the
 * file system disagree.  That policy is worth copying rather than
 * inventing, because it is the difference between a machine that boots with
 * a wrong date and a machine that refuses to boot.
 */

/*
 * Read one CMOS register.  Interrupts must already be off: the index port
 * and the data port are a single resource, and an interrupt that writes
 * 0x70 between our write and our read would hand us another register's
 * contents.  inittodr() runs before interrupts are enabled, but the
 * bracketing is kept anyway so the function is safe from anywhere.
 */
static int
cmosread(reg)
	int reg;
{
	outb(CMOS_ADDR, reg);
	return (inb(CMOS_DATA) & 0xff);
}

/*
 * inittodr -- set `time' from the CMOS clock, checked against the file
 * system's idea of the date.
 *
 * `base' is the superblock's timestamp: it says what the date was the last
 * time the file system was touched, which is good to within a few months.
 * The RTC says the rest.  Three answers, and each one is a decision:
 *
 *   - `base' is absurd (before 5 years after the epoch, i.e. 1975): the
 *     file system cannot be trusted, so trust the clock and say so.
 *   - the clock is unreadable or gives impossible values: fall back to
 *     `base' and, if `base' is itself good, write the clock back.
 *   - both are readable: accept the clock, but complain loudly if they
 *     differ by two days or more, because that means one of them has been
 *     drifting and silently accepting it hides the drift.
 *
 * The wall clock can warp: QEMU's RTC follows host wall time, and a machine
 * that boots slower or faster than real hardware sees the guest clock jump.
 * Nothing here may depend on the clock being continuous.  microtime()'s
 * monotonic guard covers the sub-second case; this covers the boot case.
 */
inittodr(base)
	time_t base;
{
	register int sec, min, hour, day, mon, yr, century;
	register long t, days, leaps;
	static char *monlen = "\037\035\037\036\037\036\037\037\036\037\036\037";
	int badbase = 0, badclock = 0;
	int regb;

	if (base < 5*SECYR) {
		printf("WARNING: preposterous time in file system\n");
		base = 6*SECYR + 186*SECDAY + SECDAY/2;
		badbase = 1;
	}

	regb = cmosread(CMOS_STATB);
	sec  = cmosread(CMOS_SEC);
	min  = cmosread(CMOS_MIN);
	hour = cmosread(CMOS_HOUR);
	day  = cmosread(CMOS_DAY);
	mon  = cmosread(CMOS_MON);
	yr   = cmosread(CMOS_YEAR);
	century = cmosread(CMOS_CENTURY);

	/*
	 * Register B bit 2 says whether the values are binary or BCD.  QEMU
	 * and every PC BIOS leave it in BCD, but a machine that sets it would
	 * otherwise be read as hexadecimal garbage, so honour it.
	 */
	if ((regb & CMOSB_BINARY) == 0) {
		sec  = (sec  & 0x0f) + (sec  >> 4) * 10;
		min  = (min  & 0x0f) + (min  >> 4) * 10;
		hour = (hour & 0x0f) + (hour >> 4) * 10;
		day  = (day  & 0x0f) + (day  >> 4) * 10;
		mon  = (mon  & 0x0f) + (mon  >> 4) * 10;
		yr   = (yr   & 0x0f) + (yr   >> 4) * 10;
		if (century != 0xff)
			century = (century & 0x0f) + (century >> 4) * 10;
	}
	if (century == 0xff || century == 0)
		century = 19;		/* no century register: assume this */
	yr += century * 100;

	/*
	 * Validate before converting.  A clock that answers 0 for everything
	 * is the commonest failure (an emulator that does not implement the
	 * RTC, or a machine whose battery is dead), and it must not become
	 * "1 January 1900" -- that is a date that looks plausible enough to
	 * stop anyone looking further.
	 */
	if (sec < 0 || sec > 59 || min < 0 || min > 59 ||
	    hour < 0 || hour > 23 || day < 1 || day > 31 ||
	    mon < 1 || mon > 12 || yr < 1970 || yr > 2100) {
		printf("WARNING: preposterous time in real time clock\n");
		badclock = 1;
	}

	if (!badclock) {
		if ((mon == 2) && !LEAPYEAR(yr)) {
			if (day > 28)
				badclock = 1;
		} else if (day > monlen[mon-1])
			badclock = 1;
		if (badclock)
			printf("WARNING: preposterous time in real time clock\n");
	}

	if (badclock) {
		/*
		 * Believe the file system for lack of anything better.  If
		 * the file system was itself absurd, `base' is the fallback
		 * date above and the warning has already been printed.
		 */
		time.tv_sec = base;
		time.tv_usec = 0;
		if (!badbase)
			resettodr();
		printf(" -- CHECK AND RESET THE DATE!\n");
		return;
	}

	/*
	 * Days from 1 January 1970 to the start of `yr', then to the start
	 * of `mon', then the day of the month.  The leap count over a span
	 * of years is (years/4 - years/100 + years/400); counting to `yr-1'
	 * and to 1969 and subtracting avoids a loop over 30-odd years.
	 */
	days = (long)(yr - YRREF) * 365L;
	leaps = (long)(yr - 1) / 4 - (long)(yr - 1) / 100 + (long)(yr - 1) / 400
	      - (1969L / 4 - 1969L / 100 + 1969L / 400);
	days += leaps;
	for (t = 0; t < mon - 1; t++) {
		days += (long)(monlen[t]);
		if (t == 1 && LEAPYEAR(yr))
			days++;
	}
	days += day - 1;

	t = days * SECDAY + (long)hour * 3600L + (long)min * 60L + sec;

	time.tv_sec = t;
	time.tv_usec = 0;

	if (badbase) {
		printf(" -- CHECK AND RESET THE DATE!\n");
		return;
	}
	/*
	 * Both sources were readable.  Two or more days apart means one of
	 * them has been drifting; accepting that silently is how a machine
	 * ends up with a plausible but wrong date for months.
	 */
	{
		register long deltat = t - base;

		if (deltat < 0)
			deltat = -deltat;
		if (deltat >= 2 * SECDAY)
			printf("WARNING: clock %s %d days -- CHECK AND RESET THE DATE!\n",
			    t < base ? "lost" : "gained", (int)(deltat / SECDAY));
	}
}

/*
 * resettodr -- write `time' back to the CMOS clock.
 *
 * Used when the file system's date was believed instead of the clock, and
 * by settimeofday(2) once that exists.  Writing is optional on a machine
 * that cannot do it; saying so once is better than failing silently every
 * time the date is set.
 */
resettodr()
{
	static int warned;

	if (time.tv_sec == 0)
		return;
	if (!warned) {
		printf("note: the real time clock is not writeable here\n");
		warned = 1;
	}
}
