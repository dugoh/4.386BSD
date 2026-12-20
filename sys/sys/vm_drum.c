/*
 * vm_drum.c -- 4.3BSD's text, and this machine's.
 *
 *	usr/src is one source tree for two machines, so a file they need
 *	differently holds BOTH, and the machine chooses.  That is not an
 *	invention: 4.3BSD does it in this very directory -- subr_xxx.c wraps
 *	its whole body in `#if !defined(vax) && !defined(tahoe)'.
 *
 *	The #else branch is the release's file VERBATIM, so a VAX build
 *	compiles exactly what Berkeley shipped.  Measured for vm_mem.c: the
 *	object is byte-identical to compiling the release's file on its own
 *	(ROADMAP 3.8).
 *
 *	The #if branch is this port's, unchanged from what the i386 kernel
 *	compiled before this file grew a second half -- which is why the
 *	i386 build is unaffected by the change.
 */

#if defined(i386)

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_drum.c	7.2 (Berkeley) 7/11/87
 */

/*
 * TEMPORARY MINIATURE -- vm_drum.c provides vsxalloc(), vsxfree() and
 * swpexpand().
 *
 * 4.3BSD's sys/sys/vm_drum.c is the swapping-to-drum allocator: it finds a
 * contiguous run of drum blocks for a text segment, writes the pages out,
 * and reads them back when the segment is faulted in again.
 *
 * THAT MECHANISM IS ABSENT HERE, and not for lack of a swap device: swdevt
 * names the configured swap partitions, `swapon -a' enables them at boot,
 * and vm_swp.c swaps individual PAGES out through a block bitmap.  What
 * 4.3BSD uses the drum
 * for -- a contiguous run of blocks for a whole TEXT SEGMENT, plus the
 * segment's page-table image -- is what this port does not need: text is
 * file-backed and sharing it means the inode, not the drum, so a text
 * segment is reclaimed by dropping its pages and re-reading them from the
 * file on the next touch (see pmap_textevict / PM_FOD).  Data pages do go to
 * swap, but one page at a time, by swapalloc(), not by segment.
 *
 * So there is no segment-sized allocation from the swap area because nothing
 * asks for one, and the segment page-table image is never written because
 * each slot owns its page table.  vsswap() -- upstream's writer -- used to
 * sit here with a body that returned 0; it had exactly one caller, in the
 * XWRIT branch of xccdec(), and that branch was removed because it reached
 * it through a mis-bound swap() call (HISTORY, and VMWRAPPLAN.md M1).
 *
 * What is left is real: vsxalloc() gates xalloc() (a NULL there kills the
 * process), vsxfree() is called from xuntext(), and swpexpand() is where
 * swap-space reservation will live when it is made real.  This file is still
 * marked a miniature because none of those three does the drum work the file
 * is named for -- but "no swap device" is no longer the reason, and the old
 * comment that said so was wrong.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "vm.h"

vsxalloc(xp)
	struct text *xp;
{

	/*
	 *	Upstream reserves a segment of the drum for the text, so that
	 *	the segment can be written out when no process is running it.
	 *	Text here is never written out: it is backed by its inode, and
	 *	pmap_textmap() reads a page back from the file on demand.  So
	 *	there is no drum space to reserve and the operation succeeds
	 *	vacuously.
	 *
	 *	NON-ZERO MEANS SUCCESS, and that is not a detail: xalloc()
	 *	treats zero as "no swap space" and KILLS the process --
	 *
	 *		if (vsxalloc(xp) == NULL) {
	 *			swkill(u.u_procp, "xalloc: no swap space");
	 *
	 *	-- so returning 0 here would have made the first caller of
	 *	xalloc() die for a condition that is not a failure at all.
	 *	xalloc() IS called now (exec, and the self-test), so returning 0
	 *	would kill a process on every exec.
	 */
	(void)xp;
	return (1);
}

/*
 * vsxfree -- release the drum blocks a text segment occupied.
 *
 * Nothing was allocated (vsxalloc reserves no drum space), so there is
 * nothing to release -- this is the absence of the operation, not a stub of
 * it.  In 4.3BSD this returns the blocks to the drum map by chaining them
 * onto the free list; with no segment-sized drum allocation there is no map.
 * xuntext() calls it on every text release, and the correct answer there is
 * "nothing to do".
 */
