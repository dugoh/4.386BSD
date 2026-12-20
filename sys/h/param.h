/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)param.h	7.5 (Berkeley) 6/5/87
 */

#define	BSD	43		/* 4.3 * 10, as cpp doesn't do floats */
#define BSD4_3	1

/*
 * Machine-independent constants
 */
#define	NMOUNT	20		/* number of mountable file systems */
/* NMOUNT must be <= 255 unless c_mdev (cmap.h) is expanded */
#define	MSWAPX	NMOUNT		/* pseudo mount table index for swapdev */
#define	MAXUPRC	40		/* max processes per user */
#define	NOFILE	64		/* max open files per process */
#define	CANBSIZ	256		/* max size of typewriter line */
#define	NCARGS	20480		/* # characters in exec arglist */
#define	MAXINTERP	32	/* maximum interpreter file name length */
#define	NGROUPS	16		/* max number groups */
#define MAXHOSTNAMELEN	64	/* maximum hostname size */

#define	NOGROUP	65535		/* marker for empty group set member */

/*
 * Priorities
 */
#define	PSWP	0
#define	PINOD	10
#define	PRIBIO	20
#define	PRIUBA	24
#define	PZERO	25
/*
 * PPAUSE is PSLEP, 4.3BSD's priority for sigpause(), and it has to be ABOVE
 * PZERO or sleep(3) deadlocks.
 *
 * sleep() only abandons a sleep when `pri > PZERO' (4.3BSD's rule: a sleep
 * at PZERO or below is uninterruptible, and the low PRIBIO waits rely on
 * that).  libc's sleep(3) is
 *
 *	while (!ringring)
 *		sigpause(omask &~ sigmask(SIGALRM));
 *
 * and this port's sigpause returns the moment p_sig is non-zero WITHOUT
 * consuming it.  So with PPAUSE == PZERO the alarm wakes the sleeper, the
 * sleep returns normally instead of abandoning, sigpause returns at once
 * because p_sig is still set, and the loop spins in user mode for ever --
 * never reaching userret(), which is the only place a handler is entered.
 * sleep(3) hung, chksig hung, and the console shell stopped surviving its
 * own commands.
 */
#define	PPIPE	26
#define	PWAIT	30
#define	PLOCK	35
#define	PSLEP	40
#define	PPAUSE	PSLEP
#define	PUSER	50

#define	NZERO	0

#ifndef KERNEL
#include	<sys/types.h>
#else
#ifndef LOCORE
#include	"types.h"
#endif
#endif

/*
 * Signals
 */
#ifdef KERNEL
#include "signal.h"
#else
#include <signal.h>
#endif

#define	ISSIG(p) \
	((p)->p_sig && ((p)->p_flag&STRC || \
	 ((p)->p_sig &~ ((p)->p_sigignore | (p)->p_sigmask))) && issig())

/*
 * The configuration file's values.
 *
 * 4.3BSD compiles the kernel with -DHZ -DTIMEZONE -DDST -DMAXUSERS, which
 * config takes from the machine description.  Here config(8) reads
 * sys/conf/KX386 and emits param.generated.h with the same names, and the
 * branch below is a fallback for a kernel compile with no generated header.
 *
 * KERNEL, NOT unconditional: the release's VAX sys/h/param.h defines none
 * of these at all -- the kernel gets them from -D -- so a userland program
 * on a VAX sees no MAXUSERS from this header.  Defining the fallback for
 * every compile leaked MAXUSERS = 8 into userland, where lpr's lp.local.h
 * sets its own (#define MAXUSERS 50): cpp printed "MAXUSERS redefined" for
 * every lpr source and the medium's build loop treats cpp stderr as a
 * failure (measured: /bin/lpc cpp cmds.c :: lp.local.h: 97: MAXUSERS
 * redefined).  Guarding the fallback restores the release's behaviour for
 * userland; a kernel compile always has KERNEL (Makefile.i386's COPTS and
 * the runner's KINC both pass -DKERNEL).
 *
 * Note what is NOT here: NPROC, NINODE, NFILE and the rest.  4.3BSD defines
 * those in sys/conf/param.c, as formulae over MAXUSERS, and this port does
 * the same now.  They used to be here, hand-set beside MAXUSERS in the
 * config file -- two ways to say how big the system is.
 */
#if defined(KX386) || defined(CONFIG_IDENT)
#include <param.generated.h>
#else
#ifdef KERNEL
#define	MAXUSERS	8
#define	TIMEZONE	0
#define	DST		0
#endif
#endif

/*
 * Machine type dependent parameters.
 */
/*
 * 4.3BSD has two forms here because sys/h is compiled both with `..' and
 * with an installed include tree.  This kernel is built from the tree
 * only, so the <machine/...> form is enough; -I/usr/src/sys resolves it
 * through the machine symlink.
 */
#include <machine/machparam.h>

