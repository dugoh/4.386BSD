/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)conf.c	7.13 (Berkeley) 5/26/88
 */

/*
 * conf.c -- the device switch tables.
 *
 * This is the file 4.3BSD writes by hand, and it stays hand-written here
 * for the same reason: the order of the entries *is* the major number, and
 * that has to agree with the device nodes in /dev, so it is not something
 * to generate without the filesystem agreeing too.
 *
 * What the config file controls is which entries exist.  The counts it
 * generates -- NWD, NFD, NWE -- are what the #if lines below test, exactly
 * as 4.3BSD's vax/conf.c tests NHP, NTE and so on.  Comment a device out
 * of KX386 and it leaves this table, which is the whole point.
 *
 * A driver is in the table even when its block operations are not written
 * yet: the major number is fixed now rather than later, the device can be
 * opened, and closing it is honest about not being able to read.  An open
 * that succeeds and a read that quietly returns nothing is how a
 * filesystem bug gets blamed on the filesystem.
 */

#include "param.h"
#include "systm.h"
#include "uio.h"
#include "conf.h"
#include "time.h"		/* struct timeval, which kernel.h needs */
#include "kernel.h"		/* lbolt, which the polled read sleeps on */
#include "ioctl.h"		/* TIOCGETP/TIOCSETP, struct sgttyb, struct winsize */
#include "tty.h"		/* struct tty, for d_ttys in the device rows */
#include "ttychars.h"		/* CINTR and the other default characters */
#include "pty.h"		/* NPTY, generated from the machine description */
#include "file.h"		/* FREAD/FWRITE, for the console's ioctl */
#include "signal.h"		/* SIGINT, for ^C */
#include "errno.h"		/* ENOTTY, for an ioctl the console lacks */
extern int wdopen(), wdclose(), wdread(), wdwrite(), wdioctl();

/*
 * The console.  cnopen and the rest are cons.c's -- the tty glue, next to
 * the UART -- and cons_tty is the tty they drive.  It is named here rather
 * than made a local of cons.c because cdevsw's last field publishes it:
 * fstat and fs reach a device's tty through d_ttys, and a row without one
 * is a device that does not admit to being a terminal.
 */
extern int	cnopen(), cnclose(), cnread(), cnwrite(), cnioctl();
extern struct tty cons_tty;

extern int	wdopen(), wdclose(), wdstrategy(), wdioctl(), wdpsize();
extern int	wddump();		/* wd.c: memory to the dump area */
extern int	comopen(), comclose(), comread(), comwrite(), comioctl();
extern struct tty com_tty[];	/* com.c: one per serial line */
extern int	lpopen(), lpclose(), lpwrite();
#if NLPA > 0
extern int	lpaopen(), lpaclose(), lpawrite();
#endif
extern int	vgaopen(), vgaclose(), vgammap();	/* cons.c: the frame buffer */
extern int	fdopen(), fdclose(), fdstrategy(), fdioctl(), fdpsize();
extern int	fdread(), fdwrite();	/* fd.c: the raw (character) floppy */
extern int	nulldev();		/* subr_xxx.c: the "nothing to do" entry */
extern int	nodev();		/* subr_xxx.c: the "no such device" entry */
extern int	nullread();		/* null.c: the null file */
extern int	nullwrite();
extern int	null_devioctl();
extern int	memread();		/* mem.c: /dev/mem, /dev/kmem */
extern int	memwrite();
extern int	ttselect();	/* tty.c: select on a terminal */
extern int	logopen();	/* subr_log.c: /dev/klog */
extern int	logclose();
extern int	logread();
extern int	logioctl();
extern int	logselect();

extern int	syopen();	/* tty_tty.c: /dev/tty */
extern int	syread();
extern int	sywrite();
extern int	syioctl();
extern int	syselect();

/*
 * The pty pair.  Each side is a character device of its own: pts is the
 * slave (what a program running under a pty opens, /dev/ttypN) and ptc the
 * controller (what makes it, /dev/ptyNN).  Compiled out when the machine
 * description asks for none, which is why the names are macros.
 */
#if NPTY > 0
extern int	ptsopen(), ptsclose(), ptsread(), ptswrite(), ptsstop();
extern int	ptcopen(), ptcclose(), ptcread(), ptcwrite(), ptcselect();
extern int	ptyioctl();
extern	struct tty pt_tty[];
#else
#define	ptsopen		nodev
#define	ptsclose	nodev
#define	ptsread		nodev
#define	ptswrite	nodev
#define	ptsstop		nulldev
#define	ptcopen		nodev
#define	ptcclose	nodev
#define	ptcread	nodev
#define	ptcwrite	nodev
#define	ptcselect	nodev
#define	ptyioctl	nodev
#define	pt_tty		0
#endif


