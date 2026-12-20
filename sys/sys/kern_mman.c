/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_mman.c	7.4 (Berkeley) 7/10/87
 */

/*
 * kern_mman.c -- the mmap family, 4.3BSD's, and brk().
 *
 * WHAT 4.3BSD's mmap IS, because it is not 4.4BSD's and the difference
 * decides how much there is to port.  Upstream's mmap maps a CHARACTER
 * DEVICE's memory into a process through cdevsw[].d_mmap.  It is for frame
 * buffers: vbmap() in the VAX's vga driver hands back the display's pages,
 * smmap() writes them into the process's page table, and a program draws.
 * There is no file-backed page cache here, no unified buffer cache, and no
 * vm_map to allocate from -- upstream asks the CALLER for the address and
 * checks that it is inside the process.
 *
 * That also explains the three empty bodies further down: mprotect(),
 * madvise() and mincore() are literally `{ }' in 4.3BSD's kern_mman.c.
 * They are wireable and they return success, and this port does the same
 * rather than inventing behaviour upstream does not have.  Saying so is
 * better than a comment claiming a feature that does not exist.
 *
 * The port's difference from upstream is where the frame numbers come from.
 * Upstream writes the device's frame into a pte's pg_pfnum field, in place,
 * because on the VAX the user's page table is a real array the kernel edits.
 * Here each slot has its own table and the mapping has to be made through it
 * (pmap_mapdev), or the CPU will not see it.  The contract is upstream's.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "file.h"
#include "proc.h"
#include "machine/vmparam.h"	/* USRTEXT, USRSTACK, USER_SZ */
#include "vadvise.h"		/* VA_NORM, VA_ANOM, VA_SEQL */
#include "inode.h"		/* struct inode, for a mapped device's mode */
#include "conf.h"		/* cdevsw[], for d_mmap */
#include "mman.h"		/* PROT_*, MAP_SHARED */

/*
 * munmapfd -- drop the mapping a descriptor owns, on close.
 *
 *	4.3BSD's, which walks the pages the descriptor mapped and puts each
 *	back to an anonymous fill-on-zero pte.  The reason it exists is that
 *	a mapping outlives nothing: closing the device must not leave the
 *	process holding pages that belong to hardware it no longer has open.
 *
 *	Called from kern_descrip.c on close and on fcntl(F_DUPFD) failure, so
 *	it runs for every descriptor on every close.  The common case is "this
 *	descriptor never mapped anything", and that costs one test.
 */
/*
 * munmapfd -- BOTH HALVES.
 *
 *	4.3BSD's mmap family maps a CHARACTER DEVICE's memory into a process
 *	through cdevsw[].d_mmap; on a VAX that writes the device's frame into
 *	a pte the kernel can edit in place (smmap() builds it, munmap() clears
 *	it).  This machine's page tables belong to pmap.c, so the same work
 *	goes through pmap_mapdev()/pmap_unmapdev()/pmap_protect().  Same
 *	contract, different way of reaching the pte -- the case both halves
 *	exist for.
 */
#if defined(i386)

munmapfd(fd)
	int fd;
{
	extern int pmap_unmapdev();
	register struct mmap *mmp;
	register int i, ndx;
	unsigned va;

	if (fd < 0 || fd >= NOFILE)
		return;
	if ((u.u_pofile[fd] & UF_MAPPED) == 0)
		return;
	mmp = &u.u_mmap[fd];
	ndx = u.u_procp->p_ndx;
	for (i = 0; i < mmp->um_len; i++) {
		va = (unsigned)USRTEXT + (unsigned)(mmp->um_base + i) * NBPG;
		(void) pmap_unmapdev(ndx, va);
	}
	mmp->um_base = 0;
	mmp->um_len = 0;
	u.u_pofile[fd] &= ~UF_MAPPED;
}
#else /* vax, tahoe -- 4.3BSD's munmapfd, verbatim */

munmapfd(fd)
	int fd;
{
#ifdef MMAP
	register struct pte *pte;
	register int i;
	register struct mmap *mmp;

	if ((u.u_pofile[fd]&UF_MAPPED) == 0)
		panic("munmapfd");
	mmp = &u.u_mmap[fd];
	pte = vtopte(u.u_procp, mmp->um_base);
	for (i = 0;  i < mmp->um_len; i++) {
		if (pte->pg_v && pte->pg_fod) {
			*(int *)pte = PG_UW|PG_FOD;
			((struct fpte *)pte)->pg_fileno = PG_FZERO;
		}
		pte++;
	}
	newptes(vtopte(u.u_procp, mmp->um_base), mmp->um_base, mmp->um_len);
	mmp->um_base = 0;
	mmp->um_len = 0;
#endif
	u.u_pofile[fd] &= ~UF_MAPPED;
}
#endif /* i386 */