/*
 *	KSTACKSZ -- the size of one process's kernel stack, in words.
 *
 *	4KB (1024 words) was not enough.  Measured on the installed disk
 *	during an FTP download of src.tar.Z: a process blocked in a read,
 *	then the we0 receive interrupt and the deferred IP processing it
 *	schedules (ipintr -> tcp_input -> tcp_output -> ip_output ->
 *	arpresolve -> westart -> m_freem, each with its spl_apply frames)
 *	ran the stack 4 bytes past its bottom, into the top of the previous
 *	slot's kstack (kstack[ndx-1]), which is where that process's saved
 *	iret frame lives.  Its saved ss became 0x1190a8 (a text address)
 *	and the next iret took a general protection fault (error 0x90a8),
 *	which read like a mystery in the console log.
 *
 *	The VAX had a separate interrupt stack (SCB), so the process
 *	stack and the driver/protocol depth never added up on one stack.
 *	Here they do, and the frame has to hold both.  16KB gives the
 *	deepest path measured about four times the room it needed.
 */
#define	KSTACKSZ	4096

#define	NBPW	sizeof(int)	/* number of bytes in an integer */

#define	NULL	0
#define	CMASK	022		/* default mask for file creation */
#define	NODEV	(dev_t)(-1)

/*
 * Clustering of hardware pages on machines with ridiculously small
 * page sizes is done here.  The paging subsystem deals with units of
 * CLSIZE pte's describing NBPG (from machine/machparam.h) pages each.
 *
 * NOTE: SSIZE, SINCR and UPAGES must be multiples of CLSIZE
 */
#define	CLBYTES		(CLSIZE*NBPG)
#define	CLOFSET		(CLSIZE*NBPG-1)	/* for clusters, like PGOFSET */
#define	claligned(x)	((((int)(x))&CLOFSET)==0)
#define	CLOFF		CLOFSET
#define	CLSHIFT		(PGSHIFT+CLSIZELOG2)

#if CLSIZE==1
#define	clbase(i)	(i)
#define	clrnd(i)	(i)
#else
/* give the base virtual address (first of CLSIZE) */
#define	clbase(i)	((i) &~ (CLSIZE-1))
/* round a number of clicks up to a whole cluster */
#define	clrnd(i)	(((i) + (CLSIZE-1)) &~ (CLSIZE-1))
#endif

/* CBLOCK is the size of a clist block, must be power of 2 */
#define	CBLOCK	64
#define	CBSIZE	(CBLOCK - sizeof(struct cblock *))	/* data chars/clist */
#define	CROUND	(CBLOCK - 1)				/* clist rounding */

/*
 * File system parameters and macros.
 *
 * The file system is made out of blocks of at most MAXBSIZE units,
 * with smaller units (fragments) only in the last direct block.
 * MAXBSIZE primarily determines the size of buffers in the buffer
 * pool. It may be made larger without any effect on existing
 * file systems; however making it smaller make make some file
 * systems unmountable.
 *
 * Note that the blocked devices are assumed to have DEV_BSIZE
 * "sectors" and that fragments must be some multiple of this size.
 * Block devices are read in BLKDEV_IOSIZE units. This number must
 * be a power of two and in the range of
 *	DEV_BSIZE <= BLKDEV_IOSIZE <= MAXBSIZE
 * This size has no effect upon the file system, but is usually set
 * to the block size of the root file system, so as to maximize the
 * speed of ``fsck''.
 */
#define	MAXBSIZE	8192
#define MAXFRAG 	8

/*
 * MAXPATHLEN defines the longest permissable path length
 * after expanding symbolic links. It is used to allocate
 * a temporary buffer from the buffer pool in which to do the
 * name expansion, hence should be a power of two, and must
 * be less than or equal to MAXBSIZE.
 * MAXSYMLINKS defines the maximum number of symbolic links
 * that may be expanded in a path name. It should be set high
 * enough to allow all legitimate uses, but halt infinite loops
 * reasonably quickly.
 */
#define MAXPATHLEN	1024
#define MAXSYMLINKS	8

/*
 * Constants for setting the parameters of the kernel memory allocator.
 *
 * 2 ** MINBUCKET is the smallest unit of memory that will be
 * allocated. It must be at least large enough to hold a pointer.
 *
 * Units of memory less or equal to MAXALLOCSAVE will permanently
 * allocate physical memory; requests for these size pieces of
 * memory are quite fast. Allocations greater than MAXALLOCSAVE must
 * always allocate and free physical memory; requests for these
 * size allocations should be done infrequently as they will be slow.
 * Constraints: CLBYTES <= MAXALLOCSAVE <= 2 ** (MINBUCKET + 14)
 * and MAXALLOCSIZE must be a power of two.
 */
#define MINBUCKET	4		/* 4 => min allocation of 16 bytes */
#define MAXALLOCSAVE	(2 * CLBYTES)

/*
 * bit map related macros
 */
#define	setbit(a,i)	((a)[(i)/NBBY] |= 1<<((i)%NBBY))
#define	clrbit(a,i)	((a)[(i)/NBBY] &= ~(1<<((i)%NBBY)))
#define	isset(a,i)	((a)[(i)/NBBY] & (1<<((i)%NBBY)))
#define	isclr(a,i)	(((a)[(i)/NBBY] & (1<<((i)%NBBY))) == 0)

/*
 * Macros for fast min/max.
 */
#define	MIN(a,b) (((a)<(b))?(a):(b))
#define	MAX(a,b) (((a)>(b))?(a):(b))

/*
 * Macros for counting and rounding.
 */
#ifndef howmany
#define	howmany(x, y)	(((x)+((y)-1))/(y))
#endif
#define	roundup(x, y)	((((x)+((y)-1))/(y))*(y))
#define powerof2(x)	((((x)-1)&(x))==0)