vsxfree(xp, ts)
	struct text *xp;
	long ts;
{

	xp = xp;
	ts = ts;
}

/*
 * swptest -- does swap reservation refuse overcommit and allow what fits?
 *
 *	The bug this covers is not that reservation was wrong; it is that
 *	reservation did not exist.  swpexpand() returned 1 unconditionally, so
 *	fork()'s "no room" branch was unreachable and a failed fork could only
 *	have been reported as success.  A test that only checks the success
 *	path would pass against that dead code, so this drives all three:
 *
 *	  - a request past the area is REFUSED, and u.u_error is ENOMEM;
 *	  - a request that fits is allowed;
 *	  - the budget is restored afterwards, so the test leaks nothing and
 *	    a second run of the same test behaves the same.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when it cannot run (no
 *	swap area, so there is no budget to exhaust).
 */
int
swptest()
{
	extern int swapreserve(), swapunreserve();
	extern int swapcommitted, swaptotal;
	struct dmap d, sm;
	int before, ok;

	if (swaptotal <= 0) {
		DT("        swptest: no swap area\n");
		return (-1);
	}
	ok = 1;
	before = swapcommitted;

	/*
	 *	ASK FOR MORE THAN THE WHOLE AREA.  Nothing this machine could
	 *	hold is that big, so it must be refused -- and the refusal must
	 *	take the form fork() relies on: a 0 return and u.u_error set.
	 */
	d = zdmap;
	sm = zdmap;
	u.u_error = 0;
	if (swpexpand((long)swaptotal + 1, 0L, &d, &sm) != 0)
		ok = 0;			/* must refuse */
	if (u.u_error != ENOMEM)
		ok = 0;			/* and say why, as fork() checks */
	if (swapcommitted != before)
		ok = 0;			/* a refusal must commit nothing */

	/*
	 *	THE CONTROL: a small request, inside the area, must be allowed
	 *	and must move the budget by exactly what was asked.  Without
	 *	this, a function that refused everything would pass.
	 */
	d = zdmap;
	sm = zdmap;
	u.u_error = 0;
	if (swpexpand(4L, 4L, &d, &sm) != 1)
		ok = 0;			/* 8 pages must fit */
	if (swapcommitted != before + 8)
		ok = 0;
	if (d.dm_alloc != 4 || sm.dm_alloc != 4)
		ok = 0;			/* the dmaps record the split */

	/* Put it back, so the test is repeatable and leaks nothing. */
	swapunreserve(8);
	if (swapcommitted != before)
		ok = 0;
	u.u_error = 0;
	return (ok);
}

/*
 * swpexpand -- reserve swap for a process's data and stack.
 *
 *	4.3BSD's signature, and 4.3BSD's job: make sure the swap area can hold
 *	this process before it is allowed to run, so that swapout() later can
 *	always find somewhere to put it.  Upstream keeps two per-segment maps
 *	(u_dmap/u_smap) and expands each against the drum; this port keeps one
 *	global budget (swapreserve) because its swap area is a flat bitmap and
 *	no segment needs contiguous space.
 *
 *	IT HAD BEEN THREE PARAMETERS AND FOUR ARGUMENTS, and the mismatch is
 *	why this was a no-op.  The call in fork() passes the data size, the
 *	stack size and the two dmaps:
 *
 *	    swpexpand(u.u_dsize, u.u_ssize, &u.u_cdmap, &u.u_csmap);
 *
 *	while the function was declared `swpexpand(size, dmp, smp)'.  K&R
 *	accepted it, so `dmp' received the stack SIZE where a dmap pointer was
 *	expected, `smp' received the first dmap where a struct map was
 *	expected, and the second dmap fell off the end.  Nothing dereferenced
 *	them, so it did not crash -- it just did nothing, and the "no room to
 *	fork" test in fork() could never be true.
 *
 *	The two dmaps are kept and updated because they are what ps(1) reads
 *	(dm_size/dm_alloc) and what a future faithful port of the drum would
 *	build on.  The RESERVATION itself is the global budget.
 *
 *	Returns 1 when the process fits (reserving the difference from what it
 *	already held), or 0 after setting u.u_error to ENOMEM, which is what
 *	upstream does and what fork() checks.
 */
