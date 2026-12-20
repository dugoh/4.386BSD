/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)machparam.h	7.10 (Berkeley) 1/21/88
 */

/*
 * machparam.h -- machine-dependent parameters for the i386.
 *
 * 4.3BSD's name for this file: sys/h/param.h is machine independent and
 * includes <machine/machparam.h> for the machine's own numbers.  Keeping
 * the name means machine-independent files that move in from 4.3BSD do not
 * have to be edited.
 */

#ifndef _I386_MACHPARAM_H_
#define _I386_MACHPARAM_H_

/*
 * The VAX's cpp predefines "vax" -- it is the machine it runs on -- so every
 * "#ifdef vax" in this tree silently takes the VAX path when the kernel is
 * cross-compiled here.  That is not cosmetic: it made bcmp, strlen, imin,
 * imax, min, max and ffs disappear from subr_xxx.c, because upstream guards
 * them with "!defined(vax)" on the grounds that the VAX gets them from its
 * own assembly or inline expansion.  This machine gets them from the C.
 *
 * So the symbol is taken back and the real one set.  Anything conditional
 * on the machine should test i386, which is defined below, and the few
 * places that test vax have been extended to know about it.
 */
#undef	vax
#define	i386	1

/*
 * Byte order.  Little-endian, like the VAX and Tahoe, which is why the
 * on-disk 4.3BSD structures need no translation -- see
 * vax386/docs/kernel-porting.md section 7.2.
 *
 * The values live in machine/endian.h and are INCLUDED, not repeated.
 * Upstream's vax/machparam.h is the model and does exactly this:
 *
 *	#ifndef BYTE_ORDER
 *	#include <machine/endian.h>
 *	#endif
 *
 * Repeating them here was not merely redundant.  It was what stopped
 * /usr/include/machine from being a symlink to this directory, the way
 * usr/include/Makefile.install's "symlinks" target makes it on a VAX or a
 * Tahoe: with both machparam.h and endian.h reachable through one
 * directory, LITTLE_ENDIAN and BYTE_ORDER were each defined twice and the
 * userland build stopped on the redefinition.  The per-header copy lists
 * that grew in runner.sh and vax386/tcguest.sh were working around this
 * line, not around anything the port actually needed.
 */
#ifndef	BYTE_ORDER
#include <machine/endian.h>
#endif

/*
 * The arithmetic limits, and WHY THEY ARE INCLUDED RATHER THAN WRITTEN HERE.
 *
 * On the VAX this file carries them: vax/machparam.h defines CHAR_BIT, CLK_TCK,
 * INT_MAX, LONG_MAX and the rest inline, and 4.3BSD has no machine/limits.h at
 * all.  That is why ucb/more/more.c uses LONG_MAX with no #include of its own --
 * it arrives through <sys/param.h> -> <machine/machparam.h>.
 *
 * This machine keeps them in <machine/limits.h>, which is the name the rest of
 * the world uses and where 386BSD puts them, and includes it here for the same
 * reason endian.h is included above: machine-independent code must find them
 * through this file, and a second copy here is how the two would drift.
 *
 * MEASURED: with the file absent, more.c failed on "LONG_MAX undefined" -- the
 * first program to notice, because it is the first that reaches these names
 * without naming them.
 */
#include <machine/limits.h>

#define	NBPG		4096		/* bytes/page */
#define	PGSHIFT		12		/* LOG2(NBPG) */
#define	PGOFSET		(NBPG-1)	/* byte offset into page */

/*
 * UPAGES -- the u area's size, in pages.
 *
 * On the VAX the u area lives in the process's page table, one copy per
 * process, and UPAGES says how many pages to map for it.  Here the u area is
 * a static struct in the kernel's own bss: there is one, it does not move,
 * and there is no page table to describe it.  One page covers it, and that
 * is what p_szpt wants.
 *
 * NPTEPG is page-table entries per page, which vmmac.h's ctopt() uses to
 * turn a page count into a page-table page count.  This machine's struct pte
 * (i386/pte.h) is one unsigned int, so a page holds NBPG/4 entries.
 */
#define	UPAGES		1		/* pages of u-area */
#define	NPTEPG		(NBPG/(sizeof (struct pte)))

/*
 * Where the console loads an image.  a_entry has to fall inside
 * [KERNEL_LOAD, KERNEL_LOAD+text+data+bss), so the kernel is linked
 * there and runs at its physical address -- there is no mapping yet.
 */
#define	KERNEL_LOAD	0x100000

