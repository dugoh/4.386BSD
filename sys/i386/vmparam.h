/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vmparam.h	7.3 (Berkeley) 9/15/02
 */

/*
 * <machine/vmparam.h> -- the shape of this machine's address space.
 *
 * This file used to describe itself as a stand-in for a kernel with no VM,
 * and to explain that user virtual addresses were physical addresses because
 * there was no paging.  That stopped being true
 * when pmap.c turned cr0.PG on.  The constants below did not change; what
 * they *mean* did, and the difference is the whole point of this rewrite:
 *
 *   before	paging off.  USER_VA had to be a physical address, inside
 *		RAM, because a user address was not translated at all.  A
 *		process had no memory of its own; it read and wrote whatever
 *		was at that physical address.
 *
 *   now		paging on, and demand-driven.  USER_VA is a virtual address,
 *		the base of an EIGHT-megabyte window that the scheduler points
 *		at whatever physical pages the current process owns
 *		(pmap_uload()).  Two processes at the same virtual address see
 *		different memory, a page is made when it is touched
 *		(pmap_demand / pmap_datafault), and the window is two page
 *		tables -- one 4MB chunk each, allocated as one contiguous
 *		block so UPTX() indexes the whole window as a single array.
 *
 * What is unchanged is that a process still has exactly *one* region:
 * every process's code, data and stack live between USER_VA and
 * USER_VA + USER_SZ, growing toward each other.  This is a single-window
 * design, not a P0/P1 split, and the P0/P1 names below are kept only
 * because machine-independent code refers to them.  Because there is one
 * region, USER_SZ is a hard ceiling on a process's address space; that is
 * why it is 8MB rather than 4MB (one page table) and why it is the constant
 * to raise, one 4MB chunk at a time, when a program needs more.
 *
 * The number that matters most is still USRSTACK: the kernel has to know
 * where a user process's stack begins, because that is what a bare a.out's
 * entry code is handed.  It is the top of the one region.
 *
 * THE WINDOW IS NO LONGER CARVED OUT OF RAM, and that is the point of where
 * it sits.  It used to be at 32MB because it had to be: while paging was off
 * a user address WAS a physical address, so the region had to lie inside
 * memory.  Paging has been on for a long time, but the address stayed where
 * the pre-paging design put it, and the identity map -- through which the
 * kernel reaches every pool page's CONTENTS as `ctob(pa)' -- had to skip the
 * window's chunks to avoid colliding with it.
 *
 * That made the machine's minimum size an accident of the address:
 *
 *	USER_VA + USER_SZ = 40MB, so RAM had to EXCEED 40MB before a
 *	process could exist -- measured at the time: 32MB failed, 40MB
 *	failed by one page, 48MB was the smallest that booted.
 *
 * 4.3BSD on the VAX never had this.  Its kernel lives in P1 and its user
 * region in P0; neither is required to sit inside RAM, and a 4MB VAX ran a
 * full system.  Raising the window out of the low 4GB fixes the same thing
 * here: 1GB is above every physical address this kernel can map (it caps at
 * KIDENT_MAX, 64MB of identity space) and far below the page directory's
 * own mirror at 0xffc00000.
 *
 * The identity map now covers 0..min(RAM, KIDENT_MAX) with NO hole, so the
 * page pool runs to the top of the machine and the minimum RAM is the
 * kernel image plus enough pool to boot -- not the window's address.
 *
 * The constraints that remain: USER_VA must stay 4MB-aligned (the window is
 * one page-directory entry per 4MB chunk) and USER_VA + USER_SZ must stay
 * below the page directory's recursive mirror.  Nothing ties it to RAM.
 */

#ifndef _I386_VMPARAM_H_
#define _I386_VMPARAM_H_

