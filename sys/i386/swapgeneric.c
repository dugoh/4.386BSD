/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)swapgeneric.c	7.9 (Berkeley) 12/1/90
 */
/*
 * swapgeneric.c -- the i386 "swap generic" configuration.
 *
 * 4.3BSD's sys/vax/swapgeneric.c is the kernel half of
 * "config vmunix swap generic": when the machine description asks for
 * generic swap, config(8) generates no swapvmunix.c and this file is
 * linked instead.  VAX's picks a root disk by looking through its
 * controller tables and asks the operator if RB_ASKNAME is set; an ISA
 * machine has neither a bus to ask nor an operator prompt here -- the
 * firmware already named the boot device, and autoconf.c's setroot() has
 * turned that word into rootdev by the time setconf() is called.
 *
 * On the VAX, generic swap means partition b of the root disk.  The i386
 * machine has a fixed set of four IDE disks (wd0-wd3) and the port can
 * swap across them: 4.3BSD's config(8) names several swap areas with
 * "swap on wd0 and wd1 ..." and swstrategy() interleaves them in dmmax
 * chunks.  The table below names partition b of all four, with the root
 * disk's entry moved to the front by setconf() so swdevt[0] -- the primary
 * swap and dump device -- is the root disk's swap as it is on the VAX.
 * The other entries are only candidates: a device is turned on by
 * swapon(2), which is what rc's `swapon -a' over /etc/fstab does, so a
 * machine whose fstab names one swap area uses one, and a machine whose
 * fstab names four swaps across all four.
 *
 * The minor number is unit << 3 | partition (WDUNITSHIFT / wdpart() in
 * wd.c), so wd0b is minor 1, wd1b minor 9, wd2b 17 and wd3b 25.
 */

#include "param.h"
#include "systm.h"
#include "conf.h"
#include "reboot.h"

/*
 * rootdev -- the default root if the firmware's boot device is unusable;
 * setroot() replaces it with the boot device when one was reported.
 */
dev_t	rootdev = makedev(0, 0);

#ifdef	SWAPWD1
#define	SWAPDEV		makedev(0, (1 << 3) | 1)	/* wd1b */
#else
#define	SWAPDEV		makedev(0, 1)			/* wd0b */
#endif

dev_t	argdev = SWAPDEV;
dev_t	dumpdev = SWAPDEV;

/*
 * sw_nblks is a FALLBACK, not the truth.  swapon(2) asks the label and
 * uses that (vm_swp.c), because the disk knows how big its own partition
 * is.  This number is what the boot self-test uses before anything has
 * called swapon(2), so it only has to be sane rather than exact.
 */
#define	SWAPBLKS	32512

struct	swdevt swdevt[] = {
#ifdef	SWAPWD1
	/*
	 * The gate's crash-dump kernel: the swap DISK is wd1b and the dump
	 * must land there (a 64MB machine cannot dump into the 16MB swap
	 * partition of the medium).  Keep it first, and setconf() leaves
	 * the order alone under this flag.
	 */
	{ makedev(0, (1 << 3) | 1), 0, SWAPBLKS },	/* wd1b */
	{ makedev(0, 1), 0, SWAPBLKS },			/* wd0b */
	{ makedev(0, (2 << 3) | 1), 0, SWAPBLKS },	/* wd2b */
	{ makedev(0, (3 << 3) | 1), 0, SWAPBLKS },	/* wd3b */
#else
	{ makedev(0, 1), 0, SWAPBLKS },			/* wd0b */
	{ makedev(0, (1 << 3) | 1), 0, SWAPBLKS },	/* wd1b */
	{ makedev(0, (2 << 3) | 1), 0, SWAPBLKS },	/* wd2b */
	{ makedev(0, (3 << 3) | 1), 0, SWAPBLKS },	/* wd3b */
#endif
	{ (dev_t)0, 0, 0 }
};

/*
 * setconf -- called from i386/autoconf.c after setroot(), which is where
 * 4.3BSD calls it from configure().  Put the root disk's swap first and
 * arm the dump device on it.
 */
setconf()
{
	register int i;
	dev_t rootb;
	struct swdevt tmp;

#ifndef	SWAPWD1
	/*
	 * wd is major 0 (bdevsw).  On another root device -- a floppy boot
	 * -- there is no wd partition b to prefer: leave the config
	 * order, whose first entry is still the default dump/swap device.
	 */
	if (major(rootdev) == 0) {
		rootb = makedev(0, (minor(rootdev) & ~07) | 1);
		for (i = 0; swdevt[i].sw_dev; i++)
			if (swdevt[i].sw_dev == rootb)
				break;
		if (swdevt[i].sw_dev != 0 && i != 0) {
			tmp = swdevt[0];
			swdevt[0] = swdevt[i];
			swdevt[i] = tmp;
		}
	}
#endif
	argdev = dumpdev = swdevt[0].sw_dev;
}