/*
 * smmap -- mmap(2), 4.3BSD's device mapping.
 *
 *	Upstream's checks, in upstream's order, because each one is a
 *	different way for the call to be wrong and the caller can act on
 *	them differently: a descriptor that is not a character device is
 *	EINVAL, a device with no d_mmap is EINVAL, an unaligned request is
 *	EINVAL, a PROT_WRITE on a read-only descriptor is EINVAL, and a
 *	descriptor already mapped is EBUSY.
 *
 *	The one thing that differs is what happens at the end.  Upstream
 *	writes the device's frame straight into the process's pte, because
 *	on the VAX the user page table is an array the kernel edits.  Here
 *	each slot has its own table and the mapping has to be made through
 *	pmap_mapdev(), or the CPU goes on reading the page it already had.
 *
 *	On a failure part way through, the pages already mapped are given
 *	back.  Upstream does not do that and would leave the process holding
 *	a partial mapping the call said it did not make; the pages it leaked
 *	are device pages, so nothing corrupts, but the mapping is a lie.
 */
/*
 * smmap -- BOTH HALVES.
 *
 *	4.3BSD's mmap family maps a CHARACTER DEVICE's memory into a process
 *	through cdevsw[].d_mmap; on a VAX that writes the device's frame into
 *	a pte the kernel can edit in place (smmap() builds it, munmap() clears
 *	it).  This machine's page tables belong to pmap.c, so the same work
 *	goes through pmap_mapdev()/pmap_unmapdev()/pmap_protect().  Same
 *	contract, different way of reaching the pte -- the case both halves
 *	exist for.
 */
#if defined(i386)

smmap()
{
	struct a {
		caddr_t	addr;
		int	len;
		int	prot;
		int	share;
		int	fd;
		long	pos;
	} *uap = (struct a *)u.u_ap;
	register struct file *fp;
	register struct inode *ip;
	int off, pm, (*mapfun)();
	dev_t dev;
	extern struct file *getinode();
	extern int pmap_mapdev(), pmap_unmapdev();

	fp = getinode(uap->fd);
	if (fp == (struct file *)0)
		return;
	ip = (struct inode *)fp->f_data;
	if ((ip->i_mode & IFMT) != IFCHR) {
		u.u_error = EINVAL;
		return;
	}
	dev = ip->i_rdev;
	if (major(dev) < 0 || major(dev) >= nchrdev ||
	    cdevsw[major(dev)].d_mmap == 0) {
		u.u_error = EINVAL;
		return;
	}
	mapfun = cdevsw[major(dev)].d_mmap;
	if (((int)uap->addr & (NBPG - 1)) || (uap->len & (NBPG - 1)) ||
	    (uap->pos & (NBPG - 1)) || uap->len <= 0) {
		u.u_error = EINVAL;
		return;
	}
	if ((uap->prot & PROT_WRITE) && (fp->f_flag & FWRITE) == 0) {
		u.u_error = EINVAL;
		return;
	}
	if ((uap->prot & PROT_READ) && (fp->f_flag & FREAD) == 0) {
		u.u_error = EINVAL;
		return;
	}
	if (uap->share != MAP_SHARED) {
		u.u_error = EINVAL;
		return;
	}
	if (u.u_pofile[uap->fd] & UF_MAPPED) {
		u.u_error = EBUSY;
		return;
	}
	/*
	 *	The range has to be inside the process's window, and upstream's
	 *	isadsv() test is the same sentence: an address the process does
	 *	not have cannot be given one.
	 */
	if ((unsigned)uap->addr < (unsigned)USRTEXT ||
	    (unsigned)(uap->addr + uap->len) > (unsigned)USRSTACK ||
	    (unsigned)(uap->addr + uap->len) < (unsigned)uap->addr) {
		u.u_error = EINVAL;
		return;
	}
	/*
	 *	A read-only mapping leaves PM_RW clear, so a write faults and
	 *	becomes SIGSEGV -- which is what PROT_READ promises.
	 */
	pm = (uap->prot & PROT_WRITE) != 0;

	for (off = 0; off < uap->len; off += NBPG) {
		register int pa;

		pa = (*mapfun)(dev, uap->pos + off, uap->prot);
		if (pa < 0 ||
		    pmap_mapdev(u.u_procp->p_ndx,
			(unsigned)((char *)uap->addr + off), pa, pm) < 0) {
			/*
			 *	Undo what was already mapped, so a refused
			 *	call leaves the address space as it found it.
			 */
			register int back;

			for (back = 0; back < off; back += NBPG)
				(void) pmap_unmapdev(u.u_procp->p_ndx,
				    (unsigned)((char *)uap->addr + back));
			u.u_error = EINVAL;
			return;
		}
	}
	u.u_mmap[uap->fd].um_base =
	    ((unsigned)uap->addr - (unsigned)USRTEXT) / NBPG;
	u.u_mmap[uap->fd].um_len = uap->len / NBPG;
	u.u_pofile[uap->fd] |= UF_MAPPED;
	/*
	 *	The mapping is at the address the CALLER named; upstream returns
	 *	nothing because there is nothing to choose.  Handing the address
	 *	back is what mmap(2) means on every machine and costs a store.
	 */
	u.u_r.r_val1 = (int)uap->addr;
}
#else /* vax, tahoe -- 4.3BSD's smmap, verbatim */