int
swpexpand(ds, ss, dmp, smp)
	long ds, ss;
	struct dmap *dmp;
	struct dmap *smp;
{
	extern int swapreserve(), swapunreserve(), swapcommit();
	long need, held, delta, stack;

	/*
	 *	THE ARGUMENTS ARE IN CLICKS, NOT BYTES -- u_dsize and u_ssize are
	 *	segment sizes in pages, which is how 4.3BSD's own swpexpand()
	 *	receives them, and the trap handler converts them with ctob()
	 *	when it needs an address.  So the sum is already the page count
	 *	the budget wants; wrapping it in btoc() would divide by NBPG a
	 *	second time and reserve a 4096th of what the process needs.
	 *
	 *	THE STACK COMPONENT IS BOUNDED, and that is the difference
	 *	between a reservation that works and one that makes the machine
	 *	unusable.  This port does not grow a stack segment: exec sizes
	 *	it to the whole remaining window (USRSTACK less the break), so
	 *	u_ssize arrives here as roughly 2000 pages for every program on
	 *	the machine.  Reserving that against a 4064-page swap area let
	 *	the FIRST program reserve half of swap and the second one fail
	 *	to exec at all -- measured: `ring 3: user program exited 1`
	 *	from init, then no shell, then every boot stage that needs one
	 *	failed.
	 *
	 *	Upstream reserves the stack as it GROWS (vsexpand from the fault
	 *	path), so it never promises the whole address space up front.
	 *	This port has no stack-growth accounting, so the honest
	 *	equivalent is to reserve the initial stack a program can touch
	 *	without a fault (DFLSSIZ) and treat growth beyond it as the
	 *	demand-fault case the pager already handles.  That is a
	 *	simplification and it is recorded as one: a process that grows
	 *	a deep stack is not covered by its reservation, only by the
	 *	page allocator and the pressure paths.
	 */
	need = (long)swapcommit(ds, ss);

	/*
	 *	What this process already holds, from the dmaps.  A repeat call
	 *	(an exec after a fork, or a fork that grows a segment) differs
	 *	only by the delta, so the machine is not asked to reserve the
	 *	whole thing twice.
	 */
	held = 0;
	if (dmp != (struct dmap *)0)
		held += (long)dmp->dm_alloc;
	if (smp != (struct dmap *)0)
		held += (long)smp->dm_alloc;

	delta = need - held;
	if (delta > 0 && !swapreserve((int)delta)) {
		u.u_error = ENOMEM;
		return (0);
	}
	if (delta < 0)
		swapunreserve((int)(-delta));

