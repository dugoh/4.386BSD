/*
 * Copyright (c) 1988 The Regents of the University of California.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms are permitted
 * provided that the above copyright notice and this paragraph are
 * duplicated in all such forms and that any documentation, advertising
 * materials, and other materials related to such distribution and use
 * acknowledge that the software was developed by the University of
 * California, Berkeley.  The name of the University may not be used to
 * endorse or promote products derived from this software without specific
 * prior written permission.  THIS SOFTWARE IS PROVIDED ``AS IS'' AND WITHOUT
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, WITHOUT LIMITATION, THE
 * IMPLIED WARRANTIES OF MERCHANTIBILITY AND FITNESS FOR A PARTICULAR PURPOSE.
 *
 *	@(#)limits.h	7.2 (Berkeley) 6/28/90
 */

/*
 * <machine/limits.h> -- the i386's arithmetic limits.
 *
 * 4.3BSD's <limits.h> is a machine-dependent header and this port had none,
 * so userland reached the VAX's through /usr/include/machine and got away
 * with it: every type below has the same width on both machines except
 * nothing at all -- char 8, short 16, int 32, long 32 -- so the VAX's file is
 * accidentally right here.
 *
 * It is written out anyway, because "accidentally right" is not a property
 * the symlink into this directory can preserve.  Once machine/ points here,
 * whatever this file does not say is simply undefined, and a limit that is
 * undefined compiles as zero or fails to compile.  Nothing in this tree
 * reads LONG_MAX today (measured: no reference in usr/src), which is exactly
 * why the omission was never noticed.
 *
 * CLK_TCK is the one value that is NOT the VAX's and is the reason this file
 * could not simply be copied from a reference tree: 386BSD's says 60, and
 * this kernel's HZ is 100 (sys/conf/param.c defaults it, and the config does
 * not override it).  Nothing here reads CLK_TCK either -- it is defined
 * because a limits.h that omits it invites someone to define it elsewhere,
 * and a second definition is how a wrong value gets in.
 */

#ifndef _I386_LIMITS_H_
#define _I386_LIMITS_H_

#define	CHAR_BIT	8		/* number of bits in a char */
#define	MB_LEN_MAX	1		/* no multibyte characters */

/*
 * CLK_TCK must equal the kernel's HZ.  Measured against sys/conf/param.c,
 * whose default is 100.
 */
#define	CLK_TCK		100		/* ticks per second */

#define	SCHAR_MIN	(-0x7f-1)	/* min value for a signed char */
#define	SCHAR_MAX	0x7f		/* max value for a signed char */

#define	UCHAR_MAX	0xff		/* max value for an unsigned char */
#define	CHAR_MAX	0x7f		/* max value for a char */
#define	CHAR_MIN	(-0x7f-1)	/* min value for a char */

#define	USHRT_MAX	0xffff		/* max value for an unsigned short */
#define	SHRT_MAX	0x7fff		/* max value for a short */
#define	SHRT_MIN	(-0x7fff-1)	/* min value for a short */

#define	UINT_MAX	0xffffffff	/* max value for an unsigned int */
#define	INT_MAX		0x7fffffff	/* max value for an int */
#define	INT_MIN		(-0x7fffffff-1)	/* min value for an int */

#define	ULONG_MAX	0xffffffff	/* max value for an unsigned long */
#define	LONG_MAX	0x7fffffff	/* max value for a long */
#define	LONG_MIN	(-0x7fffffff-1)	/* min value for a long */

#endif	/* _I386_LIMITS_H_ */
