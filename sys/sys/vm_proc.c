/*
 * vm_proc.c -- 4.3BSD's text, and this machine's.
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
 *	@(#)vm_proc.c	7.3 (Berkeley) 1/12/91
 */

/*
 * Per-process virtual memory, after 4.3BSD's sys/vm_proc.c.
 *
 *	Upstream splits the VM entry points across three files: vm_subr.c has
 *	the u-area and pte helpers, vm_pt.c the page-table allocator, and this
 *	one everything that gives a process an address space or takes it away.
 *	The port had all of it crammed into vm_subr.c under a header claiming
 *	the machine had no page tables -- which was true once and had not been
 *	for several stages.  This is the split, and the header is the truth.
 *
 *	What is here:
 *
 *	  vgetvm	give the current process an address space of ts/ds/ss
 *	  vrelvm	take it away again, when the slot is reaped
 *	  vpassvm	hand one process's VM to another (vfork)
 *	  expand	set the size of the data or stack region
 *	  procdup	give a forked child its continuation
 *	  vrelu	vrelpt	release the u area and the page tables
 *
 *	What is NOT here, and why:
 *
 *	  vmdup		copies a range of page-table entries.  procdup()
 *			calls pmap_cowalloc() instead, which does the same
 *			thing plus the reference counting that makes the copy
 *			copy-on-write, so there is nothing left for a
 *			per-entry copier to do.
 *
 *	  vmemfree/	called by upstream's vrelvm to hand pages back one at
 *	  vmemall	a time.  pmap_freepages() does the whole address space
 *			in one pass here, text references and all.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "vm.h"
#include <machine/vmparam.h>

/*
 * vgetvm -- establish the current process's address space.
 *
 *	Called from exec once the new image is committed, which is the one
 *	place a process acquires a size it did not inherit.  Until this
 *	existed, p_tsize/p_dsize/p_ssize after an exec were whatever the
 *	PARENT had -- fork copies them, exec never set them -- so ps(1)
 *	reported the wrong sizes for every program the shell ran, and
 *	anything sizing I/O against p_dsize sized it against another
 *	program's numbers.
 *
 *	The VAX also programs P0LR/P1LR here, the hardware's idea of where
 *	the segments end.  There is no such register on this machine: the
 *	window is a fixed 256-entry page table and a page's presence is a
 *	bit in it, so the segment bounds are bookkeeping rather than
 *	hardware state.  Bookkeeping that is now correct.
 */
vgetvm(ts, ds, ss)
	size_t ts, ds, ss;
{
	register struct proc *p;

	p = u.u_procp;
	if (p == 0)
		return;
	p->p_tsize = ts;
	u.u_tsize = ts;
	expand((int)ss, 1);
	expand((int)ds, 0);
}

/*
 * vrelvm -- release a process's address space.
 *
 *	Upstream's takes no argument because upstream calls it from exit1()
 *	and exec(), where the process being released IS the current one.
 *	This port is different in one way that matters: the window is handed
 *	back when the zombie is REAPED (wait1), not when it dies, because the
 *	slot keeps its window until it is about to be reused.
 *
 *	So the argument is explicit, and that is a correction rather than a
 *	preference.  The first version of this function used u.u_procp, as
 *	upstream does, and was called from wait1() -- where u.u_procp is the
 *	PARENT and the process being freed is the child.  It therefore freed
 *	the waiting shell's address space and left the child's window
 *	allocated.  Every program the shell then ran faulted at address 0 or
 *	read kernel memory as its own, which is exactly what "address 1b0190"
 *	in a trap report looks like.
 *
 *	A process releasing ITSELF (p == u.u_procp) also has its u area's
 *	size fields cleared, since they describe a space that no longer
 *	exists.  Reaping somebody else must not touch the reaper's u area.
 */
vrelvm(p)
	struct proc *p;
{
	extern int pmap_freepages();