smmap()
{
#ifdef MMAP
	struct a {
		caddr_t	addr;
		int	len;
		int	prot;
		int	share;
		int	fd;
		off_t	pos;
	} *uap = (struct a *)u.u_ap;
	register struct file *fp;
	register struct inode *ip;
	register struct pte *pte;
	int off, fv, lv, pm, (*mapfun)();
	dev_t dev;
	extern struct file *getinode();

	fp = getinode(uap->fd);
	if (fp == NULL)
		return;
	ip = (struct inode *)fp->f_data;
	if ((ip->i_mode & IFMT) != IFCHR) {
		u.u_error = EINVAL;
		return;
	}
	dev = ip->i_rdev;
	mapfun = cdevsw[major(dev)].d_mmap;
	if (mapfun == NULL) {
		u.u_error = EINVAL;
		return;
	}
	if (((int)uap->addr & CLOFSET) || (uap->len & CLOFSET) ||
	    (uap->pos & CLOFSET)) {
		u.u_error = EINVAL;
		return;
	}
	if ((uap->prot & PROT_WRITE) && (fp->f_flag&FWRITE) == 0) {
		u.u_error = EINVAL;
		return;
	}
	if ((uap->prot & PROT_READ) && (fp->f_flag&FREAD) == 0) {
		u.u_error = EINVAL;
		return;
	}
	if (uap->share != MAP_SHARED) {
		u.u_error = EINVAL;
		return;
	}
	if (u.u_pofile[uap->fd]&UF_MAPPED) {		/* XXX */
		u.u_error = EBUSY;			/* XXX */
		return;					/* XXX */
	}						/* XXX */
	fv = btop(uap->addr);
	lv = btop(uap->addr + uap->len - 1);
	if (lv < fv || !isadsv(u.u_procp, fv) || !isadsv(u.u_procp, lv)) {
		u.u_error = EINVAL;
		return;
	}
	for (off = 0; off < uap->len; off += NBPG)
		if ((*mapfun)(dev, uap->pos+off, uap->prot) == -1) {
			u.u_error = EINVAL;		/* XXX */
			return;
		}
	if (uap->prot & PROT_WRITE)
		pm = PG_UW;
	else
		pm = PG_URKR;
	for (off = 0; off < uap->len; off += NBPG) {
		pte = (struct pte *)vtopte(u.u_procp, fv);
		u.u_procp->p_rssize -= vmemfree(pte, 1);
		*(int *)pte = pm;
		pte->pg_v = 1;
		pte->pg_fod = 1;
		pte->pg_pfnum = (*mapfun)(dev, uap->pos+off, uap->prot);
		fv++;
	}
	u.u_procp->p_flag |= SPTECHG;
	u.u_mmap[uap->fd].um_base = fv;
	u.u_mmap[uap->fd].um_len = btoc(uap->len);
	u.u_pofile[uap->fd] |= UF_MAPPED;
#endif
}
#endif /* i386 */


