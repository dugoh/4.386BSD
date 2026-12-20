/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)conf.h	7.3 (Berkeley) 5/14/88
 */

/*
 * conf.h -- the character and block device switch tables.
 *
 * 4.3BSD's definitions, unchanged in the fields that matter.  A driver
 * fills in the operations it supports and leaves the rest null; the
 * syscall layer reaches a device only through this table, so a device that
 * is not in the config file has no entry and cannot be opened.  That is
 * the point of the config file, and it is why the tables live in conf.c
 * rather than being invented by each driver.
 */

#ifndef KERNEL
#include <sys/types.h>
#endif

struct tty;			/* named, not defined: only ever a pointer */

struct bdevsw {
	int	(*d_open)();
	int	(*d_close)();
	int	(*d_strategy)();
	int	(*d_ioctl)();
	int	(*d_dump)();
	int	(*d_psize)();
	int	d_flags;
};

struct cdevsw {
	int	(*d_open)();
	int	(*d_close)();
	int	(*d_read)();
	int	(*d_write)();
	int	(*d_ioctl)();
	int	(*d_stop)();
	int	(*d_reset)();
	struct tty *d_ttys;
	int	(*d_select)();
	int	(*d_mmap)();
	int	(*d_strategy)();
};

/*
 * Switch table entry flags.  ../../h/conf.h in 4.3BSD has more; these are
 * the two the syscall layer uses so far.
 */
#define	D_TAPE		0x0001		/* is a tape, not a disk */
#define	D_DISK		0x0002		/* is a disk */

/*
 * Swap device information.  4.3BSD's struct swdevt, verbatim: the device,
 * how many blocks are free on it, and its size.  The table is the machine's
 * configured swap devices -- i386/swapgeneric.c for a `swap generic'
 * kernel, or the swapvmunix.c config(8) generates for an explicit
 * `swap on wd0 and wd1 ...' line -- and is terminated by an entry with
 * sw_dev == 0, which is what every loop over it tests for.
 *
 * OUTSIDE #ifdef KERNEL, AND THAT IS THE RELEASE'S ARRANGEMENT.
 *
 *	This was inside it, and that broke a userland program.  pstat(8)
 *	reads the kernel's swdevt[] through /dev/kmem, so it needs the
 *	STRUCTURE -- the layout, to calloc an array of it -- while having
 *	no business declaring the kernel's own array.  4.3BSD's conf.h
 *	draws exactly that line: the struct is public, and only
 *
 *		struct swdevt swdevt[];
 *
 *	is under KERNEL.  Measured: with the struct private, pstat stops at
 *	"undefined structure" on its own calloc, which reads as a broken
 *	pstat rather than a header that hid something from it.
 *
 *	The extern declaration below is already inside #ifdef KERNEL and
 *	should stay there.
 */
struct swdevt {
	dev_t	sw_dev;
	int	sw_freed;
	int	sw_nblks;
};

#ifdef KERNEL

/*
 * The tty line discipline switch.
 *
 * 4.3BSD's structure, verbatim.  A tty's t_line selects a row: row 0 is the
 * old tty discipline, row 2 the new one, and the SLIP and tablet rows follow.
 * tty.c reaches a discipline only through this table, so a line discipline
 * that is not compiled in has a row of nodev() entries and the tty simply
 * refuses that mode.
 *
 * This is the same arrangement as bdevsw[]/cdevsw[]: the switch table is the
 * one link between the machine-independent code and whatever implements it.
 */
struct linesw
{
	int	(*l_open)();
	int	(*l_close)();
	int	(*l_read)();
	int	(*l_write)();
	int	(*l_ioctl)();
	int	(*l_rint)();
	int	(*l_rend)();
	int	(*l_meta)();
	int	(*l_start)();
	int	(*l_modem)();
};

extern	struct swdevt swdevt[];

extern	dev_t	rootdev;	/* device the root file system is on */
extern struct bdevsw	bdevsw[];
extern struct cdevsw	cdevsw[];
extern int		nblkdev;	/* entries in bdevsw[] */
extern int		nchrdev;	/* entries in cdevsw[] */
extern struct linesw	linesw[];	/* tty line disciplines */

/*
 * 4.3BSD numbers the console major block 0, and everything else follows
 * in the order conf.c lists it.  These are the numbers the device nodes in
 * /dev must agree with, so they are here rather than spelled out twice.
 */
#define	CDEV_CONSOLE	0
#define	CDEV_MEM	1
#define	CDEV_VGA	2

int	devopen();
#endif

