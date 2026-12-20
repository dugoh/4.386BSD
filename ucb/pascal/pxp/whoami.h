/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)whoami.h	5.2 (Berkeley) 4/7/87
 */

/*
 *	we assume one of the following will be defined by the preprocessor:
 *	vax	for vaxes
 *	pdp11	for pdp11's
 *	mc68000	for motorola mc68000's
 *	tahoe	for cci power 6/32's
 */

/*
 *	hardware characteristics:
 *	address size (16 or 32 bits) and byte ordering (normal or dec11 family).
 */
/*
 *	i386: the same machine model the port's piwhoami.h gives pi --
 *	32-bit addresses and little-endian (DEC11) byte order.  pxp's own
 *	code reads only ADDR32 (table sizes in 0.h and the input line
 *	length in yy.h's CBSIZE); DEC11 is set to match the port's pi,
 *	whose p-code pxp's shared sources know how to read.
 */
#ifdef i386
#undef	ADDR16
#define	ADDR32
#define	DEC11
#endif i386
#ifdef vax
#undef	ADDR16
#define	ADDR32
#define	DEC11
#endif vax
#ifdef mc68000
#undef	ADDR16
#define	ADDR32
#undef	DEC11
#endif mc68000
#ifdef tahoe
#undef	ADDR16
#define	ADDR32
#undef	DEC11
#endif tahoe
#ifdef pdp11
#define	ADDR16
#undef	ADDR32
#define	DEC11
#endif pdp11

/*
 *	am i pi or pxp?
 */
#undef PI
#define	PXP

/*
 *	am i both passes, or am i only one of the two passes pi0 or pi1?
 */
#define	PI01
#undef	PI0
#undef	PI1