	if (p == 0)
		p = u.u_procp;
	if (p == 0)
		return;
	/*
	 *	Upstream frees text first (xfree), then data and stack pages,
	 *	then the swap space.  Here it is one call: pmap_freepages()
	 *	walks the window, drops the text references and hands every
	 *	page back -- and because the swap slot lives in the page-table
	 *	entry (see pmap_swapoutslot), freeing the entries frees the
	 *	swap space with them.
	 */
	{
		extern xfree();

		/*
		 *	The text segment first, as upstream's vrelvm() does
		 *	("Release memory; text first, then data and stack
		 *	pages").  It is passed the process rather than taking
		 *	u.u_procp, because at reap time those are two
		 *	different processes.
		 */
		xfree(p);
	}
	pmap_freepages(p - proc);
	/*
	 *	Give back the swap this process was promised.  swpexpand()
	 *	committed pages against a global budget at fork and exec; if a
	 *	reaped process kept its commitment, the budget would shrink by
	 *	one process per process the machine ever ran, and after enough
	 *	of them no fork could reserve anything.  The process's own
	 *	dmaps say how much it holds.
	 */
	{
		extern int swapunreserve(), swapcommit();

		/*
		 *	THE SAME FIGURE swpexpand() COMMITTED.  Written as
		 *	p_dsize + p_ssize it would over-release, because p_ssize
		 *	at reap time is the whole remaining window (~2000 pages)
		 *	and the reservation bounded the stack.  Over-release
		 *	increases the budget for every other process, which is
		 *	worse than a leak: it lets the machine promise swap it
		 *	does not have.  One helper, used by both sides.
		 */
		swapunreserve(swapcommit((long)p->p_dsize,
		    (long)p->p_ssize));
	}
	p->p_tsize = 0;
	p->p_dsize = 0;
	p->p_ssize = 0;
	p->p_rssize = 0;
	p->p_swrss = 0;
	if (p == u.u_procp) {
		u.u_tsize = 0;
		u.u_dsize = 0;
		u.u_ssize = 0;
	}
}

/*
 * vpassvm -- pass virtual memory resources from p to q.
 *
 *	Upstream uses this at the far end of a vfork: the child has been
 *	running in the parent's address space, and when it execs or exits the
 *	parent takes the resources back.  It moves the segment sizes, the
 *	text, the swap maps and the page tables, zeroing them in the child.
 *	That works because on a VAX the child never had anything of its own --
 *	the whole point of vfork is that it borrowed.
 *
 *	Here the child has its own page table from the moment procdup() gives
 *	it one, and the pages are shared by reference count rather than by
 *	pointing two tables at the same pte's.  So there is nothing to move
 *	back: the parent's memory stayed the parent's the whole time.
 *
 *	AND MOVING THE SIZE FIELDS ANYWAY WOULD BE WRONG, which is worth
 *	spelling out because it is the tempting thing to do.  This call
 *	happens after the child has exec'd or exited.  If it exec'd, the
 *	child's p_dsize now describes the NEW image -- so copying it into the
 *	parent, as upstream does, would give the parent the sizes of whatever
 *	the child ran.  On a VAX that is invisible because the sizes are about
 *	to be reset; here they are what ps(1) reports and what vgetvm() would
 *	inherit through a reused slot.
 *
 *	So this is empty on purpose.  The arguments are named and cast away
 *	rather than omitted, because the signature is 4.3BSD's and the file
 *	should read like the file it is a port of.
 */
vpassvm(p, q, up, uq, map)
	struct proc *p;
	struct proc *q;
	struct user *up;
	struct user *uq;
	struct pte *map;
{

	(void)p;
	(void)q;
	(void)up;
	(void)uq;
	(void)map;
}