/*
 * Character devices.  The console is major 0, as it is on every BSD of
 * this vintage, because a process that wants to write has to be able to
 * write before it knows anything about the machine.
 *
 * Its write path is ttwrite()'s now, through the tty glue in cons.c.  This
 * file used to carry console_write() as well -- a uiomove() loop calling
 * cnputc() per byte -- which was correct but was a second implementation of
 * what ttwrite() and cnstart() already do.  It is gone with the rest of the
 * hand-written discipline.
 */

/*
 * The console is a tty.
 *
 * This used to be a hand-written line discipline living right here: a
 * character queue, canonical line assembly, echo, backspace and ^U, all
 * reimplemented because the kernel had no tty layer.  sys/tty.c is now
 * 4.3BSD's own, so that machinery has one implementation and it is not in
 * this file.  The console's tty glue -- cnopen, cnclose, cnread, cnwrite,
 * cnioctl, cnstart and the poll that feeds it -- is in cons.c, next to the
 * UART it talks to.
 *
 * What follows is only what the device switch needs.
 */

struct cdevsw cdevsw[] = {
	/* open   close   read    write       ioctl  stop   reset  tty */
	/*
	 * 4.3BSD's console row, in this struct's field order.  d_stop and
	 * d_reset are nulldev, not zero: ttyflush() calls d_stop for every
	 * character device it closes, so a null there is a jump to address
	 * zero the first time anything closes the console.  That is exactly
	 * how a kernel test found it -- "and closes" trapped at pc 0x3f.
	 */
	{ cnopen,  cnclose, cnread,  cnwrite, cnioctl,
						 nulldev, nulldev, &cons_tty, ttselect },
#if NVGA > 0
	/*
	 * Major 1: /dev/vga, the text frame buffer.
	 *
	 * It exists for mmap(2): 4.3BSD's mmap maps a character device's
	 * memory, and the display is the device that facility was written
	 * for.  Read and write are nodev -- the way to use the frame
	 * buffer is to map it -- and d_mmap is vgammap().
	 *
	 * The open and close are real functions rather than nulls, because
	 * a null d_open is ENXIO at open(2) and then there is no descriptor
	 * to mmap.
	 */
	{ vgaopen, vgaclose, nodev, nodev, nodev,
						 nulldev, nulldev, 0, 0, vgammap },
#endif
#if NWE > 0
	{ 0,      0,      0,      0,          0,   0,     0,     0 },
#endif
#if NCOM > 0
	{ comopen, comclose, comread, comwrite, comioctl,
						 nulldev, nulldev, &com_tty[0], ttselect },
#endif
#if NLPT > 0
	{ lpopen, lpclose, 0,      lpwrite,    0,   0,     0,     0 },
#endif
#if NWD > 0
	/*
	 * Major 5: the raw disk.
	 *
	 * It has to be here for newfs, fsck and bad144, which write sectors
	 * directly because they are creating or repairing the file system the
	 * buffer cache would otherwise be caching.  The minor number is the
	 * same (unit << 3) | partition the block device uses, so /dev/rwd1a
	 * is character major 5, minor 8 -- and that is how 4.3BSD pairs them.
	 */
	{ wdopen, wdclose, wdread,   wdwrite,   wdioctl, 0, 0,   0 },
#endif
	/*
	 * Major 6: /dev/null.
	 *
	 * Last, and unconditional, because every system has one: it takes
	 * no hardware, no configuration and no per-unit state, and a shell
	 * script that cannot redirect to it is a shell script that fails.
	 * 4.3BSD reaches the same file through vax/mem.c's minor 2; there
	 * is no memory driver here to borrow a minor from, so it is a major
	 * of its own.
	 *
	 * d_stop and d_reset are nulldev for the reason the console row
	 * gives: ttyflush() calls d_stop for every character device it
	 * closes, so a zero there is a jump to address zero.
	 */
	{ nulldev, nulldev, nullread, nullwrite, null_devioctl,
						 nulldev, nulldev, 0, 0 },
	/*
	 * Major 7: /dev/mem and /dev/kmem.
	 *
	 * mem.c's minor 0 is physical memory and minor 1 is kernel memory;
	 * they answer the same question on this machine, because the kernel
	 * runs at its physical address and there is no separate kernel
	 * virtual space to distinguish.  Both exist because route(8) opens
	 * /dev/kmem by name to read the routing table.
	 */
	{ nulldev, nulldev, memread, memwrite, nodev,
						 nulldev, nulldev, 0, 0 },
	/*
	 * Major 8: /dev/klog, the kernel's message buffer.  printf() writes
	 * into it as well as to the console, so the last 4 KB of kernel
	 * output can be read back by a program.  No write entry -- the
	 * buffer is the kernel's to fill, and nodev means an open(O_WRONLY)
	 * fails at the write, which is the answer a caller can act on.
	 */
	{ logopen, logclose, logread, nodev, logioctl,
				 nulldev, nulldev, 0, logselect, 0, 0 },
	/*
	 * Major 9: /dev/tty, the controlling terminal.
	 *
	 *	syopen() and friends touch no device -- they look up
	 *	u_ttyp/u_ttyd and forward to whatever the process's
	 *	controlling terminal actually is.  That is what makes
	 *	/dev/tty work inside a pipeline and under a pty, and it is
	 *	why `tty' and a shell's job control need it.
	 *
	 *	4.3BSD puts it at major 2; here major 2 is the NE2000's
	 *	zero row, so it moves.  The minor is ignored, as upstream
	 *	ignores it; MAKEDEV creates it as 9/0.
	 */
	{ syopen, nulldev, syread, sywrite, syioctl,
				 nulldev, nulldev, (struct tty *)0, syselect },
	/*
	 * Majors 10 and 11: the pseudo-terminal pair.
	 *
	 *	10 is the slave -- /dev/ttypN, what a program under a pty
	 *	opens, reads and writes.  11 is the controller -- /dev/ptyNN,
	 *	what makes one and hands the slave's name to the child.
	 *
	 *	Upstream puts them at 20 and 21 in VAX's numbering; here the
	 *	free numbers are 10 and 11, and MAKEDEV is where the pair is
	 *	spelled out.  Both rows point at pt_tty, and pt_tty is the
	 *	CONSOLE's tty in neither case -- it is the window the pty
	 *	code owns.
	 *
	 *	NPTY == 0 compiles nodev in, so a description without
	 *	"pseudo-device pty" has the rows but no driver, which is
	 *	upstream's arrangement exactly.
	 */
	{ ptsopen, ptsclose, ptsread, ptswrite, ptyioctl,
				 ptsstop, nulldev, pt_tty, ttselect },
	{ ptcopen, ptcclose, ptcread, ptcwrite, ptyioctl,
				 nulldev, nulldev, pt_tty, ptcselect },
#if NFD > 0
	/*
	 * Major 12: the raw floppy.
	 *
	 *	The block device /dev/fd0a goes through the buffer cache; this
	 *	is the device newfs, fsck, disklabel -r and dd open as
	 *	/dev/rfd0a when they mean the medium itself.  4.3BSD pairs
	 *	the two by the same minor ((unit << 3) | partition), and
	 *	386BSD and NetBSD1 both put the raw floppy in cdevsw with
	 *	fdopen/fdclose/rawread/rawwrite/fdstrategy; this port has no
	 *	physio, so fdread/fdwrite are wd_physio's shape (one sector
	 *	at a time through a kernel buffer and uiomove).
	 */
	{ fdopen, fdclose, fdread,   fdwrite,   fdioctl, 0, 0,   0 },
#endif
#if NLPA > 0
	/*
	 * Major 13: /dev/lpa, the parallel port polled.
	 *
	 *	The same PC printer port lpt.c drives, from 386BSD's lpa(4):
	 *	a write-only character device with no interrupt handler and
	 *	no clist, for a port whose /ACK line is absent or unwired.
	 *	It is its own major rather than a minor of lpt because it is
	 *	a different driver with a different device node.
	 */
	{ lpaopen, lpaclose, 0,      lpawrite,  0,   0,     0,     0 },
#endif
};
int	nchrdev = sizeof(cdevsw) / sizeof(cdevsw[0]);