/*
 * MACHINE -- the name of this machine, for code that prints one.
 *
 * The VAX's machparam.h carries it and machine-independent 4.3BSD code
 * reaches for it through <machine/machparam.h>.  Nothing in this tree reads
 * it today (measured: no use in usr/src outside comments), and it is defined
 * for the same reason limits.h is: once /usr/include/machine points at this
 * directory, whatever is missing here is undefined, and undefined is a
 * compile error somewhere far from the cause.
 */
#define	MACHINE		"i386"

/*
 * KERNBASE -- NOT an address here, and the value is chosen for that reason.
 *
 * On the VAX this is where kernel virtual memory begins: 0x80000000, with
 * the top bit marking a kernel address.  Machine-independent 4.3BSD code
 * tests and masks with it -- ps(1) does `addr & ~KERNBASE' to strip the
 * kernel half off a symbol value, and vtophys() asks `(loc & KERNBASE)'
 * whether an address is a kernel one.
 *
 * THIS MACHINE HAS NO KERNEL VIRTUAL ADDRESS SPACE.  The kernel is linked at
 * KERNEL_LOAD and runs at that physical address, and a process has one
 * 8MB window (vmparam.h) with everything else absent -- there is no second
 * half of the address space to name.  So KERNBASE is what the P0/P1 names in
 * vmparam.h are: a spelling kept because machine-independent code refers to
 * it, not a fact about this machine.
 *
 * The value is the VAX's, and that is deliberate rather than lazy.  Every
 * address this machine can produce is below 0x80000000, so the mask is
 * inert: `x & ~KERNBASE' is x, and `(x & KERNBASE) == 0' is true.  ps's
 * Sysmap path already fails its symbol lookup and falls back to the _usave
 * overlay, so the mask never runs on anything real -- and if it did, leaving
 * real addresses alone is the only behaviour that cannot corrupt an answer.
 * Zero would be the other candidate and is wrong: `x & ~0' is 0.
 */
#define	KERNBASE	0x80000000	/* not an address: see above */

/*
 * The console's serial port, and the stack the entry code uses until
 * something better is chosen.
 */
#define	COM1		0x3f8
#define	COM1_IER	(COM1+1)
#define	COM1_FCR	(COM1+2)
#define	COM1_LCR	(COM1+3)
#define	COM1_MCR	(COM1+4)
#define	COM1_LSR	(COM1+5)
#define	COM1_DLL	(COM1+0)
#define	COM1_DLM	(COM1+1)
#define	LSR_DR		0x01		/* receiver has a byte */
#define	LSR_TXRDY	0x20		/* transmitter holding register empty */

#define	BOOT_STACK	0x90000		/* what the console leaves us */

/*
 * Interrupt descriptor table.  One entry per vector, 8 bytes each; the
 * whole table is a single page, which is what lets it live in .bss and be
 * pointed at by one lidt.
 */
#define	NIDT		256
#define	IDTSZ		8
#define	IDT_SEL		0x08		/* flat 32-bit code, as the console leaves it */

/*
 * Interrupt gate types.  An exception gate is DPL 0; a system call gate
 * has to be DPL 3 or user code cannot execute it.
 */
#define	GATE_INT	0x8e		/* present, DPL 0, 32-bit interrupt gate */
#define	GATE_TRAP	0x8f		/* present, DPL 0, 32-bit trap gate */
#define	GATE_USER	0xee		/* present, DPL 3, for int $0x80 later */

/*
 * The 8259 pair, and the mask register of each.
 */
#define	ICU1		0x20
#define	ICU1MASK	0x21
#define	ICU2		0xa0
#define	ICU2MASK	0xa1

/*
 * A cluster is how many pages are read or written at once.  One, for now:
 * the i386 groups PTEs into clusters the way 4.3BSD does for the VAX, but
 * clustering pays off for a disk driver that does not exist yet.
 */
#define	CLSIZE		1
/*
 * log2(CLSIZE).  CLSIZE is 1 here -- one page to a cluster -- so the log
 * is 0 and CLSHIFT equals PGSHIFT.  4.3BSD's VAX has CLSIZE 2, which is
 * what ITS page-table machinery wants -- upstream's cmap and drum both index
 * in clusters.  This port's pmap has no cluster granularity at all: a frame
 * is a frame and a pte maps one, so a cluster here IS a page and CLSIZE 1
 * says so.  param.h's CLSHIFT is computed from this, so it has to exist.
 */
#define	CLSIZELOG2	0
#define	CLBYTES		(CLSIZE*NBPG)

