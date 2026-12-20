/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)clock.h	7.2 (Berkeley) 5/7/88
 */

/*
 * i386 clock: the CMOS/RTC behind ports 0x70 and 0x71.
 *
 * 4.3BSD keeps the machine's clock constants in a machine-dependent
 * clock.h -- vax/clock.h has the TODR registers and the year arithmetic,
 * tahoe/clock.h the same for that machine.  This is the i386 counterpart,
 * and it exists for the same reason: inittodr() and the code that checks
 * the time need to agree about what a year is, and they need to agree in
 * one place.
 *
 * The CMOS register numbers are here rather than in clock.c because the
 * checks in init_main.c refer to the time in days and years, and a magic
 * 86400 in two files is how two files come to disagree.
 */

/* CMOS index/data ports.  Write the register number to 0x70, read 0x71. */
#define	CMOS_ADDR	0x70
#define	CMOS_DATA	0x71

/* The registers this port reads. */
#define	CMOS_SEC	0x00
#define	CMOS_MIN	0x02
#define	CMOS_HOUR	0x04
#define	CMOS_DOW	0x06
#define	CMOS_DAY	0x07
#define	CMOS_MON	0x08
#define	CMOS_YEAR	0x09
#define	CMOS_CENTURY	0x32
#define	CMOS_STATB	0x0B		/* status register B */

/* Status register B: bit 2 clear means BCD, bit 1 set means 24-hour. */
#define	CMOSB_BINARY	0x04
#define	CMOSB_24HR	0x02

#define	SECDAY		((unsigned)(24*60*60))		/* seconds per day */
#define	SECYR		((unsigned)(365*SECDAY))	/* per common year */

#define	YRREF		1970

/*
 * Years divisible by 4 are leap years, except centuries, except those
 * divisible by 400.  The VAX version says "%4==0 /* good till time becomes
 * negative *\/" and relies on the TODR being reset every year; a machine
 * with a wall clock that can be set to any date needs the full rule.
 */
#define	LEAPYEAR(year)	(((year)%4==0 && (year)%100!=0) || (year)%400==0)