/*
 * munmap -- mmap(2)'s other half: take the mapping away.
 *
 *	4.3BSD rewrites each page as an anonymous fill-on-zero pte, so the
 *	address stays readable and reads zero -- it does not become a hole.
 *	pmap_unmapdev() leaves the entry absent, which this port's demand
 *	machinery fills with a zero page on the next touch: the same answer,
 *	arrived at a different way.
 *
 *	Upstream does not touch u_mmap[] here, and neither does this, so a
 *	later close finds a mapping that is no longer there and quietly does
 *	nothing.  That is upstream's behaviour and it is harmless: unmapping
 *	an unmapped page is not an error worth reporting.
 */
/*
 * munmap -- BOTH HALVES.
 *
 *	4.3BSD's mmap family maps a CHARACTER DEVICE's memory into a process
 *	through cdevsw[].d_mmap; on a VAX that writes the device's frame into
 *	a pte the kernel can edit in place (smmap() builds it, munmap() clears
 *	it).  This machine's page tables belong to pmap.c, so the same work
 *	goes through pmap_mapdev()/pmap_unmapdev()/pmap_protect().  Same
 *	contract, different way of reaching the pte -- the case both halves
 *	exist for.
 */
#if defined(i386)

munmap()
{
	struct a {
		caddr_t	addr;
		int	len;
	} *uap = (struct a *)u.u_ap;
	int off;
	extern int pmap_unmapdev();

	if (((int)uap->addr & (NBPG - 1)) || (uap->len & (NBPG - 1)) ||
	    uap->len <= 0) {
		u.u_error = EINVAL;
		return;
	}
	if ((unsigned)uap->addr < (unsigned)USRTEXT ||
	    (unsigned)(uap->addr + uap->len) > (unsigned)USRSTACK ||
	    (unsigned)(uap->addr + uap->len) < (unsigned)uap->addr) {
		u.u_error = EINVAL;
		return;
	}
	for (off = 0; off < uap->len; off += NBPG)
		(void) pmap_unmapdev(u.u_procp->p_ndx,
		    (unsigned)((char *)uap->addr + off));
	u.u_r.r_val1 = 0;
}
#else /* vax, tahoe -- 4.3BSD's munmap, verbatim */

munmap()
{
#ifdef MMAP
	register struct a {
		caddr_t	addr;
		int	len;
	} *uap = (struct a *)u.u_ap;
	register struct pte *pte;
	int off, fv, lv;

	if (((int)uap->addr & CLOFSET) || (uap->len & CLOFSET)) {
		u.u_error = EINVAL;
		return;
	}
	fv = btop(uap->addr);
	lv = btop(uap->addr + uap->len - 1);
	if (lv < fv || !isadsv(u.u_procp, fv) || !isadsv(u.u_procp, lv)) {
		u.u_error = EINVAL;
		return;
	}
	for (off = 0; off < uap->len; off += NBPG) {
		pte = vtopte(u.u_procp, fv);
		u.u_procp->p_rssize -= vmemfree(pte, 1);
		*(int *)pte = PG_UW|PG_FOD;
		((struct fpte *)pte)->pg_fileno = PG_FZERO;
		fv++;
	}
	u.u_procp->p_flag |= SPTECHG;
#endif
}
#endif /* i386 */


/*
 * mprotect, madvise, mincore -- 4.3BSD's bodies, which are empty.
 *
 *	These are not stubs standing in for work: in upstream's
 *	kern_mman.c each of them is literally
 *
 *		mprotect()
 *		{
 *
 *		}
 *
 *	because 4.3BSD's mmap is a device-mapping facility for frame
 *	buffers and these calls came from 4.4BSD's different design.  They
 *	are wired here so a program that calls them gets success rather
 *	than ENOSYS, and they do nothing because there is nothing in
 *	upstream to do.
 *
 *	What filling them would take, recorded so the next person does not
 *	have to rediscover it: mprotect needs the pte's prot bits to be
 *	settable per range and PM_DEV pages to be included; mincore needs a
 *	way to ask the pmap "is this page present" per address, which is
 *	pmap_slot_phys() != -1; madvise would have to mean something to a
 *	replacement policy, and this port's clock hand has no mode to
 *	select.
 */