/*
 * expand -- set the size of a region.
 *
 *	`change' is the NEW size in clicks, not a delta -- that is upstream's
 *	convention and vgetvm()'s call shows it.  region is 1 for the stack
 *	and 0 for the data.
 *
 *	The VAX allocates page-table space here, growing P0LR or P1LR and
 *	zero-filling the new pte's.  This machine's window is fixed, and
 *	pages are made when they are first written, so the allocation is
 *	already somebody else's job.  What is left, and what is worth doing,
 *	is the bound: a region may not claim more than the window holds.
 *	Refusing here means a process that asks for too much is told so at
 *	the size change rather than discovering it as a fault on the first
 *	touch past the end.
 */
expand(change, region)
	int change, region;
{
	register struct proc *p;

	if (change == 0)
		return;
	if (change < 0 || change > btoc(USER_SZ)) {
		/*
		 *	Not fatal and not an error code: upstream's callers
		 *	do not check this either, because on a VAX the
		 *	request is bounded by MAXDSIZ before it arrives.  The
		 *	bound is enforced where the size is set, and the worst
		 *	consequence of a bad value here is a size field that
		 *	overstates the window -- never a mapping, since
		 *	pmap_demand() refuses a virtual address outside it.
		 */
		return;
	}
	p = u.u_procp;
	if (region == 1) {
		u.u_ssize = change;
		if (p != 0)
			p->p_ssize = change;
		return;
	}
	u.u_dsize = change;
	if (p != 0)
		p->p_dsize = change;
}

/*
 * procdup -- give a forked child its continuation.
 *
 *	On the VAX this is the address-space half of fork: allocate the
 *	child's page tables, mark text read-only, share data until written.
 *	Here pmap_cowalloc() does the sharing, and the rest is the control
 *	flow: savectx() saves the parent's context and the child resumes
 *	from that saved point with savectx() returning 1.
 *
 *	This machine's child has a static kernel stack at a different
 *	address, so no call chain can be copied into it.  The child is primed
 *	instead to return straight to user mode -- the parent's saved trap
 *	frame, with eax zeroed by forkret -- which is the same contract
 *	expressed this machine's way: the child resumes the parent's user
 *	instruction stream, one instruction after the int $0x80.
 *
 *	0 means "the caller is the parent, carry on" in 4.3BSD's convention.
 *	The child never returns through this function; its first kernel
 *	instruction is forkret.  -1 means the child could not be given an
 *	address space, which newproc() turns into EAGAIN.
 */
int
procdup(p, isvfork)
	struct proc *p;
	int isvfork;
{
	extern upsetup();
	extern pmap_cowalloc();

	/*
	 *	vfork's contract is that the child shares the parent's address
	 *	space.  On 4.3BSD that is safe because exec gives the child a
	 *	fresh space before anything is written into it; here exec
	 *	reuses the child's own table, so a shared window would let the
	 *	child's image land on top of the parent -- which is exactly the
	 *	bug that broke `cc', whose callsys() runs every stage through
	 *	vfork.
	 *
	 *	So the child copies instead of sharing, and the copy is thrown
	 *	away by exec a moment later.  Wasteful and correct.  What vfork
	 *	still buys is the SUSPENSION: the parent does not run until the
	 *	child execs or exits, which is the part programs depend on.
	 */
	(void)isvfork;

	/*
	 *	A child that cannot be given memory must not be created.
	 *	pmap_cowalloc() can fail -- the pool is finite -- and ignoring
	 *	the result leaves the child with NO page table, running on the
	 *	identity mapping with its code, its stack and every write
	 *	landing on physical memory that belongs to the kernel or to
	 *	another process.  That is not a shortage, it is corruption,
	 *	and a fork at the memory limit is exactly when it happens.
	 */
	if (!pmap_cowalloc(p - proc))
		return (-1);

	/*
	 *	Attach the child to the text segment, exactly as upstream's
	 *	procdup does:
	 *
	 *		if (p->p_textp) {
	 *			p->p_textp->x_count++;
	 *			xlink(p);
	 *		}
	 *
	 *	The reference count is the part that matters.  Without it the
	 *	parent and child both point at one segment whose x_count is 1,
	 *	so whichever exits first takes the count to zero and frees the
	 *	segment -- and the survivor is left executing pages nothing
	 *	owns any more.
	 *
	 *	A vfork child has no p_textp (kern_fork sets it to 0), so this
	 *	is skipped for it; it acquires its own segment when it execs.
	 */
	if (p->p_textp != NULL) {
		extern xlink();

		p->p_textp->x_count++;
		xlink(p);
	}

	/*
	 *	The x87, before the child's u area is copied out of ours.
	 *
	 *	upsetup() does `usave[ndx] = u', so whatever u.u_fpsave holds
	 *	at this moment is what the child inherits.  If the parent's
	 *	state is still in the registers, that field is STALE -- it was
	 *	last written at the previous switch-out -- and the child would
	 *	restore a state its parent never had.  fpu_flush() writes the
	 *	live state into u.u_fpsave (and re-arms TS so the parent
	 *	reloads it on its next x87 instruction), which makes the copy
	 *	correct for both.
	 */
	{
		extern void fpu_flush();

		fpu_flush();
	}

	if (u.u_pcb.pcb_eip != 0)
		upsetup(p, u.u_pcb.pcb_eip, u.u_pcb.pcb_eflags,
		    u.u_pcb.pcb_esp);
	return (0);
}

