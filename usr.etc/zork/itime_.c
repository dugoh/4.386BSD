/*
 * itime_.c -- the FORTRAN 77 standard time intrinsic, as 4.3BSD supplies it.
 *
 *	IMPORTED, NOT WRITTEN.  This is usr.lib/libU77/itime_.c from
 *	4.3BSD-Quasijarus, copied verbatim below the header.  Mainframe ZORK
 *	calls CALL ITIME(TARRAY) to seed its random numbers from the clock,
 *	and the release already has the routine -- in libU77, which this port
 *	does not otherwise build.  Compiling this one file is a far smaller
 *	change than building the whole U77 library, and it is the code ZORK
 *	actually ran against on a VAX.
 *
 *	WHY NOT A FORTRAN SHIM.  The first version of this import carried a
 *	Fortran SUBROUTINE ITIME that called libc's time(2) directly.  It
 *	compiled and linked on both machines and then killed the VAX build
 *	with "*** Illegal instruction" at start-up, because a Fortran INTEGER
 *	FUNCTION call through EXTERNAL does not lay out the call the way that
 *	code assumed.  With this file in its place the same game starts and
 *	plays, which is how the fault was localised to the shim and not to
 *	ZORK.
 *
 *	The copy is below, unmodified: three longs, hour/min/sec, written
 *	through the argument address, exactly what INTEGER TARRAY(3) is.
 */

/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)itime_.c	5.1	6/7/85
 */

/*
 * return the current time in numerical form
 *
 * calling sequence:
 *	integer iarray(3)
 *	call itime(iarray)
 * where:
 *	iarray will receive the current time; hour, min, sec.
 */

#include <sys/types.h>
#include <sys/time.h>

itime_(iar)
struct { long ihr; long imin; long isec; } *iar;
{
	struct tm *localtime(), *lclt;
	long int time(), t;

	t = time(0);
	lclt = localtime(&t);
	iar->ihr = lclt->tm_hour;
	iar->imin = lclt->tm_min;
	iar->isec = lclt->tm_sec;
}