/*
 * mprotect -- change the protection of a range of the caller's address
 * space.
 *
 *	A 386 HAS TWO PERMISSIONS: readable-and-executable, or writable.  There
 *	is no separate execute bit (no NX), so PROT_EXEC cannot be withheld and
 *	PROT_READ cannot be withheld except by making the page absent, which is
 *	a different operation with a different cost.  This call therefore
 *	answers about the ONE permission the hardware has:
 *
 *	    PROT_WRITE present		the range becomes writable
 *	    PROT_WRITE absent		the range becomes read-only
 *	    PROT_NONE			EINVAL -- see below
 *
 *	PROT_EXEC is accepted and ignored, and the man page says so rather than
 *	pretending the request was honoured.  Returning success for a request
 *	the machine cannot implement is the failure mode this port has spent a
 *	milestone removing from other places.
 *
 *	PROT_NONE is EINVAL for a REASON, not for convenience.  It needs a way
 *	to say "present but refused", and every pte bit is spoken for: V, RW, U,
 *	and the absent-state markers FOD/DFOD/REC/SWP, plus A and D which the
 *	CPU writes.  0x080 is the only spare, and it is already named PM_PS --
 *	which is read only at PAGE-DIRECTORY level (a 4MB page) and so would
 *	not collide with a pte use, but reusing a bit with two meanings is how
 *	the next reader loses an afternoon.  A software table beside the pte
 *	would work and would be paid for on every fault; that is a real cost for
 *	a call upstream leaves empty, so it is not taken here.
 *
 *	THE RANGE MUST LIE WITHIN ONE PROCESS'S WINDOW and is checked in
 *	pmap_protect(), which is where the slot geometry lives.  The shared-text
 *	rule -- widening over a text page takes a private copy first, because
 *	otherwise one process would be writing the frame every other process is
 *	executing -- is enforced there too, and it is the reason this call is
 *	not merely a bit flip.
 */
/*
 * mprotect -- BOTH HALVES.
 *
 *	4.3BSD's mmap family maps a CHARACTER DEVICE's memory into a process
 *	through cdevsw[].d_mmap; on a VAX that writes the device's frame into
 *	a pte the kernel can edit in place (smmap() builds it, munmap() clears
 *	it).  This machine's page tables belong to pmap.c, so the same work
 *	goes through pmap_mapdev()/pmap_unmapdev()/pmap_protect().  Same
 *	contract, different way of reaching the pte -- the case both halves
 *	exist for.
 */
#if defined(i386)

mprotect()
{
	struct a {
		caddr_t	addr;
		int	len;
		int	prot;
	} *uap = (struct a *)u.u_ap;
	extern int pmap_protect();

	if (uap->len == 0)
		return (0);
	if (uap->prot == PROT_NONE)
		return (EINVAL);	/* see the comment above */
	return (pmap_protect(u.u_procp->p_ndx, (unsigned)uap->addr,
	    (unsigned)uap->len, (uap->prot & PROT_WRITE) != 0));
}
#else /* vax, tahoe -- 4.3BSD's mprotect, verbatim */

mprotect()
{

}
#endif /* i386 */


madvise()
{

}

mincore()
{

}

/*
 * ovadvise -- vadvise(2), the pre-4.3BSD memory-advice call.
 *
 *	4.3BSD implements this by walking the process's page tables and
 *	setting SSEQL (sequential) or SUANOM (anomalous sampling) on the proc,
 *	which its page-replacement policy then reads.  Neither flag has a
 *	meaning here: this port evicts single-owner pages through a clock hand
 *	(pmap_pagescan) with no sequential or sampled mode to select, and
 *	neither flag has a reader anywhere in this tree.
 *
 *	So the honest port is to accept the call and return success, which is
 *	also what it amounts to on any machine whose pageout policy ignores
 *	the advice -- the call is obsolete in 4.3BSD's own words ("awaiting
 *	new madvise").  What is NOT done is acknowledging it silently in a way
 *	that pretends a policy changed: this comment is the record that it did
 *	not.
 *
 *	The argument is checked against the three values vadvise.h documents,
 *	returning EINVAL for anything else.  4.3BSD does not check, but
 *	returning success for garbage is a worse answer than saying so.
 */
ovadvise()
{
	register struct a {
		int	anom;
	} *uap = (struct a *)u.u_ap;

	switch (uap->anom) {
	case VA_NORM:
	case VA_ANOM:
	case VA_SEQL:
		u.u_r.r_val1 = 0;
		return;
	}
	u.u_error = EINVAL;
}