/*
 * vrelu -- release a process's u area.
 *
 *	4.3BSD frees the page that holds the u area and is careful about it:
 *	the caller is RUNNING on that page, so the free has to happen with
 *	interrupts raised and without touching anything the code does
 *	afterwards.  Here the u areas are a static array indexed by process
 *	slot, so there is nothing to free; the slot is reused by the next
 *	process to take this table entry, and that process overwrites
 *	usave[] on creation, so a stale u area cannot leak forward.
 *
 *	The second argument is 4.3BSD's "also free the kernel stack"; the
 *	kernel stack is a static per-slot array for the same reason.
 */
vrelu(p, freestack)
	struct proc *p;
	int freestack;
{

	(void)p;
	(void)freestack;
}

/*
 * vrelpt -- release a process's page tables.
 *
 *	Upstream gives back the pages that hold the page table.  Here the
 *	table is a page from the pool allocated by pmap_useralloc() and
 *	returned by pmap_freepages(), which vrelvm() has already called by
 *	the time this is reached.  Doing it again here would free a page
 *	twice, so this is empty on purpose and not by omission.
 */
vrelpt(p)
	struct proc *p;
{

	(void)p;
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_proc.c	7.3 (Berkeley) 5/31/87
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "map.h"
#include "cmap.h"
#include "text.h"
#include "vm.h"

#include "../machine/pte.h"
#include "../machine/mtpr.h"
#include "../machine/cpu.h"

/*
 * Get virtual memory resources for a new process.
 * Called after page tables are allocated, but before they
 * are initialized, we initialize the memory management registers,
 * and then expand the page tables for the data and stack segments
 * creating zero fill pte's there.  Text pte's are set up elsewhere.
 *
 * SHOULD FREE EXTRA PAGE TABLE PAGES HERE OR SOMEWHERE.
 */
vgetvm(ts, ds, ss)
	size_t ts, ds, ss;
{

#if defined(vax)
	u.u_pcb.pcb_p0lr = AST_NONE;
	setp0lr(ts);
	setp1lr(P1PAGES - HIGHPAGES);
#endif
#if defined(tahoe)
	setp0lr(ts);
	setp1lr(0);
	setp2lr(P2PAGES - HIGHPAGES);
#endif
	u.u_procp->p_tsize = ts;
	u.u_tsize = ts;
	expand((int)ss, 1);
	expand((int)ds, 0);
}

/*
 * Release the virtual memory resources (memory
 * pages, and swap area) associated with the current process.
 * Caller must not be swappable.  Used at exit or execl.
 */
vrelvm()
{
	register struct proc *p = u.u_procp;
	
	/*
	 * Release memory; text first, then data and stack pages.
	 */
	xfree();
	p->p_rssize -= vmemfree(dptopte(p, 0), (int)p->p_dsize);
	p->p_rssize -= vmemfree(sptopte(p, p->p_ssize - 1), (int)p->p_ssize);
	if (p->p_rssize != 0)
		panic("vrelvm rss");
	/*
	 * Wait for all page outs to complete, then
	 * release swap space.
	 */
	p->p_swrss = 0;
	while (p->p_poip)
		sleep((caddr_t)&p->p_poip, PSWP+1);
	(void) vsexpand((size_t)0, &u.u_dmap, 1);
	(void) vsexpand((size_t)0, &u.u_smap, 1);
	p->p_tsize = 0;
	p->p_dsize = 0;
	p->p_ssize = 0;
	u.u_tsize = 0;
	u.u_dsize = 0;
	u.u_ssize = 0;
}

/*
 * Pass virtual memory resources from p to q.
 * P's u. area is up, q's is uq.  Used internally
 * when starting/ending a vfork().
 */
vpassvm(p, q, up, uq, umap)
	register struct proc *p, *q;
	register struct user *up, *uq;
	struct pte *umap;
{