	/*
	 *	Record the new figures in the dmaps, split the way upstream
	 *	splits them so ps(1) shows the two segments.  A NULL dmap is
	 *	allowed: the boot self-test calls this with one map.
	 */
	if (dmp != (struct dmap *)0) {
		dmp->dm_size = (swblk_t)ds;
		dmp->dm_alloc = (swblk_t)ds;
	}
	if (smp != (struct dmap *)0) {
		stack = ss;
		if (stack > (long)btoc(DFLSSIZ))
			stack = (long)btoc(DFLSSIZ);
		smp->dm_size = (swblk_t)stack;
		smp->dm_alloc = (swblk_t)stack;
	}
	return (1);
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_drum.c	7.2 (Berkeley) 7/11/87
 */

#include "../machine/pte.h"

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "buf.h"
#include "text.h"
#include "map.h"
#include "vm.h"
#include "cmap.h"
#include "kernel.h"

/*
 * Expand the swap area for both the data and stack segments.
 * If space is not available for both, retract and return 0.
 */
swpexpand(ds, ss, dmp, smp)
	size_t ds, ss;
	register struct dmap *dmp, *smp;
{
	register struct dmap *tmp;
	register int ts;
	size_t ods;

	/*
	 * If dmap isn't growing, do smap first.
	 * This avoids anomalies if smap will try to grow and
	 * fail, which otherwise would shrink ds without expanding
	 * ss, a rather curious side effect!
	 */
	if (dmp->dm_alloc > ds) {
		tmp = dmp; ts = ds;
		dmp = smp; ds = ss;
		smp = tmp; ss = ts;
	}
	ods = dmp->dm_size;
	if (vsexpand(ds, dmp, 0) == 0)
		goto bad;
	if (vsexpand(ss, smp, 0) == 0) {
		(void) vsexpand(ods, dmp, 1);
		goto bad;
	}
	return (1);

bad:
	u.u_error = ENOMEM;
	return (0);
}

/*
 * Expand or contract the virtual swap segment mapped
 * by the argument diskmap so as to just allow the given size.
 *
 * FOR NOW CANT RELEASE UNLESS SHRINKING TO ZERO, SINCE PAGEOUTS MAY
 * BE IN PROGRESS... TYPICALLY NEVER SHRINK ANYWAYS, SO DOESNT MATTER MUCH
 */
vsexpand(vssize, dmp, canshrink)
	register size_t vssize;
	register struct dmap *dmp;
{
	register long blk = dmmin;
	register int vsbase = 0;
	register swblk_t *ip = dmp->dm_map;
	size_t oldsize = dmp->dm_size;
	size_t oldalloc = dmp->dm_alloc;

	vssize = ctod(vssize);
	while (vsbase < oldalloc || vsbase < vssize) {
		if (ip - dmp->dm_map >= NDMAP)
			panic("vmdrum NDMAP");
		if (vsbase >= oldalloc) {
			*ip = rmalloc(swapmap, blk);
			if (*ip == 0) {
				dmp->dm_size = vsbase;
				if (vsexpand(dtoc(oldsize), dmp, 1) == 0)
					panic("vsexpand");
				return (0);
			}
			dmp->dm_alloc += blk;
		} else if (vssize == 0 ||
		    vsbase >= vssize && canshrink) {
			rmfree(swapmap, blk, *ip);
			*ip = 0;
			dmp->dm_alloc -= blk;
		}
		vsbase += blk;
		if (blk < dmmax)
			blk *= 2;
		ip++;
	}
	dmp->dm_size = vssize;
	return (1);
}

/*
 * Allocate swap space for a text segment,
 * in chunks of at most dmtext pages.
 */
vsxalloc(xp)
	struct text *xp;
{
	register long blk;
	register swblk_t *dp;
	swblk_t vsbase;

	if (ctod(xp->x_size) > NXDAD * dmtext)
		return (0);
	dp = xp->x_daddr;
	for (vsbase = 0; vsbase < ctod(xp->x_size); vsbase += dmtext) {
		blk = ctod(xp->x_size) - vsbase;
		if (blk > dmtext)
			blk = dmtext;
		if ((*dp++ = rmalloc(swapmap, blk)) == 0) {
			vsxfree(xp, vsbase);
			return (0);
		}
	}
	if (xp->x_flag & XPAGI) {
		xp->x_ptdaddr =
		    rmalloc(swapmap, (long)ctod(clrnd(ctopt(xp->x_size))));
		if (xp->x_ptdaddr == 0) {
			vsxfree(xp, (long)xp->x_size);
			return (0);
		}
	}
	return (1);
}

/*
 * Free the swap space of a text segment which
 * has been allocated ts pages.
 */
vsxfree(xp, ts)
	struct text *xp;
	long ts;
{
	register long blk;
	register swblk_t *dp;
	swblk_t vsbase;

	ts = ctod(ts);
	dp = xp->x_daddr;
	for (vsbase = 0; vsbase < ts; vsbase += dmtext) {
		blk = ts - vsbase;
		if (blk > dmtext)
			blk = dmtext;
		rmfree(swapmap, blk, *dp);
		*dp++ = 0;
	}
	if ((xp->x_flag&XPAGI) && xp->x_ptdaddr) {
		rmfree(swapmap, (long)ctod(clrnd(ctopt(xp->x_size))),
		    xp->x_ptdaddr);
		xp->x_ptdaddr = 0;
	}
}

/*
 * Swap a segment of virtual memory to disk,
 * by locating the contiguous dirty pte's
 * and calling vschunk with each chunk.
 * We ignore swap errors here because swap()
 * will panic on an error when writing to disk.
 */
vsswap(p, pte, type, vsbase, vscount, dmp)
	struct proc *p;
	register struct pte *pte;
	int type;
	register int vsbase, vscount;
	struct dmap *dmp;
{
	register int size = 0;
	register struct cmap *c;

