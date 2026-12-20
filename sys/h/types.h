/*
 * Copyright (c) 1982 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)types.h	7.3 (Berkeley) 6/20/87
 */

#ifndef _TYPES_
#define	_TYPES_
/*
 * Basic system types and major/minor device constructing/busting macros.
 */

/* major part of a device */
#define	major(x)	((int)(((unsigned)(x)>>8)&0377))

/* minor part of a device */
#define	minor(x)	((int)((x)&0377))

/* make a device number */
#define	makedev(x,y)	((dev_t)(((x)<<8) | (y)))

typedef	unsigned char	u_char;
typedef	unsigned short	u_short;
typedef	unsigned int	u_int;
typedef	unsigned long	u_long;
typedef	unsigned short	ushort;		/* sys III compat */

typedef	struct	_physadr { int r[1]; } *physadr;
/*
 *	The target comes first, and that is not style.
 *
 *	`vax' is predefined by the VAX's own cpp: this kernel is cross-built
 *	on a VAX, so a guard of the form `#if defined(vax)' is true for the
 *	HOST even when the code being compiled is for the i386.  Written
 *	that way, this typedef quietly gave the i386 kernel the VAX's
 *	fourteen-word label and the size assertion below caught it.
 */
#if defined(i386)
/*
 *	i386's label_t, which is NOT the VAX's fourteen words.
 *
 *	The VAX saves a big block of registers and status in one go, and 14
 *	words is what that takes there.  This machine's setjmp (locore.s)
 *	saves exactly six things, because six is what the C calling
 *	convention makes it save:
 *
 *		val[0] %ebx   val[1] %esi   val[2] %edi
 *		val[3] %ebp   val[4] %esp   val[5] the return address
 *
 *	Keeping the VAX's fourteen here was harmless -- nothing indexes past
 *	six and a bigger struct merely wastes 32 bytes per label -- but it
 *	was inherited shape pretending to be ported work, and the next
 *	person to read the two definitions together would have had to
 *	guess which one was true.  locore.s and this now say the same
 *	thing, and the boot asserts sizeof(label_t) so they cannot drift.
 */
typedef	struct	label_t	{
	int	val[6];
} label_t;
#else
typedef	struct	label_t	{
	int	val[14];
} label_t;
#endif
typedef	struct	_quad { long val[2]; } quad;
typedef	long	daddr_t;
typedef	char *	caddr_t;
typedef	long *	qaddr_t;	/* should be typedef quad * qaddr_t; */
typedef	u_long	ino_t;
typedef	long	swblk_t;
typedef	long	size_t;
typedef	long	time_t;
typedef	short	dev_t;
typedef	long	off_t;
typedef	u_short	uid_t;
typedef	u_short	gid_t;

#define	NBBY	8		/* number of bits in a byte */
/*
 * Select uses bit masks of file descriptors in longs.
 * These macros manipulate such bit fields (the filesystem macros use chars).
 * FD_SETSIZE may be defined by the user, but the default here
 * should be >= NOFILE (param.h).
 */
#ifndef	FD_SETSIZE
#define	FD_SETSIZE	256
#endif

typedef long	fd_mask;
#define NFDBITS	(sizeof(fd_mask) * NBBY)	/* bits per mask */
#ifndef howmany
#define	howmany(x, y)	(((x)+((y)-1))/(y))
#endif

typedef	struct fd_set {
	fd_mask	fds_bits[howmany(FD_SETSIZE, NFDBITS)];
} fd_set;

#define	FD_SET(n, p)	((p)->fds_bits[(n)/NFDBITS] |= (1 << ((n) % NFDBITS)))
#define	FD_CLR(n, p)	((p)->fds_bits[(n)/NFDBITS] &= ~(1 << ((n) % NFDBITS)))
#define	FD_ISSET(n, p)	((p)->fds_bits[(n)/NFDBITS] & (1 << ((n) % NFDBITS)))
#define FD_ZERO(p)	bzero((char *)(p), sizeof(*(p)))

#endif