/*
 * getpagesize -- sysent 64, 4.3BSD's own body.
 *
 * libc's getpagesize.s traps on 64, and 64 was unwired, so getpagesize()
 * returned -1.  malloc() uses it for its bucket size and for the amount it
 * asks sbrk() for: with -1 it computed a hopeless size, sbrk() refused, and
 * malloc returned NULL -- which is why stdio fell back to one write(2) per
 * character and why the shell's own allocation failed.
 *
 * Two lines, and portable as written: NBPG is the page size and CLSIZE the
 * number of pages per click.
 */
getpagesize()
{

	u.u_r.r_val1 = NBPG * CLSIZE;
}

/*
 * sbrk, sstk, msync -- sysent 69, 70 and 65.
 *
 *	Empty in 4.3BSD, and left empty here.  Each is worth a line of
 *	explanation because an empty body looks like an oversight:
 *
 *	sbrk() was superseded by brk() before this release existed; libc's
 *	sbrk() calls obreak() and tracks the break itself, so the syscall
 *	has no caller and does nothing if called.  4.3BSD keeps the slot
 *	because the number was assigned, not because anything uses it.
 *
 *	sstk() set the stack bottom, from the days when stacks were
 *	explicitly grown.  Obsolete by this release; wired to a no-op
 *	exactly as upstream wires it.
 *
 *	msync() is the interesting one.  syscall.h names slot 65 SYS_mremap,
 *	but upstream's own sysent table puts msync there -- mremap never
 *	landed, and the header kept a name for a call that does not exist.
 *	The table is what the kernel implements, so the table wins: 65 is
 *	msync(), and the header now says so too.
 *
 *	All three return 0, which is what upstream returns.
 */
sbrk()
{

}

sstk()
{

}

msync()
{

}

/*
 * obreak -- brk(), sysent 17.
 *
 * libc's sbrk() traps on 17, and 17 was unwired, so every sbrk() returned -1
 * and every malloc() in the system failed.  That did not look like a missing
 * system call; it looked like stdio being broken, because _flsbuf() calls
 * malloc() for its buffer and falls back to one write(2) per character when
 * it fails.  `echo' worked and was doing a system call per byte.
 *
 * 4.3BSD's obreak() sizes a paging segment: it converts the new break to
 * clicks, compares against u_dsize, checks RLIMIT_DATA, and calls expand()
 * to allocate pages.  There is no paging here -- the whole user window is
 * mapped at USER_VA when the program is exec'd -- so "growing the data
 * segment" is a bounds check and arithmetic, and nothing is allocated.
 *
 * What is worth refusing is the one thing that can actually go wrong: a
 * break that runs into the stack.  The heap grows up from the end of bss and
 * the stack grows down from USRSTACK, and the ceiling here is the *current*
 * user stack pointer rather than a constant, because that is the number that
 * says how much room is really left.  One page of gap is kept so that a
 * single push cannot cross the line the check just drew.
 *
 * This is deliberately not upstream's code.  A port that pretended to have
 * expand() would be lying about the machine; a port that refused brk
 * outright would have no malloc.  This is the honest middle: what this
 * machine can actually promise.
 */
#define	BRKGUARD	NBPG

static int	brksaid;	/* refusals reported, bounded like the OOM message */

/*
 * obreak -- BOTH HALVES.
 *
 *	obreak() grows and shrinks the heap.  4.3BSD walks the u area and calls
 *	chksize()/expand(); this port demands and releases pages through pmap.c,
 *	because its window is allocated per page rather than mapped whole.
 */
#if defined(i386)