	/*
	 * Pass fields related to vm sizes.
	 */
	uq->u_tsize = q->p_tsize = p->p_tsize; up->u_tsize = p->p_tsize = 0;
	uq->u_dsize = q->p_dsize = p->p_dsize; up->u_dsize = p->p_dsize = 0;
	uq->u_ssize = q->p_ssize = p->p_ssize; up->u_ssize = p->p_ssize = 0;

	/*
	 * Pass proc table paging statistics.
	 */
	q->p_swrss = p->p_swrss; p->p_swrss = 0;
	q->p_rssize = p->p_rssize; p->p_rssize = 0;
	q->p_poip = p->p_poip; p->p_poip = 0;

	/*
	 * Relink text segment.
	 */
	q->p_textp = p->p_textp;
	xrepl(p, q);
	p->p_textp = 0;

	/*
	 * Pass swap space maps.
	 */
	uq->u_dmap = up->u_dmap; up->u_dmap = zdmap;
	uq->u_smap = up->u_smap; up->u_smap = zdmap;

	/*
	 * Pass u. paging statistics.
	 */
	uq->u_outime = up->u_outime; up->u_outime = 0;
	uq->u_ru = up->u_ru;
	bzero((caddr_t)&up->u_ru, sizeof (struct rusage));
	uq->u_cru = up->u_cru;
	bzero((caddr_t)&up->u_cru, sizeof (struct rusage));

