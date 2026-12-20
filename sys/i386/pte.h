/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)pte.h	7.4 (Berkeley) 5/2/88
 */

/*
 * <machine/pte.h> -- page table entries.
 *
 * This file used to describe itself as a reduced stand-in for a kernel with
 * no page tables, and it did so while pmap.c built a page directory, filled a
 * page table and set cr0.PG.  That is the worst kind of stale comment: a reader
 * looking for how the machine maps memory would find a file describing a
 * machine that no longer exists and conclude the port had no VM.  What is
 * here now is what is true.
 *
 * Two different things wear the name "pte" on this machine and they must
 * not be confused, because confusing them is how a page table gets filled
 * with words the hardware cannot read:
 *
 *   struct pte	the shape 4.3BSD's machine-independent code names.  It is
 *		VAX-shaped -- a frame number and a protection field -- and it
 *		is used for the *kernel map* bookkeeping that kern_malloc.c
 *		does (kmempt/ekmempt), not for anything the CPU looks at.
 *
 *    the real	i386 page table entries, in pmap.c.  Present is bit 0,
 *   entries	writable bit 1, user bit 2.  They live behind PM_V, PM_RW
 *		and PM_U, with names deliberately different from the PG_*
 *		below so that no file can accidentally write a VAX bit into a
 *		page table and still compile.
 *
 * So the PG_* values here are the VAX's.  They are kept because
 * machine-independent files test them (h/seg.h builds RO and RW out of them,
 * and vm_text.c passes those to settprot()), but on this machine they
 * describe nothing.  A file that inspects page-table bits here must use
 * pmap.c's, and this paragraph is the warning that it is about to get one of
 * the two wrong.
 *
 * Where the memory actually is, now.  (These figures used to read
 * "0..16MB", "16MB..end of RAM" and "32MB (USER_VA)"; every one was stale,
 * and the last was stale in a way that mattered -- see USER_VA below.)
 *
 *  0 .. KIDENT_MAX	identity mapped, kernel only: 64MB is what the static
 *			page tables have room for, and the real end is
 *			min(RAM, KIDENT_MAX).  The image, the buffer arena,
 *			the kernel stacks and u areas, and the VGA frame
 *			buffer all live here, and so does every free frame --
 *			the pool is this whole range.
 *  USER_VA (1GB)	one window, USER_SZ (8MB) long, mapped per process
 *			onto a run of those physical pages.  pmap_uload()
 *			points it at the process being switched to.
 *
 *	The window is a VIRTUAL address far above RAM, and that is a
 *	deliberate change: while it sat at 32MB the identity map had to skip
 *	the chunks it occupied, which cost the pool 2048 frames of a 64MB
 *	machine.  At 1GB there is nothing in RAM to skip.  MISCTODO and
 *	VMPRESSURE.md have the measurements.
 *
 * The user window is why copyin() can be written the way 4.3BSD writes it:
 * a user address either resolves through the process's own window or it
 * faults, and a fault during a user access is caught and reported as
 * EFAULT.  See physaddr() in pmap.c for the translation and uenter() in
 * Locore.c for the catching.
 */

#ifndef _I386_PTE_H_
#define _I386_PTE_H_

/*
 * A page table entry.  On a VAX this is a bitfield over a 32-bit word:
 * the frame number in the low 21 bits, then protection, modified and
 * fault bits.  There is nothing here to point at, so the entry carries
 * only the number a caller might ask for.
 */
struct pte {
	unsigned int	pg_pfnum;	/* page frame number */
};

/*
 * Access bits, kept so that 4.3BSD's machine-independent code compiles.
 *
 *	THIS HEADER'S COMMENT USED TO SAY "on a machine with no protection
 *	they describe nothing; every page is read/write", and that stopped
 *	being true when the port grew page tables: the real protection lives
 *	in pmap.c's PM_* bits (PM_V, PM_RW, PM_U, PM_TXT, PM_COW, PM_DEV), and
 *	some windows are read-only.  These VAX-shaped constants are not used
 *	to decide anything here; they exist so the shared sources build.
 */
#define	PG_V		0x80000000	/* valid */
#define	PG_PROT		0x78000000	/* all protection bits */
#define	PG_M		0x04000000	/* modified */
#define	PG_FOD		0x02000000	/* fault on demand */
#define	PG_PFNUM	0x001fffff	/* page frame number */

#define	PG_NOACC	0
#define	PG_KR		0x18000000	/* kernel read only */
#define	PG_KW		0x10000000	/* kernel read/write */
#define	PG_URKR		PG_KR		/* user read, kernel read */
#define	PG_URKW		PG_KR		/* user read/write, kernel read */
#define	PG_UW		PG_KW		/* user read/write */
#define	PG_MBZ		0		/* no bits must be zero */

/*
 * The kernel map.  Upstream declares these as arrays of pte; here they are
 * pointers into one array in kmem.c, so that kern_malloc.c's
 * "ekmempt - kmempt" still counts entries and "&kmempt[alloc]" still
 * names one.
 */
extern	struct pte *kmempt, *ekmempt;

/*
 * Vfmap -- the parent's page table, for vfork.
 *
 * 4.3BSD's vax/pte.h declares this array, and kern_fork.c's vfork path hands
 * it to uaccess() and vpassvm().  This machine's vfork does not build a
 * second page table for the child at all: it shares the parent's memory by
 * suspending the parent, which is what vfork's contract says, so there is
 * nothing for the array to hold and the functions that would read it do
 * nothing (see sys/vm_subr.c).  The declaration stays because that is where
 * 4.3BSD puts it and where the file that uses it looks.
 */
extern	struct pte Vfmap[];

#endif /* _I386_PTE_H_ */
