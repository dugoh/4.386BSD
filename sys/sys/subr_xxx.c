/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)subr_xxx.c	7.5 (Berkeley) 7/21/87
 */

/*
 * subr_xxx.c -- trivial system routines that are not worth their own file.
 *
 * This is 4.3BSD's sys/sys/subr_xxx.c.  Upstream puts the machine-dependent
 * ones behind #if !defined(vax) && !defined(tahoe) because the VAX and
 * Tahoe get imin/imax/min/max/ffs expanded inline or supplied by their
 * locore; on those machines defining them here would be a duplicate
 * symbol.  The i386 has no such inline support in this compiler, so they
 * are all built, which means the #if lines are left in place but always
 * true -- keeping the file diffable against upstream.
 *
 * bcopy() and bzero() are here for the same reason the comment above gives
 * for the rest, but they are *not* where upstream keeps them: on the VAX
 * they are assembly routines in locore.s.  This port has no assembly
 * versions, so C ones live here.  They are used on the file system read
 * path (the superblock copy, inode copies, directory names) and a byte
 * loop is the right thing until there is a reason to measure.
 */

#include "param.h"
#include "systm.h"
#include "errno.h"

/*
 * Routine placed in illegal entries in the bdevsw and cdevsw tables.
 */
nodev()
{

	return (ENODEV);
}

/*
 * Null routine; placed in insignificant entries
 * in the bdevsw and cdevsw tables.
 */
nulldev()
{

	return (0);
}

/*
 * Definitions of various trivial functions;
 * usually expanded inline rather than being defined here.
 */
#if !defined(vax) && !defined(tahoe)
imin(a, b)
{

	return (a < b ? a : b);
}

imax(a, b)
{

	return (a > b ? a : b);
}

unsigned
min(a, b)
	u_int a, b;
{

	return (a < b ? a : b);
}

unsigned
max(a, b)
	u_int a, b;
{

	return (a > b ? a : b);
}
#endif

#if !defined(vax) && !defined(tahoe)
ffs(mask)
	register long mask;
{
	register int i;

	for (i = 1; i < NSIG; i++) {
		if (mask & 1)
			return (i);
		mask >>= 1;
	}
	return (0);
}
#endif

#if !defined(vax)
bcmp(s1, s2, len)
	register char *s1, *s2;
	register unsigned len;
{

	while (len--)
		if (*s1++ != *s2++)
			return (1);
	return (0);
}

strlen(s1)
	register char *s1;
{
	register int len;

	for (len = 0; *s1++ != '\0'; len++)
		/* void */;
	return (len);
}
#endif

/*
 * bcopy -- copy len bytes from src to dst, overlapping safely.
 *
 * Upstream has this in machine-dependent assembly.  The copy in the file
 * system read path is at most a block, but the overlap rule still has to
 * be right: the direction is chosen from the addresses, so a block move
 * up or down within the same buffer works.
 */
bcopy(src, dst, len)
	register char *src, *dst;
	register unsigned len;
{

	if (dst < src) {
		while (len--)
			*dst++ = *src++;
	} else if (dst > src) {
		src += len;
		dst += len;
		while (len--)
			*--dst = *--src;
	}
}

bzero(dst, len)
	register char *dst;
	register unsigned len;
{

	while (len--)
		*dst++ = 0;
}