/*
 * MBMEM_PAGES -- the size of the network arena, in pages.
 *
 * 128 pages is 512K, which is 512 clusters of MCLBYTES.  It lives here
 * rather than in i386/mbufmem.c because mbuf.h derives NMBCLUSTERS from it:
 * mclrefcnt[] is indexed by a cluster's position in the arena, so the array
 * has to be exactly as long as the arena is.  The two were written
 * independently once and the array was half the size it needed to be.
 */
#define	MBMEM_PAGES	128

/*
 * USER_VA and USER_SZ are in vmparam.h, which is where a description of the
 * address space belongs.  They used to be defined here as well, as
 * 0x200000 -- and the kernel image is 0x20fbbc long, so the "region clear of
 * the image" began inside it.  One definition, in one file.
 */

/*
 * Disk blocks.  The filesystem's unit is 512 bytes whatever the page size
 * is, and 4.3BSD puts these in the machine-dependent header because the
 * conversions are shifts.  dev_t, and the disk block number in a struct
 * buf, are both counted in these.
 */
#define	DEV_BSIZE	512
#define	DEV_BSHIFT	9		/* log2(DEV_BSIZE) */
#define	BLKDEV_IOSIZE	2048		/* block devices are read in these */
#define	MAXPHYS		(63 * 1024)	/* max raw I/O transfer size */

/*
 * Conversion between bytes and pages, as 4.3BSD names it.  The VAX spells
 * these with the page size in them; so does this.
 */
#define	btoc(x)		((((unsigned)(x)) + NBPG - 1) / NBPG)
#define	ctob(x)		((x) * NBPG)

/*
 * Bytes to disk blocks and back.  Shifts, so they are cheap, and unsigned
 * so that a negative count cannot become a huge positive one.
 */
#define	btodb(bytes)	((unsigned)(bytes) >> DEV_BSHIFT)
#define	dbtob(db)	((unsigned)(db) << DEV_BSHIFT)

/*
 * Swap accounting, as 4.3BSD names it.
 *
 * The VAX defines four of these in a block: ctos/stoc (core clicks to
 * segments and back) and ctod/dtoc/dtob (the swap map's units).  Two of them
 * are needed here and the other two are not -- measured: the port's own
 * userland uses ctod and dtob, in ps's swap-reading path, and nothing uses
 * ctos, stoc or dtoc.  They are omitted rather than copied so that a reader
 * cannot mistake an unused name for a supported one.
 *
 * ctod is IDENTITY, exactly as on the VAX, and not because this machine's
 * page is bigger.  Its argument is a virtual swap address from the swap map
 * (swblk_t), and the VAX's is identity because there a click is a disk block
 * -- 512 bytes each.  Here a click is a page, but the swap map is still
 * counted in disk blocks: ps compares the result against dmp->dm_size, which
 * is in the same units.  Writing `(x) * (NBPG/DEV_BSIZE)' here because
 * NBPG is 4096 would scale a value that was never in pages.
 *
 * dtob converts disk blocks to BYTES, and the VAX spells it `(x)<<PGSHIFT'
 * -- 9 there, which is DEV_BSHIFT.  Here PGSHIFT is 12, so the VAX's
 * spelling would be eight times too large; DEV_BSHIFT is the shift that
 * means what the name says.
 */
#define	ctod(x)		(x)
#define	dtob(x)		((x) << DEV_BSHIFT)

/*
 * Argument space, handed to rminit() for argmap.
 */
#define	ARGMAPSIZE	16

#ifdef	KERNEL
/*
 * Where the kernel image ends, from the linker.
 *
 * These are *addresses*, not ints: `etext' is the first address past the
 * text segment and `end' the first past the bss.  Declaring them `int' means
 * every use has to remember to write `&end' and every use that forgets
 * compares an address against a value, which compiles and is meaningless.
 * Declared `char[]' the array name *is* the address, which is what every
 * caller wants.
 *
 * KERNEL only, and that is not tidiness.  Now that /usr/include/machine is a
 * symlink into this directory, userland sees this file for the first time in
 * its life -- and userland already has its own `end' from the guest's
 * headers, declared a different way.  Measured: the very first build after
 * the links went in died with
 *
 *	"/usr/include/machine/machparam.h", line 205: redeclaration of end
 *
 * three times, for sh, ps and more.  Nothing in userland wants these three:
 * they are the kernel's view of its own image, read by rminit() for argmap.
 * Upstream puts machine internals under #ifdef KERNEL for the same reason
 * (its vax/machparam.h ends with "#endif KERNEL"), and this block was simply
 * never brought under one because until the symlink it was never installed.
 */
extern	char	etext[];
extern	char	edata[];
extern	char	end[];
#endif	/* KERNEL */

#endif