obreak()
{
	register struct a {
		caddr_t	nsiz;
	} *uap = (struct a *)u.u_ap;
	register unsigned n, sp;

	n = (unsigned)uap->nsiz;
	/*
	 * Below the start of the window is not a break, it is a mistake: the
	 * text and the data live there and cannot be grown backwards.
	 *
	 *	There was a second check here -- refuse a break below
	 *	`u_imageend' -- and it was wrong, and it broke the Bourne
	 *	shell.  The reasoning was that since nothing is unmapped when
	 *	the break shrinks, a program could go on writing below its own
	 *	data.  That is true, and it is not this call's business: on a
	 *	VAX, 4.3BSD allows a break to shrink arbitrarily and frees the
	 *	pages, and programs rely on it.  sh's stakchk() gives back 512
	 *	bytes whenever its arena has slack --
	 *
	 *		IF (brkend-stakbas)>BRKINCR+BRKINCR
	 *		THEN	setbrk(-BRKINCR);
	 *
	 *	-- and its break starts at exactly `_end', so the very first
	 *	shrink lands below the image.  With the check in place every
	 *	one of those returned EINVAL, and setbrk()'s
	 *
	 *		a = sbrk(incr); brkend = a + incr;
	 *
	 *	made brkend from -1.  The arena then never grew again.
	 *
	 *	A guard belongs where the write happens, not on a size.  The
	 *	floor stays, because a break below the text is nonsense.
	 */
	/*
	 *	Every refusal says which test refused and with what numbers.
	 *
	 *	brk() is called by libc's sbrk() on behalf of malloc, and a
	 *	refused brk whose caller does not notice is the worst kind of
	 *	bug in this area: the program believes it owns memory the
	 *	kernel never granted, and it dies later, somewhere else, on a
	 *	fault that names a page rather than a decision.  A silent
	 *	refusal here cost a day of that.  Six lines of output is the
	 *	cheap end of that trade.  Bounded to the first eight, because
	 *	RLIMIT_DATA is a limit a program is allowed to reach and a
	 *	loop of failing mallocs must not fill the console.
	 */
	if (n < (unsigned)USRTEXT) {
		if (brksaid++ < 8)
			printf("brk %x refused: below USRTEXT %x\n",
			    n, USRTEXT);
		u.u_error = EINVAL;
		return;
	}
	if (n > (unsigned)USRSTACK) {
		if (brksaid++ < 8)
			printf("brk %x refused: above USRSTACK %x\n",
			    n, USRSTACK);
		u.u_error = ENOMEM;
		return;
	}
	/*
	 * The saved user stack pointer.  Zero would mean the trap frame was
	 * never captured, which would make this comparison meaningless; the
	 * USRSTACK check above has already bounded the request in that case.
	 */
	sp = (unsigned)u.u_pcb.pcb_esp;
	if (sp != 0 && n > sp - BRKGUARD) {
		if (brksaid++ < 8)
			printf("brk %x refused: within %d of the stack pointer %x\n",
			    n, BRKGUARD, sp);
		u.u_error = ENOMEM;
		return;
	}
	/*
	 *	RLIMIT_DATA, 4.3BSD's test and the reason it exists.
	 *
	 *	Upstream compares the DATA SEGMENT's size against the limit:
	 *
	 *		ctob(ds + d) > u.u_rlimit[RLIMIT_DATA].rlim_cur
	 *
	 *	with ds the old size in clicks and d the growth, so a program
	 *	is refused a break that would make its data larger than the
	 *	limit -- and the refusal is ENOMEM, which is what malloc
	 *	reports as "out of memory" rather than as a bug.
	 *
	 *	The same comparison in addresses: the data ends at `n', and
	 *	the data begins after the text, at USRTEXT + ctob(u_tsize).
	 *	Without this test the limit was advisory -- setrlimit stored
	 *	it, getrlimit read it back, and a program went on growing to
	 *	the edge of the window regardless.  That is the shape of a
	 *	promise that means nothing.
	 */
	if (n > (unsigned)USRTEXT + ctob(u.u_tsize) +
	    (unsigned)u.u_rlimit[RLIMIT_DATA].rlim_cur) {
		if (brksaid++ < 8)
			printf("brk %x refused: RLIMIT_DATA %d from USRTEXT+text %x\n",
			    n, u.u_rlimit[RLIMIT_DATA].rlim_cur,
			    (unsigned)USRTEXT + ctob(u.u_tsize));
		u.u_error = ENOMEM;
		return;
	}
	/*
	 *	u_dsize IS THE DATA SEGMENT, and the text is not part of it.
	 *
	 *	exec sets it that way -- vgetvm(btoc(a_text),
	 *	btoc(a_data + a_bss), ssize) -- and 4.3BSD's obreak() agrees:
	 *
	 *		n = btoc(nsiz) - ctos(u_tsize) * stoc(1)
	 *
	 *	which subtracts the text size.  This line used to subtract
	 *	only USRTEXT, so after any brk() the number meant text+data
	 *	while after exec it meant data -- two meanings in one field.
	 *
	 *	What read it: core() dumps ctob(u_dsize) bytes starting
	 *	after the text, so it over-dumped by the text size and ran
	 *	into the stack region; swpexpand() was asked to reserve
	 *	text+data as the data; and trap.c's heap/stack boundary was
	 *	right only for this function's wrong value and wrong after
	 *	exec.  All three now mean data, and only data.
	 */
	{
		register unsigned oldend, newd;

		oldend = (unsigned)USRTEXT + ctob(u.u_tsize) +
		    ctob(u.u_dsize);

		newd = btoc(n) - btoc((unsigned)USRTEXT) - u.u_tsize;
		u.u_dsize = ((int)newd < 0) ? 0 : newd;

		/*
		 *	And a SHRINK gives the pages back, which 4.3BSD does
		 *	with `expand(negative, 0)' at the end of obreak().
		 *	This port demands pages lazily inside the window and
		 *	had nothing to undo it, so a program that shrank its
		 *	heap kept the memory for as long as it lived -- and
		 *	sh's stakchk() shrinks by 512 bytes whenever its
		 *	arena has slack, so it does this constantly.
		 *
		 *	The floor is the end of the text: below the data
		 *	nothing belongs to the break.
		 */
		if (n < oldend) {
			extern int pmap_brkfree();
			register unsigned floor;

			floor = (unsigned)USRTEXT + ctob(u.u_tsize);
			if (n < floor)
				n = floor;
			if (n < oldend)
				(void) pmap_brkfree(u.u_procp->p_ndx, n,
				    oldend);
		}
	}
	u.u_r.r_val1 = 0;
}
#else /* vax, tahoe -- 4.3BSD's obreak, verbatim */