/*
 * The one user region: where a process's code, data and stack live, and how
 * big it is.  Defined HERE and nowhere else; vmparam.h is the file that
 * describes the address space, and a second definition somewhere convenient
 * is how this value came to be wrong twice over.
 *
 * It was 0x200000 -- "2MB, clear of the image" -- and the image was 0x20fbbc
 * long, so the user region began *inside* the kernel: _kmemseg,
 * _kmemmapent and _wdlabelread sat in the top 64K of the region the user
 * program owns.  Nothing crashed, because the program is 178 bytes and its
 * stack is shallow, which is exactly the kind of luck that ends when
 * somebody writes a bigger program.
 *
 * The value is 1GB: PDX 256, two chunks, far above any physical address
 * this kernel can map and far below the page-directory mirror.
 */
#define	USER_VA		0x40000000	/* 1GB: user window, nowhere near RAM */
/*
 * EIGHT megabytes of user space, in two 4MB chunks.
 *
 * A slot's page tables are ONE CONTIGUOUS BLOCK of two pages -- one page
 * table per 4MB chunk -- and the two page-directory entries at 32MB and
 * 36MB name them in turn.  Contiguous is what makes the
 * block one array: entry i of the window lives at offset i*4 from the
 * block's start, so every lookup is one index and there is no chunk
 * arithmetic in any of the hot paths.
 *
 * Why more than 4MB at all: 4MB was the honest maximum for ONE page table,
 * and one table is where the design started.  A compiler on a large file
 * wants more, and the limit showed up as malloc failing -- which reads as a
 * compiler bug.  Four chunks is 16MB of address space per process, and the
 * page pool (57MB) is what bounds the resident total.
 *
 * The ceiling on this is the page directory, not this constant: the window
 * must be 4MB-aligned and fit below the page directory's mirror at 0xffc00000.
 */
#define	USER_SZ		0x800000	/* 8MB: two 4MB chunks */

/*
 * There is no P0/P1 split.  USRTEXT is where a user text segment may
 * begin; USRSTACK is the top of the user region, growing down, and the
 * initial stack pointer a program starts with is there.
 */
#define	USRTEXT		USER_VA
#define	USRSTACK	(USER_VA + USER_SZ)

/*
 * Region sizes a VAX would describe.  Here they are the user region
 * itself: the text and data limits together cannot exceed what is mapped.
 */
#define	P1LOW		0
#define	P1PAGES		(USER_SZ / NBPG)
#define	LOWPAGES	0
#define	HIGHPAGES	0

#define	MAXTSIZ		USER_SZ			/* max text size */
#define	DFLDSIZ		USER_SZ			/* initial data size */
#define	MAXDSIZ		USER_SZ			/* max data size */
#define	DFLSSIZ		(64 * 1024)		/* initial stack size */
#define	MAXSSIZ		USER_SZ			/* max stack size */

/*
 *	MAXSLP is 4.3BSD's sleep-priority ceiling, and it belongs in
 *	machine/vmparam.h because that is where the VAX's vmparam.h puts it.
 *	ps(1) reads it to decide whether a process is swapped out, and it was
 *	missing here -- which only showed when userland started being handed
 *	this header instead of the VAX's.  Nothing on this machine swaps on
 *	priority, so the number is upstream's and the name is the point.
 */
#define	MAXSLP		20			/* max sleep priority */

/*
 *	SAFERSS is 4.3BSD's "nominal small resident set size protected
 *	against replacement" (vax/vmparam.h: "We protect the last SAFERSS
 *	pages against paging and will just swap you out rather than paging
 *	you").  The constant belongs here for the same reason MAXSLP does:
 *	this is where the VAX's vmparam.h keeps it, and the i386 pmap scan
 *	reads it (pmap_small in pmap.c).  A process below the threshold is
 *	left alone by the pager; evicting a handful of pages buys almost
 *	nothing and turns the process's every wakeup into a fault -- which
 *	at the end of RAM and swap is how it dies.
 */
#define	SAFERSS		32			/* protected resident pages */

#endif /* _I386_VMPARAM_H_ */