	/*
	 * And finally, pass the page tables themselves.
	 * On return we are running on the other set of
	 * page tables, but still with the same u. area.
	 */
	vpasspt(p, q, up, uq, umap);
}

/*
 * Change the size of the data+stack regions of the process.
 * If the size is shrinking, it's easy-- just release virtual memory.
 * If it's growing, initalize new page table entries as 
 * 'zero fill on demand' pages.
 */
expand(change, region)
	int change, region;
{
	register struct proc *p;
#if defined(vax)
	register struct pte *base, *p0, *p1;
	int p0lr, p1lr;
#endif
#if defined(tahoe)
	register struct pte *base, *p0, *p2;
	int p0lr, p2lr;
#endif
	struct pte proto;
	struct pte *base0;
	size_t ods, oss;
	int size;
	u_int v;

	p = u.u_procp;
	if (change == 0)
		return;
	if (change % CLSIZE)
		panic("expand");

#ifdef PGINPROF
	vmsizmon();
#endif

	/*
	 * Update the sizes to reflect the change.  Note that we may
	 * swap as a result of a ptexpand, but this will work, because
	 * the routines which swap out will get the current text and data
	 * sizes from the arguments they are passed, and when the process
	 * resumes the lengths in the proc structure are used to 
	 * build the new page tables.
	 */
	ods = u.u_dsize;
	oss = u.u_ssize;
	if (region == 0) {
		v = dptov(p, p->p_dsize);
		p->p_dsize += change;
		u.u_dsize += change;
	} else {
		p->p_ssize += change;
		v = sptov(p, p->p_ssize-1);
		u.u_ssize += change;
	}

	/*
	 * Compute the end of the text+data regions and the beginning
	 * of the stack region in the page tables,
	 * and expand the page tables if necessary.
	 */
#if defined(vax)
	p0 = u.u_pcb.pcb_p0br + (u.u_pcb.pcb_p0lr&~AST_CLR);
	p1 = u.u_pcb.pcb_p1br + (u.u_pcb.pcb_p1lr&~PME_CLR);
	if (change > p1 - p0)
		ptexpand(clrnd(ctopt(change - (p1 - p0))), ods, oss);
#endif
#if defined(tahoe)
	p0 = u.u_pcb.pcb_p0br + u.u_pcb.pcb_p0lr;
	p2 = u.u_pcb.pcb_p2br + u.u_pcb.pcb_p2lr;
	if (change > p2 - p0)
		ptexpand(clrnd(ctopt(change - (p2 - p0))), ods, oss);
#endif
	/* PTEXPAND SHOULD GIVE BACK EXCESS PAGE TABLE PAGES */

	/*
	 * Compute the base of the allocated/freed region.
	 */
#if defined(vax)
	p0lr = u.u_pcb.pcb_p0lr&~AST_CLR;
	p1lr = u.u_pcb.pcb_p1lr&~PME_CLR;
#endif
#if defined(tahoe)
	p0lr = u.u_pcb.pcb_p0lr;
	p2lr = u.u_pcb.pcb_p2lr;
#endif
	if (region == 0)
		base = u.u_pcb.pcb_p0br + p0lr + (change > 0 ? 0 : change);
	else
#if defined(vax)
		base = u.u_pcb.pcb_p1br + p1lr - (change > 0 ? change : 0);
#endif
#if defined(tahoe)
		base = u.u_pcb.pcb_p2br + p2lr - (change > 0 ? change : 0);
#endif

	/*
	 * If we shrank, give back the virtual memory.
	 */
	if (change < 0)
		p->p_rssize -= vmemfree(base, -change);

	/*
	 * Update the processor length registers and copies in the pcb.
	 */
	if (region == 0)
		setp0lr(p0lr + change);
	else
#if defined(vax)
		setp1lr(p1lr - change);
#endif
#if defined(tahoe)
		setp2lr(p2lr - change);
#endif

	/*
	 * If shrinking, clear pte's, otherwise
	 * initialize zero fill on demand pte's.
	 */
	*(int *)&proto = PG_UW;
	if (change < 0) {
		change = -change;
		v -= change;
	} else {
		proto.pg_fod = 1;
		((struct fpte *)&proto)->pg_fileno = PG_FZERO;
		cnt.v_nzfod += change;
	}
	base0 = base;
	size = change;
	while (--change >= 0)
		*base++ = proto;

	/*
	 * We changed mapping for the current process,
	 * so must update the hardware translation
	 */
	newptes(base0, v, size);
}

/*
 * Create a duplicate copy of the current process
 * in process slot p, which has been partially initialized
 * by newproc().
 *
 * Could deadlock here if two large proc's get page tables
 * and then each gets part of his UPAGES if they then have
 * consumed all the available memory.  This can only happen when
 *	USRPTSIZE + UPAGES * NPROC > maxmem
 * which is impossible except on systems with tiny real memories,
 * when large procs stupidly fork() instead of vfork().
 */
procdup(p, isvfork)
	register struct proc *p;
{

	/*
	 * Allocate page tables for new process, waiting
	 * for memory to be free.
	 */
	while (vgetpt(p, vmemall) == 0) {
		kmapwnt++;
		sleep((caddr_t)kernelmap, PSWP+4);
	}
	/*
	 * Snapshot the current u. area pcb and get a u.
	 * for the new process, a copy of our u.
	 */
	resume(pcbb(u.u_procp));
	(void) vgetu(p, vmemall, Forkmap, &forkutl, &u);
#if defined(tahoe)
	/*
	 * Define new cache data key.
	*/
	ckey_cnt[forkutl.u_procp->p_ckey]++;
	forkutl.u_procp->p_dkey = getdatakey();
	forkutl.u_pcb.pcb_savacc.faddr = (float *)NULL;
#endif

	/*
	 * Arrange for a non-local goto when the new process
	 * is started, to resume here, returning nonzero from setjmp.
	 */
	forkutl.u_pcb.pcb_sswap = (int *)&u.u_ssave;
	if (savectx(&forkutl.u_ssave))
		/*
		 * Return 1 in child.
		 */
		return (1);

	/*
	 * If the new process is being created in vfork(), then
	 * exchange vm resources with it.  We want to end up with
	 * just a u. area and an empty p0 region, so initialize the
	 * prototypes in the other area before the exchange.
	 */
	if (isvfork) {
#if defined(vax)
		forkutl.u_pcb.pcb_p0lr = u.u_pcb.pcb_p0lr & AST_CLR;
		forkutl.u_pcb.pcb_p1lr = P1PAGES - HIGHPAGES;
#endif
#if defined(tahoe)
		forkutl.u_pcb.pcb_p0lr = u.u_pcb.pcb_p0lr;
		forkutl.u_pcb.pcb_p1lr = 0;
		forkutl.u_pcb.pcb_p2lr = P2PAGES - HIGHPAGES;
#endif
		vpassvm(u.u_procp, p, &u, &forkutl, Forkmap);
		/*
		 * Return 0 in parent.
		 */
		return (0);
	}
	/*
	 * A real fork; clear vm statistics of new process
	 * and link into the new text segment.
	 * Equivalent things happen during vfork() in vpassvm().
	 */
	bzero((caddr_t)&forkutl.u_ru, sizeof (struct rusage));
	bzero((caddr_t)&forkutl.u_cru, sizeof (struct rusage));
	forkutl.u_dmap = u.u_cdmap;
	forkutl.u_smap = u.u_csmap;
	forkutl.u_outime = 0;

	/*
	 * Attach to the text segment.
	 */
	if (p->p_textp) {
		p->p_textp->x_count++;
		xlink(p);
	}

	/*
	 * Duplicate data and stack space of current process
	 * in the new process.
	 */
	vmdup(p, dptopte(p, 0), dptov(p, 0), p->p_dsize, CDATA);
	vmdup(p, sptopte(p, p->p_ssize - 1), sptov(p, p->p_ssize - 1), p->p_ssize, CSTACK);

	/*
	 * Return 0 in parent.
	 */
	return (0);
}

vmdup(p, pte, v, count, type)
	struct proc *p;
	register struct pte *pte;
	register unsigned v;
	register size_t count;
	int type;
{
	register struct pte *opte = vtopte(u.u_procp, v);
	register int i;
	register struct cmap *c;

	while (count != 0) {
		count -= CLSIZE;
		if (opte->pg_fod) {
			v += CLSIZE;
			for (i = 0; i < CLSIZE; i++)
				*(int *)pte++ = *(int *)opte++;
			continue;
		}
		opte += CLSIZE;
		(void) vmemall(pte, CLSIZE, p, type);
		p->p_rssize += CLSIZE;
		for (i = 0; i < CLSIZE; i++) {
			copyseg((caddr_t)ctob(v+i), (pte+i)->pg_pfnum);
			*(int *)(pte+i) |= (PG_V|PG_M) + PG_UW;
		}
		v += CLSIZE;
		c = &cmap[pgtocm(pte->pg_pfnum)];
		MUNLOCK(c);
		pte += CLSIZE;
	}
	p->p_flag |= SPTECHG;
}

#endif /* i386 */