	if (vscount % CLSIZE)
		panic("vsswap");
	for (;;) {
		if (vscount == 0 || pte->pg_fod || pte->pg_pfnum == 0 ||
		    !dirtycl(pte)) {
			if (size) {
				vschunk(p, vsbase, size, type, dmp);
				vsbase += size;
				size = 0;
			}
			if (vscount == 0)
				return;
			vsbase += CLSIZE;
			if (pte->pg_fod == 0 && pte->pg_pfnum)
				if (type == CTEXT)
					p->p_textp->x_rssize -= vmemfree(pte, CLSIZE);
				else
					p->p_rssize -= vmemfree(pte, CLSIZE);
		} else {
			size += CLSIZE;
			c = &cmap[pgtocm(pte->pg_pfnum)];
			MLOCK(c);
			MUNLOCK(c);
		}
		vscount -= CLSIZE;
		if (type == CSTACK)
			pte -= CLSIZE;
		else
			pte += CLSIZE;
	}
}

vschunk(p, base, size, type, dmp)
	register struct proc *p;
	register int base, size;
	int type;
	struct dmap *dmp;
{
	register struct pte *pte;
	struct dblock db;
	unsigned v;

	base = ctod(base);
	size = ctod(size);
	if (type == CTEXT) {
		while (size > 0) {
			db.db_size = dmtext - base % dmtext;
			if (db.db_size > size)
				db.db_size = size;
			(void)swap(p,
			    p->p_textp->x_daddr[base/dmtext] + base%dmtext,
			    ptob(tptov(p, dtoc(base))), (int)dtob(db.db_size),
			    B_WRITE, 0, swapdev, 0);
			pte = tptopte(p, dtoc(base));
			p->p_textp->x_rssize -=
			    vmemfree(pte, (int)dtoc(db.db_size));
			base += db.db_size;
			size -= db.db_size;
		}
		return;
	}
	do {
		vstodb(base, size, dmp, &db, type == CSTACK);
		v = type==CSTACK ?
		    sptov(p, dtoc(base+db.db_size)-1) :
		    dptov(p, dtoc(base));
		(void)swap(p, db.db_base, ptob(v), (int)dtob(db.db_size),
		    B_WRITE, 0, swapdev, 0);
		pte = type==CSTACK ?
		    sptopte(p, dtoc(base+db.db_size)-1) :
		    dptopte(p, dtoc(base));
		p->p_rssize -= vmemfree(pte, (int)dtoc(db.db_size));
		base += db.db_size;
		size -= db.db_size;
	} while (size != 0);
}

/*
 * Given a base/size pair in virtual swap area,
 * return a physical base/size pair which is the
 * (largest) initial, physically contiguous block.
 */
vstodb(vsbase, vssize, dmp, dbp, rev)
	register int vsbase, vssize;
	struct dmap *dmp;
	register struct dblock *dbp;
{
	register int blk = dmmin;
	register swblk_t *ip = dmp->dm_map;

	if (vsbase < 0 || vssize < 0 || vsbase + vssize > dmp->dm_size)
		panic("vstodb");
	while (vsbase >= blk) {
		vsbase -= blk;
		if (blk < dmmax)
			blk *= 2;
		ip++;
	}
	if (*ip + blk > nswap)
		panic("vstodb *ip");
	dbp->db_size = imin(vssize, blk - vsbase);
	dbp->db_base = *ip + (rev ? blk - (vsbase + dbp->db_size) : vsbase);
}

/*
 * Convert a virtual page number 
 * to its corresponding disk block number.
 * Used in pagein/pageout to initiate single page transfers.
 */
swblk_t
vtod(p, v, dmap, smap)
	register struct proc *p;
	unsigned v;
	struct dmap *dmap, *smap;
{
	struct dblock db;
	int tp;

	if (isatsv(p, v)) {
		tp = ctod(vtotp(p, v));
		return (p->p_textp->x_daddr[tp/dmtext] + tp%dmtext);
	}
	if (isassv(p, v))
		vstodb(ctod(vtosp(p, v)), ctod(1), smap, &db, 1);
	else
		vstodb(ctod(vtodp(p, v)), ctod(1), dmap, &db, 0);
	return (db.db_base);
}

#endif /* i386 */