/*
 * mem_no -- the major device number of the memory special file.
 *
 * 4.3BSD sets this to the major of /dev/mem so that rwip() will allow a
 * negative file offset on that one device: /dev/mem addresses physical
 * memory from 0, and a program asking for offset -1 means the last byte,
 * which rwip() would otherwise reject as invalid.
 *
 * There is no /dev/mem here, so the value is one no device has and no
 * device gets the exception.  When a memory device is added it joins
 * cdevsw[] and this is set to its major, which is exactly the arrangement
 * vax/conf.c has.
 */
int	mem_no = 7;

/*
 * Block devices.  Major 0 is wd, 1 is fd, and the numbering is what
 * /dev/wd0a and /dev/fd0a will encode.
 */
struct bdevsw bdevsw[] = {
#if NWD > 0
	{ wdopen, wdclose, wdstrategy, wdioctl, wddump, wdpsize, D_DISK },
#else
	{ 0,      0,       0,          0, 0, 0,       0 },
#endif
#if NFD > 0
	{ fdopen, fdclose, fdstrategy, fdioctl, 0, fdpsize, D_DISK },
#else
	{ 0,      0,       0,          0, 0, 0,       0 },
#endif
};
int	nblkdev = sizeof(bdevsw) / sizeof(bdevsw[0]);