obreak()
{
	struct a {
		char	*nsiz;
	};
	register size_t n, d, ds;

	/*
	 * set n to new data size
	 */
	n = btoc(((struct a *)u.u_ap)->nsiz) - ctos(u.u_tsize) * stoc(1);
	if (n < 0)
		n = 0;
	/*
	 * since we can't pass a -ve argument for the difference to chksize,
	 * if d is negative, make ds equal to the final value and clear d.
	 * keep the real difference in n for later use in expand.
	 */
	ds = u.u_dsize;
	if ((n = d = clrnd(n - u.u_dsize)) < 0) {
		ds += d;
		d = 0;
	}
	if (ctob(ds + d) > u.u_rlimit[RLIMIT_DATA].rlim_cur) {
		u.u_error = ENOMEM;
		return;
	}
	if (chksize((u_int)u.u_tsize, (u_int)ds, (u_int)d, (u_int)u.u_ssize))
		return;
	if (swpexpand(ds + d, u.u_ssize, &u.u_dmap, &u.u_smap) == 0)
		return;
	expand((int)n, 0);
}
#endif /* i386 */


/*
 * grow() -- 4.3BSD's, verbatim, for the machines whose trap code calls it.
 *
 *	This one is NOT machine-independent, and Tahoe is what shows it:
 *	grow() adds SINCR to the stack length, and SINCR is 4 on a VAX and 2
 *	on a Tahoe (vax/machparam.h, tahoe/machparam.h).  Berkeley kept the
 *	function shared and the constant per machine.  So it gets the guard
 *	its callers use, and this machine compiles none of it -- trap.c tests
 *	RLIMIT_STACK directly instead.
 *
 *	The port dropped grow() because it replaced the machinery around it,
 *	which was this port's choice and not a property of the machine; but
 *	Berkeley's own vax/trap.c and vax/machdep.c still call it.
 */
#if defined(vax) || defined(tahoe)

grow(sp)
	unsigned sp;
{
	register int si;

	if (sp >= USRSTACK-ctob(u.u_ssize))
		return (0);
	si = clrnd(btoc((USRSTACK-sp)) - u.u_ssize + SINCR);
	if (ctob(si) > u.u_rlimit[RLIMIT_STACK].rlim_cur)
		return (0);
	if (chksize((u_int)u.u_tsize, (u_int)u.u_dsize, (u_int)0,
	    (u_int)u.u_ssize+si))
		return (0);
	if (swpexpand(u.u_dsize, u.u_ssize+si, &u.u_dmap, &u.u_smap)==0)
		return (0);
	
	expand(si, 1);
	return (1);
}
#endif /* vax, tahoe */

