/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)pmap.c	7.1 (Berkeley) 6/5/86
 */

/*
 * pmap.c -- the machine's address-space setup: page directory, page tables,
 * and turning paging on.
 *
 * The design is V7/x86's, not Jolitz's.  `reference/v7x86-0.8a-all/releases/
 * usr/sys/sys/utab.c` is 130 lines and does the whole job: one page table at
 * a fixed virtual address, rewritten per process from `u.u_procp->p_addr`,
 * with `invd()` after.  A process's memory is a contiguous run of physical
 * pages.  That model fits 4.3BSD's `struct proc` exactly -- `p_addr`,
 * `p_dsize`, `p_ssize` already mean base and sizes -- and it needs no kernel
 * remap.
 *
 * Jolitz's model puts the kernel in the top 8MB of the 4GB space and maps the
 * page directory at itself (PTDPTDI 0x3f7).  It is what everything since
 * 386BSD uses, and adopting it here would move every kernel address in this
 * port.  Recorded in MISCTODO as the alternative, not taken.
 *
 * What is here now is the *first* step and no more: paging on, with the
 * mapping the machine already had.  The kernel is identity mapped over the
 * low KIDENT_END bytes; the user region is mapped at USER_VA onto the same
 * physical page it was before.  Nothing about the system's behaviour
 * changes, which is the point: if the boot is still green, paging is
 * transparent, and the next step -- one physical base per process -- can be
 * judged on its own.
 */

#include "param.h"
#include "systm.h"		/* DT: a detail line that goes with SELFTEST */
#include <machine/i386.h>
#include <machine/vmparam.h>
#include <machine/pte.h>
#include "errno.h"		/* EINVAL/EACCES: pmap_protect reports why */
#include "text.h"		/* struct text: a text page needs its segment's inode */
#include "vmmeter.h"		/* cnt: the paging counters the swapper reads */
#include "proc.h"		/* p_slptime: the saferss protection reads it */

/*
 * Identity mapping for the kernel.
 *
 * Everything the kernel reaches with a raw address has to be inside this:
 * the image (0..~2.1MB), the tables startup() carves, the buffer arena, the
 * per-process kernel stacks and u areas (nproc of each, so ~350KB), and the
 * VGA frame buffer at 0xb8000 -- which is below 1MB and therefore covered.
 *
 * It used to be 16MB, which "left 16..64MB as a pool for user pages" -- and
 * that was wrong in a way nothing noticed until pages started being handled
 * one at a time.  The pool is what the kernel reaches through `ctob(pa)', and
 * a physical address is only reachable if it is inside this mapping.  With 16
 * here, every pool page above 16MB was unreachable: the kernel could allocate
 * it and then fault trying to zero it.  Allocation ascends from the bottom,
 * so thirteen megabytes of pages had to be in use before it showed, and no
 * test had ever used that many.
 *
 * The ceiling is USER_VA (32MB), not the top of RAM, and that is the point:
 * beyond 32MB the page-directory entry is the USER WINDOW, so physical memory
 * there is not addressable as itself at all.  So the identity map covers
 * 0..32MB and the pool is capped at the same place -- every click the
 * allocator can hand out is one the kernel can address, and the invariant is
 * "pool < USER_VA < top of RAM" rather than a number that happens to work.
 */
/*
 *	There is no KIDENT_END any more.  It used to be the base of the user
 *	window, and it existed because the window sat inside RAM: the
 *	identity map had to stop there, skip the window's chunks and start
 *	again above them.  The window is at 1GB now (vmparam.h), which no
 *	physical address reaches, so the map is one unbroken run from 0 to
 *	whatever the machine has.
 *
 *	KIDENT_MAX remains, and it is not an address-space question: it is
 *	how much identity the STATIC page-table space can describe.  A
 *	machine with more RAM than that has the excess unreachable through
 *	`ctob(pa)' and so out of the pool -- a real limit, but one that
 *	scales with pmap_kpt_space in locore.s rather than with the window.
 */

/*
 *	How much of the machine the identity map can describe.
 *
 *	The map itself is one run from 0 to the smaller of this and the RAM
 *	the machine reports; `ctob(pa)' is how the kernel reads or writes a
 *	pool page's CONTENTS, so a page with no identity entry cannot be in
 *	the pool at all.
 *
 *	KIDENT_MAX is set by the static KPT space in locore.s, not by the
 *	address space and not by the window.  Raise both together if a
 *	machine with more than 64MB is ever wanted.
 */
#define	KIDENT_MAX	0x04000000		/* 64MB: what KPT has room for */
#define	KIDENT_MAXPT	(KIDENT_MAX / (NPTEPG * NBPG))	/* 16 tables */

/*
 * The tables.  Statically allocated and page-aligned: nothing can allocate
 * them, because they must exist before the allocator does, and they must be
 * at known physical addresses because cr3 and every pte hold the physical
 * address.
 */
/*
 * The storage, in locore.s: each block is one page larger than it needs,
 * because neither this compiler nor the assembler can express 4KB alignment
 * (see the note there).  pmap_bootstrap() rounds each address up.
 */
extern	int	pmap_ptd_space[];
extern	int	pmap_kpt_space[];
extern	int	pmap_upt_space[];
extern	int	physmem;		/* systm.h's, for the identity map's extent */

/*
 *	Process 0's window, or -1.  Declared up here because pmap_useralloc()
 *	-- which is above pmap_uload_identity() -- must not treat process 0 as
 *	a fork parent.  pmap_setup_idle() sets it once the pool exists.
 */
int	pmap_idle_ndx = -1;

/*
 * Forward declarations, because these call each other: pmap_useralloc()
 * frees a partial allocation on failure, pmap_uload() falls back to the
 * identity mapping, and pmap_freepages() is what frees a shared slot's
 * table pointer.
 */
extern	pmap_uload(), pmap_uload_identity(), pmap_freepages();
extern	pmap_demand(), pmap_resetwindow();
extern	int pmap_useralloc(), pmap_freeslot();
extern	int pmap_pageput(), pmap_pagerefs();
extern	pmap_pageincref(), pmap_cowalloc(), pmap_writable();
extern	pmap_lowmem(), pmap_needspageout();
extern	int swap(), swapalloc(), swapfree(), swapasync(), swapquiesce();
extern	int pmap_textmap(), pmap_textcount();
extern	int pmap_evict(), pmap_evictsome();
extern	int pmap_textpurge();
extern	int pmap_swapoutslot(), pmap_swapinslot(), pmap_swappedcount();
extern	int pmap_pagescan(), pmap_scanreset(), pmap_slotpages();
extern	int pmap_recmark(), pmap_textprotect();
extern	void pmap_census();
/*
 *	Reclaim instrumentation.  Printed by pmap_census(), which the
 *	out-of-memory message calls: which reclaim path freed the frames, and
 *	whether the clock's second hand is keeping up.  Cheap (three
 *	increments) and it turned "the machine is thrashing" into numbers
 *	when it mattered.
 */
extern	int clockfreed, blindfreed, allocs;

/*
 *	A clock pass in progress.  A page scan can SLEEP -- the swap write is
 *	synchronous -- and while it does, a fault that needs a frame must wait
 *	for it rather than fall through to the blind evictor.  Falling
 *	through is what made the pageout daemon cost the deficit workload its
 *	margin: every fault during the daemon's pass went blind, wrote a
 *	working-set page to swap, and pushed the swap area from a 3271-page
 *	peak to full.
 */
int	pmap_inpageout;
int	pmap_scanchan;
extern	int pmap_textfault(), pmap_textevict(), pmap_isfod();
extern	int pmap_datafault(), pmap_datafod();
extern	int pmap_mapdev(), pmap_unmapdev();
extern	int pmap_textfod();
extern	void pmap_textincrefidx();
extern	unsigned pmap_slotentry();
extern	int pmap_textincref();
extern	pmap_textput();

/*
 * Where they ended up.  Pointers, not arrays, because the alignment is not
 * known until the kernel is loaded -- and everything that wants them wants an
 * address, which is also what cr3 and every pte hold.
 */
int	*IdlePTD;
int	*KPT;
int	*UPT;

#define	pround(x)	(((unsigned)(x) + NBPG - 1) & ~PGOFSET)

/*
 * The i386's page-table bits.
 *
 * These are NOT pte.h's PG_V and friends, and the difference is not
 * cosmetic: pte.h describes the *VAX* pte layout, where PG_V is the top bit
 * (0x80000000) and protection is a field in the middle.  Here valid is bit 0
 * and writable is bit 1.  Two definitions of PG_V with different values in
 * one kernel is how a page table gets filled with words that mean nothing to
 * the hardware -- and it would compile, and the fault would be a triple
 * fault.  So the i386 bits get their own names.
 */
#define	PM_V		0x001		/* present */
#define	PM_RW		0x002		/* writable */
#define	PM_U		0x004		/* user-accessible */
#define	PM_PS		0x080		/* 4MB page (not used yet) */
/*
 *	A software bit: the CPU ignores 0x200 in a page-table entry, and
 *	the pool owns this page but somebody else may have it mapped too and
 *	the next write must copy rather than store.  The hardware RW bit is
 *	cleared alongside it, which is what makes the write fault at all.
 */
#define	PM_COW		0x200		/* privately owned, shared, copy on write */
/*
 *	A text page: shared, file-backed, and OWNED BY THE TEXT TABLE rather
 *	than by this slot.  Freeing it means "this table no longer names it"
 *	(pmap_textput), not "give the page back" -- the page may be one
 *	every other process running the same binary is executing from.
 */
#define	PM_TXT		0x400		/* shared read-only text */
/*
 *	A swapped page.  PM_V is CLEAR -- the page is not in memory -- so the
 *	hardware ignores the rest of the entry and the frame-address bits are
 *	free to hold a swap block number instead.  20 of them is a million
 *	pages, far more than the 32K-block area this machine has.
 *
 *	This is the standard trick and it is worth saying why it is not
 *	aliasing: a PTE is either a frame (PM_V set) or a swap slot (PM_SWP
 *	set), never both, and every reader tests PM_V first.
 */
#define	PM_SWP		0x800		/* not present; frame bits hold a slot */
#define	PM_SWPSLOT(e)	(((e) >> 12) & 0xfffff)

/*
 *	Two bits the CPU maintains for us, and one of ours.
 *
 *	Bit 5 (accessed) and bit 6 (dirty) are hardware-maintained in an x86
 *	page-table entry, so the clock below gets reference and modify
 *	information for free -- exactly what 4.3BSD's VAX pte pg_u and pg_m
 *	bits are, which upstream has to maintain by hand.
 *
 *	PM_REC is the other half of the hand: a page the front hand has
 *	invalidated but not yet taken.  The frame is still this slot's (the
 *	refcount has not dropped) and its contents are intact, so touching it
 *	re-validates rather than re-allocates.  A page still PM_REC when the
 *	back hand arrives was never touched, and that is the whole reference
 *	simulation: one bit, cleared by the front hand, set by the hardware,
 *	read by the back hand.
 */
/*
 *	A text page that is NOT in memory and will be read from its file
 *	when it is touched: 4.3BSD's pg_fod ("fill on demand"), and the whole
 *	point of the exercise -- a pte that can be given back and rebuilt.
 *
 *	Only meaningful with PM_V CLEAR, where the CPU ignores every bit but
 *	the present one, so 0x010 (PCD) is free for it.  The frame field
 *	carries an index into the text page table instead of a frame.
 *
 *	This is what makes text evictable while a process still runs.  Before
 *	it, a resident text page could only be released by dropping the
 *	process's whole mapping, which meant text pinned memory for as long as
 *	anybody was executing it.
 */
#define	PM_FOD		0x010		/* not present; frame bits index a text page */
#define	PM_FODIDX(e)	(((e) >> 12) & 0xfffff)

/*
 *	A DATA page that is not in memory and will be read from its file on
 *	first touch: PM_FOD's idea applied to initialised data, which is
 *	private rather than shared.
 *
 *	0x008 is PWT, ignored by the CPU while PM_V is clear -- the same
 *	arrangement PM_FOD makes with PCD.  The frame field carries the page's
 *	INDEX within the data segment; the slot's dfbase[], dfend[] and
 *	dftext[] say where that segment is in which file.
 *
 *	Why not the textpage table, which already holds a page's identity: its
 *	entries are shared by every process running a binary, and one frame
 *	shared between two processes' private data is exactly what fork must
 *	not do.  The name here is per PROCESS.
 */
#define	PM_DFOD		0x008		/* not present; frame bits index the data */
#define	PM_DFPAGE(e)	(((e) >> 12) & 0xfffff)

#define	PM_A		0x020		/* accessed (the CPU sets it) */
#define	PM_D		0x040		/* dirty (the CPU sets it) */
#define	PM_REC		0x100		/* invalidated by the front hand, frame kept */

/*
 *	A DEVICE page: mapped for mmap(2), and its frame is not the pool's.
 *
 *	This is the one thing the allocator must never be told about.  Every
 *	other present entry names a page pmap_alloc() handed out, and freeing
 *	it means pmap_pageput(); a frame buffer or an I/O card's memory was
 *	never allocated, has no refcount, and handing it to pmap_pageput()
 *	would corrupt the free map for an address that has no bit in it.
 *
 *	Bit 8 is the CPU's global-page bit, which is ignored unless CR4.PGE is
 *	set -- and it is not set on this machine.  It shares the bit with
 *	PM_REC, which is harmless because the two are only meaningful in
 *	opposite states: PM_REC is read only when PM_V is CLEAR (the frame was
 *	invalidated), PM_DEV only when PM_V is SET.  A pte cannot be both.
 */
#define	PM_DEV		0x100		/* present; frame is a device, not the pool */

#define	PDX(va)		(((unsigned)(va) >> 22) & 0x3ff)
#define	PTX(va)		(((unsigned)(va) >> 12) & 0x3ff)

/*
 *	UPTX -- the index of a WINDOW address into a slot's table block.
 *
 *	PTX is the hardware's index: 1024 entries, one 4MB chunk, used when
 *	walking a page directory (pmap_va).  A slot's tables are a contiguous
 *	block of NCHUNK pages -- one per chunk -- so the window is one array of
 *	NUSRPTE entries and this is the index into it.  Contiguity is what
 *	makes this legal: table k's entry j is at k*1024+j from the block's
 *	start, which is exactly what UPTX computes.
 */
#define	UPTX(va)	((((unsigned)(va) - USER_VA) >> 12) & (NUSRPTE - 1))

/*
 *	How many 4MB chunks the window spans, and therefore how many page
 *	tables a slot's block holds and how many page-directory entries name
 *	it.
 */
#define	NCHUNK		(USER_SZ / (NPTEPG * NBPG))

/*
 * One page table per address space.
 *
 *	There used to be exactly one, `UPT', rewritten for every process:
 *	256 entries overwritten on each context switch.  That works only
 *	while every process's window has the same shape -- all 256 pages
 *	present, all at the same virtual addresses.  The moment a page can
 *	be absent (which is what demand paging *is*), two processes have two
 *	different tables and one shared table cannot hold both.
 *
 *	So each slot gets its own.  The entries are static: they have to
 *	exist and be at a known physical address before any allocator can
 *	run, and the page-directory entry that names one holds a physical
 *	address.  `UPT' remains, and is now purely the identity table that
 *	pmap_bootstrap() leaves and pmap_uload_identity() restores.
 *
 *	Switching address spaces is one store into the page directory
 *	rather than 256 into a page table.  That is a real saving, not a
 *	side effect.
 */
#define	NPMAPSLOT	(20 + 8 * MAXUSERS)	/* same formula as param.c */

#define	W_NONE		0	/* no window: identity mapping at USER_VA */
#define	W_OWN		1	/* the slot owns physical pages */
#define	W_SHARED	2	/* a vfork child sharing its parent's table */

#define	NUSRPTE		(USER_SZ / NBPG)	/* entries this window uses */

/*
 * Each slot's page table is a PAGE FROM THE POOL, not a static array.
 *
 *	That is what 4.3BSD does and it is what this has to do: a page from
 *	the pool is already 4KB aligned, which a static array is not (this
 *	assembler cannot express alignment, so a static block has to be
 *	rounded up at run time and then the blocks no longer pack).  It also
 *	keeps the kernel image from growing by NPMAPSLOT*4KB -- a static
 *	store for 84 slots is 348KB of BSS, which is a real change to where
 *	the kernel's data ends and is not worth making for bookkeeping that
 *	costs a handful of pages.
 *
 *	upt[ndx] is 0 when the slot has no table.
 */
/*
 *	NOT STATIC, AND THE REASON IS A DEBUGGER.
 *
 *	Every other array in this block is `static' and stays so; these two
 *	are the process's own address space, and gcore(1) has to read it
 *	for a process that is not running.  gcore cannot call pmap_slot_phys
 *	-- it is a userland program on the other side of /dev/kmem -- so it
 *	reads this table the way 4.3BSD's gcore read Usrptmap: through the
 *	symbol table and /dev/kmem.
 *
 *	A `static' array is a LOCAL symbol and nlist(3) does not find it,
 *	so gcore's nlist("_upt") returns nothing and the walk has nowhere to
 *	start.  Making the two arrays global is the whole cost: 4 bytes per
 *	slot of symbol table, and no change to how pmap.c uses them.
 *
 *	upt[ndx] is a POINTER to a table in kernel memory, so gcore reads
 *	the pointer from kmem and then the table through it.  uwired tells
 *	it whether the slot has a table at all (W_NONE).
 */
unsigned	*upt[NPMAPSLOT];	/* each slot's page table */
int		uwired[NPMAPSLOT];	/* W_NONE, W_OWN or W_SHARED */
/*
 *	A process's initialised data, by NAME rather than by frame: where the
 *	segment starts in the file, how long it is, and whose inode holds it.
 *	A page touched before the data was ever read asks here.
 */
static long	dfbase[NPMAPSLOT];	/* file offset of the data segment */
static long	dfend[NPMAPSLOT];	/* its length in bytes */
static struct text *dftext[NPMAPSLOT];	/* the segment the file is reached through */
static int	upages[NPMAPSLOT];	/* pages allocated to each slot */

/*
 *	What the fault just served cost.
 *
 *	pmap.c deliberately does not include user.h (see the note in
 *	pmap_datafault), so it cannot charge the faulting process's rusage
 *	itself.  Instead pmap_demand() says which kind of fault it was and
 *	pmap_fault() returns 1 for a minor fault and 2 for one that had to
 *	read from the swap device or from the executable -- which is where
 *	trap.c, which does have `u', charges ru_minflt or ru_majflt.
 *
 *	A file-static rather than an out-parameter because pmap_demand's
 *	callers in the kernel (sendsig, exec_stack) do not want it and
 *	pmap_demand never recurses.
 */
static int	faultkind;	/* 0 minor, 1 major */
extern int	swapnpages;	/* vm_swp.c: free swap pages, for that message */
static int	pmap_curslot = -1;	/* whose table is loaded; -1 = identity */

/*
 * pmap_bootstrap -- build the page directory and enable paging.
 *
 * Called from startup() once physmem is known and before anything that
 * depends on an address being meaningful.  Interrupts are already off.
 *
 * The order is forced: the tables are filled while paging is off, so every
 * physical address in them can be written literally (`&KPT[i]` is its
 * address because the kernel is identity mapped); cr3 is loaded with the
 * directory's address; and only then is cr0.PG set.  Setting PG before the
 * tables are complete is a triple fault, which is the least useful way to
 * find out.
 */
pmap_bootstrap()
{

	/*
	 * Through the globals, and that is worth a note rather than being
	 * obvious.
	 *
	 * `IdlePTD[i] = v' with IdlePTD a global `int *' used to compile to
	 *
	 *	movl	$0,	l^_IdlePTD[%edi]
	 *
	 * with the index scaled by one byte instead of four: the size prefix
	 * `l^` is the compiler's way of saying the element size, and the
	 * assembler dropped it, so every element landed on top of the one
	 * before it.  The symptom was not a crash but a page directory full of
	 * zeroes -- entries read back as 3, 3 and 0x2000007, because only the
	 * last write of each loop survived.
	 *
	 * The workaround was to copy each pointer into a local first, which
	 * makes the code generator use ordinary register addressing.  The
	 * assembler handles the size prefix properly now (it becomes the SIB
	 * scale in stubs.c), and the self-test's `iarr[i] = i * i' with an int
	 * array and a variable index proves it on the machine -- drop the
	 * scale and iarr[3] reads 0 instead of 9 and SELFTEST fails.  So the
	 * locals are gone and the tables are addressed the obvious way.
	 *
	 * Keep the shape in mind if a page directory ever comes out full of
	 * zeroes again: it is a code generation symptom, not a VM one.
	 */
	{
		register int i, j;
		register unsigned pa;

		IdlePTD = (int *)pround((unsigned)pmap_ptd_space);
		KPT = (int *)pround((unsigned)pmap_kpt_space);
		UPT = (int *)pround((unsigned)pmap_upt_space);

		for (i = 0; i < 1024; i++)
			IdlePTD[i] = UPT[i] = 0;
		for (i = 0; i < KIDENT_MAXPT * NPTEPG; i++)
			KPT[i] = 0;

		/*
		 *	The identity map: every 4MB chunk of RAM, in one run.
		 *
		 *	It used to skip the chunk the user window occupied,
		 *	because the window sat at 32MB and its page-directory
		 *	entry had to name a slot's table instead.  The window is
		 *	at 1GB now, above anything a physical address reaches,
		 *	so there is nothing to skip and no hole in the map.
		 *
		 *	nid is computed from physmem so a machine with less RAM
		 *	does not map pages that are not there, and capped at
		 *	KIDENT_MAXPT so a machine with more does not run off
		 *	the end of KPT's static space.
		 */
		{
			register int nid;

			/*
			 *	physmem is in 4KB clicks and one table covers
			 *	NPTEPG of them, so the divisor is NPTEPG and
			 *	NOT NPTEPG*NBPG -- the first version of this
			 *	divided clicks by bytes and came out zero, which
			 *	mapped nothing at all.
			 */
			nid = physmem / NPTEPG + 1;
			if (nid > KIDENT_MAXPT)
				nid = KIDENT_MAXPT;
			for (i = 0; i < nid; i++) {
				for (j = 0; j < NPTEPG; j++) {
					pa = (i * NPTEPG + j) * NBPG;
					KPT[i * NPTEPG + j] =
					    pa | PM_V | PM_RW;
				}
				IdlePTD[i] = (unsigned)&KPT[i * NPTEPG]
				    | PM_V | PM_RW;
			}
		}

		/*
		 *	THE WINDOW STARTS EMPTY, AND THAT IS A CHANGE.
		 *
		 *	It used to fall back to an identity table (UPT) that
		 *	mapped USER_VA onto physical USER_VA, so process 0 saw
		 *	ordinary memory there.  That only made sense while the
		 *	window sat inside RAM; at 1GB there is no physical page
		 *	to alias, and aliasing one would be a lie besides.
		 *
		 *	So the window's page-directory entries are left clear.
		 *	A context with no window loaded that touches USER_VA
		 *	faults, which is the truth: process 0 has no user
		 *	memory.  Everything that needs to read or write user
		 *	memory loads a slot first -- exec writes the image
		 *	through a loaded window, and the boot self-test loads
		 *	one before touching USRTEXT.
		 *
		 *	UPT is still allocated and zeroed: pmap_uload_identity()
		 *	and pmap_slot_phys() name it, and keeping one empty
		 *	table is cheaper than making its callers conditional.
		 */
		for (j = 0; j < NUSRPTE; j++)
			UPT[j] = 0;
		for (j = 0; j < NCHUNK; j++)
			IdlePTD[PDX(USER_VA) + j] = 0;

		IdlePTD[1023] = (unsigned)&IdlePTD[0] | PM_V | PM_RW;

		/*
		 *	Each slot's own page table.  Zeroed, not filled:
		 *	an empty table means "nothing is mapped", which is
		 *	exactly what a slot with no window owns.  All NPTEPG
		 *	entries are cleared, not just the NUSRPTE the window
		 *	uses -- a page directory entry names four megabytes,
		 *	and entries past the window would otherwise be a
		 *	hole into whatever the storage happened to hold.
		 */
		for (i = 0; i < NPMAPSLOT; i++) {
			upt[i] = 0;
			uwired[i] = W_NONE;
			upages[i] = 0;
		}
	}
}

/*
 * pmap_va -- what does this virtual address resolve to?
 *
 * Walks the tables the CPU walks.  Used by the boot checks, and it is the
 * only way to ask the question without trusting one's own arithmetic: a
 * mapping that is one entry off still "works" for most addresses.
 *
 * Returns -1 if the address is not mapped.
 */
pmap_va(va)
	unsigned va;
{
	register unsigned pde, pte;

	pde = IdlePTD[PDX(va)];
	if ((pde & PM_V) == 0)
		return (-1);
	if (pde & PM_PS)
		return ((pde & ~0x3fffff) + (va & 0x3fffff));
	pte = ((unsigned *)(pde & ~PGOFSET))[PTX(va)];
	if ((pte & PM_V) == 0)
		return (-1);
	return ((pte & ~PGOFSET) + (va & PGOFSET));
}

/*
 * ---------------------------------------------------------------------
 * Physical page allocation.
 *
 * Coherent's model, from `relic/b/kernel/i386/mmu.c`, and it is the part
 * this port was missing: a physical page free list, and segments built out
 * of it.
 *
 * Coherent's list is a stack of click numbers in the kernel's bss --
 * `*--sysmem.pfree` to allocate, `*sysmem.pfree++ = pno` to free -- with a
 * buddy system layered over it for multi-page requests.  A stack is LIFO, so
 * it reuses the most recently freed page, which is good for cache warmth and
 * is the simplest thing that can possibly work.  There is no buddy system
 * here yet: requests are for runs of pages and the list is searched.
 *
 * 4.3BSD's `struct proc` already carries exactly what this needs:
 * `p_addr` is the process's first physical click and `p_dsize`/`p_ssize`
 * are sizes in clicks.  So the port does not need Coherent's SEG objects to
 * say where a process's memory is -- the fields exist and were always meant
 * to mean this.
 */

#define	MAXPAGES	(64 * 1024 * 1024 / NBPG)	/* 16K pages, 64MB */

/*
 * The free pool is a BITMAP, one bit per click, 1 meaning free.
 *
 *	It used to be a sorted array of clicks, which made a contiguous run
 *	easy to find and every allocation cost a shift of the tail.  That was
 *	fine while a process asked for one run of 256 pages: one shift, once.
 *	It stopped being fine the moment pages were asked for one at a time,
 *	because 256 shifts of a twelve-thousand-entry array per fork is a
 *	quarter of a million moves, and the console tests -- which type on a
 *	timer -- started missing their deadlines.
 *
 *	A bitmap answers "first free page" in a few word tests and needs no
 *	shifting at all, and "n consecutive free pages" is one linear scan
 *	with no data structure to maintain.  MAXPAGES bits is 2KB.
 */
static unsigned char	pfree_map[(MAXPAGES + 7) / 8];

/*
 * How many page tables name each click.
 *
 *	Copy-on-write means two processes legitimately share one physical
 *	page, so "is this page free?" is no longer a property of the page
 *	alone -- it depends on how many tables still name it.  Without a
 *	count, whichever process exits first would hand the page back to the
 *	pool while the other still had it mapped, and the next allocation
 *	would overwrite live data.
 *
 *	A byte, not an int: 255 sharers is far past anything this machine can
 *	do (the process table is 84), and MAXPAGES bytes is 16KB against the
 *	2KB the bitmap costs.
 */
static unsigned char	pfree_ref[MAXPAGES];
static int	pfree_count;		/* pages currently free */
static int	pmap_lo, pmap_hi;	/* usable physical clicks, [lo, hi) */

/*
 * THE CORE MAP: what kind of thing each frame is, and who owns it.
 *
 *	4.3BSD keeps a `struct cmap' per frame -- owner index, type, backing
 *	block -- and its clock hand, text cache and swapper all read it.
 *	This port had nothing: the clock walks every slot's page table to
 *	find a frame, which is O(slots x pages) a pass, cannot see a frame
 *	that no table names, and forces pmap_textevict to search textpage[]
 *	for an owner.
 *
 *	UPSTREAM'S SHAPE DOES NOT PORT DIRECTLY, and this is the one thing to
 *	get right.  4.3BSD's cmap has ONE owner because 4.3BSD has no
 *	copy-on-write: fork copies every data and stack page, so a frame
 *	belongs to exactly one process.  Here fork SHARES frames PM_COW and
 *	text is shared through the text table, so an owner alone would name
 *	one of two sharers and lose the other -- silently, since the frame's
 *	contents stay right and only the bookkeeping would be wrong.
 *
 *	So: the TYPE says what the frame is, the OWNER says where to look for
 *	it, and the REFERENCE COUNT stays in pfree_ref[] -- one source of
 *	truth per question.  The owner is a hint for reclaim and diagnosis,
 *	not a claim that nobody else holds the frame.
 *
 *	A byte each for type (small enum) and a short for the owner (slot
 *	index, or FR_NONE), so 48KB for a 64MB machine.  The type array is
 *	only read behind the free-map test, so a stale entry for a free
 *	frame is harmless and clearing it on free is tidiness rather than a
 *	requirement.
 */
#define	FR_NONE	0		/* free frame: no type, no owner */
#define	FR_SYS	1		/* page-table block: the kernel's */
#define	FR_DATA	2		/* private BSS / stack / heap */
#define	FR_TEXT	3		/* shared read-only text, from the inode */
#define	FR_COW	4		/* data shared copy-on-write after fork */
#define	FR_DFOD	5		/* file-backed data, filled on demand */

static unsigned char	pmap_fr_type[MAXPAGES];
static short		pmap_fr_owner[MAXPAGES];
#define	FR_OWNER_NONE	((short)-1)

#define	PMFREE(p)	(pfree_map[(p) >> 3] & (1 << ((p) & 7)))
#define	PMSET(p)	(pfree_map[(p) >> 3] |= (1 << ((p) & 7)))
#define	PMCLR(p)	(pfree_map[(p) >> 3] &= ~(1 << ((p) & 7)))

/*
 * pmap_settype -- record what a frame is, and who owns it.
 *
 *	For reclaim and for the census: "who is holding this memory" is a
 *	question the port could not answer before, which is why a shortage
 *	report named a page-table slot instead of a process.
 *
 *	The owner is a HINT, not a claim: a COW frame has several, and the
 *	count in pfree_ref[] is what says how many.  It names the slot to
 *	look at first when something needs explaining.
 */
static
pmap_settype(pa, type, owner)
	int pa, type, owner;
{
	if (pa < 0 || pa >= MAXPAGES)
		return;
	pmap_fr_type[pa] = (unsigned char)type;
	pmap_fr_owner[pa] = (short)owner;
}

/*
 * pmap_init_pages -- build the free map.
 *
 * Every bit is cleared first, so a click outside [lo,hi) can never be
 * handed out: "free" is an explicit property of a page, not the absence of a
 * record of it.  That is the one thing a bitmap buys over a list that has to
 * be kept sorted -- there is no way for the structure and the truth to drift.
 */
pmap_init_pages(lo, hi)
	int lo, hi;
{
	register int i, n;

	/*
	 *	The pool runs to the top of RAM, or to the top of the identity
	 *	map if that is lower.
	 *
	 *	Every click the allocator hands out is reached by the kernel
	 *	through `ctob(pa)' -- to zero it, to copy a fork's memory, to
	 *	read a text page from an inode.  That works only inside the
	 *	identity mapping, so the pool cannot extend past it.
	 *
	 *	It used to stop at USER_VA as well, because the window sat at
	 *	32MB and the map had to skip its chunks.  The window is at 1GB
	 *	now, so there is no such bound: this is the machine's memory,
	 *	all of it, up to what the static page tables can describe.
	 *
	 *	Measured, and it is why this bound is here rather than in a
	 *	comment: with the pool allowed past the identity map the
	 *	kernel could allocate a page with no mapping and then fault
	 *	trying to write to it -- a kernel-mode trap, a panic, and a
	 *	report about an address nothing had touched.
	 */
	if (hi > btoc(KIDENT_MAX))
		hi = btoc(KIDENT_MAX);

	for (i = 0; i < (MAXPAGES + 7) / 8; i++)
		pfree_map[i] = 0;
	n = 0;
	for (i = lo; i < hi && i < MAXPAGES; i++) {
		PMSET(i);
		n++;
	}
	pfree_count = n;
	pmap_lo = lo;
	pmap_hi = hi;
	/*
	 *	The clock's cursors name positions in page tables; a rebuilt
	 *	pool may have fewer tables than they assume, so they start over.
	 */
	pmap_scanreset();
	return (n);
}

/*
 * pmap_typedcheck -- how many allocated frames have no type?
 *
 *	THE INVARIANT THE CORE MAP IS WORTH HAVING: a frame out of the pool
 *	must say what it is.  Zero means every site that takes a frame also
 *	classifies it, which is what makes "who is holding this memory"
 *	answerable at all.
 *
 *	Non-zero is not a crash, it is a missing pmap_settype() at some call
 *	site -- and that is the point: the alternative is to notice, much
 *	later, that a reclaim could not explain a frame.
 *
 *	Fills `tally' (FR_SYS..FR_DFOD) when given, so a caller can print
 *	where the memory went without walking the tables.
 */
int
pmap_typedcheck(tally)
	int *tally;
{
	register int p, untyped;

	if (tally != (int *)0)
		for (p = 0; p <= FR_DFOD; p++)
			tally[p] = 0;
	untyped = 0;
	for (p = pmap_lo; p < pmap_hi; p++) {
		register int type;

		if (PMFREE(p))
			continue;
		type = pmap_fr_type[p];
		if (type == FR_NONE) {
			untyped++;
			continue;
		}
		if (tally != (int *)0 && type <= FR_DFOD)
			tally[type]++;
	}
	return (untyped);
}

/*
 * pmap_reclaimreport -- what reclaim cost, cumulative.
 *
 *	THE QUESTION THIS ANSWERS: is a frame-first blind evictor worth
 *	building?  That costs one more descriptor field (a page index inside
 *	the owner's table) and a rewrite of pmap_evictsome()'s iterator, and
 *	the number that decides it is ENTRIES EXAMINED PER FRAME FREED.
 *
 *	The census prints clock/blind but samples itself at the first instant
 *	the pool empties -- before reclaim has done anything -- so it reads
 *	0/0 on a machine that has been reclaiming for a minute.  These are
 *	cumulative counters and this reports them, so a caller at the END of
 *	a workload gets the totals that mean something.
 *
 *	4.3BSD keeps the same figure in vmmeter.v_scan ("scans in page out
 *	daemon"), which was declared here and never incremented; it is
 *	maintained now, in both reclaim paths.
 */
int
pmap_reclaimreport(scanp, clockp, blindp)
	unsigned *scanp, *clockp, *blindp;
{
	register unsigned scanned, freed;

	scanned = cnt.v_scan;
	freed = (unsigned)(clockfreed + blindfreed);
	if (scanp != (unsigned *)0)
		*scanp = scanned;
	if (clockp != (unsigned *)0)
		*clockp = (unsigned)clockfreed;
	if (blindp != (unsigned *)0)
		*blindp = (unsigned)blindfreed;
	/*
	 *	Entries per frame, the ratio that matters.  Zero when nothing
	 *	has been freed yet, which is the honest answer and not an
	 *	error: a machine that has never needed to reclaim has no cost
	 *	to report.
	 */
	return (freed ? (int)(scanned / freed) : 0);
}

/*
 *	pmap_censusnote -- take a "where did the memory go" snapshot, at most
 *	a few times per boot.
 *
 *	ONE BUDGET FOR THE WHOLE FILE, and that is the fix for a measured
 *	failure rather than tidiness.  Four call sites each had their own
 *	bound -- the allocator's "pool is empty" (4), its early trajectory
 *	samples (2), the blind evictor's "nobody could be evicted" (3), and
 *	the out-of-memory note (1) -- so a single shortage could print ten
 *	censuses.  A census is seven lines and one of them is per slot, so
 *	ten of them is about 5KB, and /dev/klog is a 4072-byte ring that LAPS
 *	a reader falling behind.  The lines written first are evicted first,
 *	and the lines written first are the "pid N: killed -- out of memory"
 *	lines that oomtest exists to read.  Measured: four kills on the
 *	console, `OOMTEST KLOG-HITS 0`, three runs in a row.
 *
 *	They were all answering the same question at the same moment anyway.
 *	Three snapshots answer it -- early, at the wall, and just after -- and
 *	past that the numbers are the same numbers with a few more
 *	allocations on top.  What the ring is worth more is the messages that
 *	say who died.
 */
static
pmap_censusnote()
{
	static int censuses;

	if (censuses < 3) {
		censuses++;
		pmap_census();
	}
}

/*
 * pmap_alloc -- n contiguous physical clicks.
 *
 * Contiguity is no longer needed for a process's window -- pages arrive one
 * at a time and each is named by its own page-table entry -- but the boot
 * self-test still asks for runs, and asking for a run has to keep working,
 * so the search handles both: one scan for n consecutive free bits.
 *
 * Returns the first click, or 0 on failure.  Click 0 is never allocatable
 * (physical memory starts above it), so 0 is an unambiguous failure.
 */
pmap_alloc(n)
	int n;
{
	register int p, run, first;

	/*
	 *	THE POOL IS EMPTY.  This is the only unambiguous signal that the
	 *	machine has no free frame left, and it is worth one census: it
	 *	says whether frames are held by work (uniq ~ pool) or lost
	 *	(gap > 0).  Bounded, because a thrashing machine would print
	 *	this thousands of times.
	 */
	if (n <= 0 || n > pfree_count) {
		if (n > 0 && pfree_count == 0)
			pmap_censusnote();
		return (0);
	}

	run = 0;
	first = 0;
	for (p = pmap_lo; p < pmap_hi; p++) {
		if (PMFREE(p)) {
			if (run == 0)
				first = p;
			if (++run >= n)
				break;
		} else
			run = 0;
	}
	if (run < n)
		return (0);

	for (p = first; p < first + n; p++) {
		PMCLR(p);
		pfree_ref[p] = 1;
		/*
		 *	A RUN IS ALWAYS A PAGE-TABLE BLOCK.  pmap_alloc() is
		 *	asked for more than one page in exactly three places --
		 *	pmap_useralloc, pmap_cowalloc and pmap_freshwindow, all
		 *	taking NCHUNK for a slot's tables -- so the type is
		 *	known here without a wrapper through the fourteen
		 *	single-page call sites.  A single page starts untyped
		 *	and the caller that knows what it is sets it; the boot
		 *	check "every allocated frame has a type" is what proves
		 *	neither side forgets.
		 */
		if (n > 1)
			pmap_settype(p, FR_SYS, -1);
		else {
			pmap_fr_type[p] = FR_NONE;
			pmap_fr_owner[p] = FR_OWNER_NONE;
		}
	}
	pfree_count -= n;
	/*
	 *	Frames ever handed out.  Compared against the pages a workload
	 *	asked for, this is the difference between "the demand is bigger
	 *	than expected" and "pages are being allocated, evicted and
	 *	allocated again" -- churn.
	 */
	allocs += n;
	/*
	 *	TRAJECTORY.  A gap between "frames allocated" and "frames the
	 *	page tables name" is either legitimate wiring that never moves,
	 *	or a leak that grows.  One census early and one at capacity
	 *	separates them without guessing at categories.
	 */
	{
		static int saidearly;

		/*
		 *	Sample twice mid-run, where slots own windows and the
		 *	numbers mean something, plus the capacity sample below.
		 *	Thresholds are in allocations, which reach ~74000 on the
		 *	deficit workload.
		 */
		if (saidearly < 2 && allocs > 2000 + 18000 * saidearly) {
			saidearly++;
			pmap_censusnote();
		}
	}
	return (first);
}

/*
 * pmap_free -- give n clicks back.
 *
 * Setting bits cannot fail and cannot corrupt the map, which is why this is
 * three lines where the sorted-array version was an insertion sort.  The two
 * sanity checks are kept because a caller freeing a wrong address is a real
 * bug and printing it is how it gets noticed.
 */
pmap_free(p, n)
	int p, n;
{
	register int i;

	if (p < pmap_lo || p + n > pmap_hi) {
		printf("pmap_free: %x+%d outside [%x,%x)\n", p, n,
		    pmap_lo, pmap_hi);
		return;
	}
	for (i = 0; i < n; i++) {
		if (PMFREE(p + i)) {
			printf("pmap_free: click %x is already free (ref %d)\n",
			    p + i, pfree_ref[p + i]);
			return;
		}
		PMSET(p + i);
		/*
		 *	The core map entry goes with the frame.  A stale type
		 *	on a free frame is harmless -- nothing reads it without
		 *	testing the free map first -- but leaving it would make
		 *	"every allocated frame has a type" untrue the moment a
		 *	frame is recycled, and that invariant is the check that
		 *	catches a caller that forgets to type what it took.
		 */
		pmap_fr_type[p + i] = FR_NONE;
		pmap_fr_owner[p + i] = FR_OWNER_NONE;
	}
	pfree_count += n;
}

/*
 * ---------------------------------------------------------------------
 * A window of user memory per process.
 *
 * This is the step Coherent's mmu.c exists for: a process's memory is a run
 * of physical clicks, and the page table is pointed at that run when the
 * process is scheduled.  `pmap_uload()` is Coherent's doload() reduced to the
 * one window this port has; `pmap_useralloc()` is c_alloc() for the same.
 *
 * What it buys: two processes no longer share memory.  Before this, fork()
 * produced a process-table entry that saw the same bytes as its parent, which
 * is why the note in MISCTODO said fork was "control flow, not isolation".
 * Now the child gets its own pages with the parent's contents copied in --
 * which is what fork means.
 *
 * The window is the whole USER_SZ region, allocated up front.  That is
 * wasteful -- a 178-byte program holds 1MB -- and it is deliberate: pages
 * allocated on demand need a page-fault handler, and this step is worth
 * having before that exists.  When the fault handler arrives, this becomes
 * an initial allocation and the rest arrives on demand.
 */

/*
 * uwired is not a boolean, and the third state is vfork.
 *
 *	W_NONE	no window: the identity mapping at USER_VA is what this
 *		slot resolves to.
 *	W_OWN	the slot owns physical pages, named by its page table.
 *	W_SHARED a vfork child, running on its parent's page table.  It must
 *		not be freed when the child goes, because it is not the
 *		child's.
 *
 * vfork used to be the absence of a case rather than one of these: the
 * child got no window and pmap_uload() returned early for it, so the
 * parent's window -- still in the page table from the last switch -- was
 * what the child ran on.  That works, and it is why the port's vfork
 * "shares the address space" for free, but it is not a thing any code can
 * see: it is the previous occupant's mapping left lying around.  Making it
 * explicit is the difference between a design and an accident that has so
 * far gone unnoticed.
 */


/*
 * pmap_useralloc -- give slot `ndx' an address space of its own, holding
 * whatever is currently mapped at USER_VA.
 *
 * A fork child has to see its parent's memory, so the contents are copied
 * -- but page by page, into pages found one at a time, and into the slot's
 * OWN page table.  That is the change from what was here: the old version
 * wanted 256 *contiguous* clicks and wrote the result into the one shared
 * table.  Contiguity is gone because nothing needs it any more: a page
 * directory entry names a page table, a page table entry names a page, and
 * no address the machine uses is a base plus an offset any more.
 */
pmap_useralloc(ndx)
	int ndx;
{
	register int i, pa;
	register unsigned *tp, *curtp;

	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (0);
	if (uwired[ndx] == W_OWN)
		return (1);
	if (uwired[ndx] == W_SHARED) {
		/*
		 * A vfork child's share, not ours.  The table pointer must
		 * be dropped as well as the state: upt[ndx] currently names
		 * the PARENT's table, and the zeroing below would wipe the
		 * parent's page table -- destroying the parent's memory.
		 */
		uwired[ndx] = W_NONE;
		upt[ndx] = 0;
	}

	/*
	 * The table itself first.  A pool page is already 4KB aligned,
	 * which is what the page directory entry requires.
	 */
	if (upt[ndx] == 0) {
		/*
		 *	NCHUNK CONTIGUOUS pages: the slot's table block, one
		 *	page table per 4MB of window.  Contiguity is required
		 *	because the block is indexed as one array (UPTX), and
		 *	pmap_alloc() finds a run.
		 */
		pa = pmap_alloc(NCHUNK);
		if (pa == 0) {
			printf("pmap_useralloc: no page for slot %d table\n",
			    ndx);
			return (0);
		}
		upt[ndx] = (unsigned *)ctob(pa);
	}
	/*
	 *	The pages this copies from are the ones the CPU is currently
	 *	reading USER_VA through, so the source table is the LOADED one.
	 *
	 *	With no slot loaded there is no source: UPT is empty now (the
	 *	window is at 1GB and has no identity fallback), so this starts
	 *	the new slot EMPTY.  That is a change, and it is why the few
	 *	self-tests that used to write into a fresh slot without asking
	 *	for a page first now demand one -- a bare store through USER_VA
	 *	is a kernel write, and a kernel write to an unmapped window is a
	 *	panic, not a fault.
	 *
	 *	It is also EXPENSIVE when there IS a source -- one whole window
	 *	per call -- and that is why the window is eight megabytes and
	 *	not sixteen: fork copies a parent's window, and the self-test
	 *	holds two such slots at once.
	 */
	/*
	 *	PROCESS 0 IS NOT A FORK PARENT.
	 *
	 *	The source is the window the CPU is reading USER_VA through, so
	 *	a fork's child inherits the parent's pages.  When that window is
	 *	process 0's -- which it is throughout the boot self-test --
	 *	copying would hand every test slot a copy of the bootstrap's own
	 *	two pages, and the tests would then be counting frames that
	 *	belong to nobody's program.  A new slot starts empty instead.
	 *
	 *	That is also the honest model: process 0's memory is the
	 *	kernel's, not a program's, and nothing forks from it.
	 */
	if (pmap_curslot >= 0 && pmap_curslot != pmap_idle_ndx)
		curtp = upt[pmap_curslot];
	else
		curtp = 0;

	tp = upt[ndx];
	for (i = 0; i < NUSRPTE; i++)	/* the whole block: NCHUNK chunks */
		tp[i] = 0;
	upages[ndx] = 0;
	/*
	 * W_OWN before the loop, not after: the failure path below calls
	 * pmap_freepages(), which returns immediately for a slot that is not
	 * W_OWN -- so setting it at the end would leak every page already
	 * allocated when the pool ran dry.  The table page is counted in
	 * upages so that freepages() gives it back too.
	 */
	uwired[ndx] = W_OWN;
	upages[ndx] = NCHUNK;	/* the table block itself */

	for (i = 0; curtp != 0 && i < NUSRPTE; i++) {
		/*
		 * A page the source does not have is a page the child does
		 * not get.  With every page present this never mattered;
		 * with lazy pages it is the difference between working and
		 * a panic, because READING an absent page to copy it is a
		 * kernel-mode fault -- and a fork copies exactly the BSS the
		 * parent never touched.
		 *
		 * Leaving the entry absent is also the better answer: the
		 * child demains its own zero page the first time it touches
		 * it, which is what demand paging is for.
		 */
		/*
		 *	A text page that is not resident -- evicted, and
		 *	waiting to be read back from its file.  THE CHILD MUST
		 *	INHERIT THAT, not lose it: a cleared entry would leave
		 *	the child with no mapping at all at a text address, and
		 *	demand paging would hand it a fresh ZEROED page to
		 *	execute.  This is the same failure the swap-out fix
		 *	above is about, in a different path.
		 */
		if (curtp[i] & PM_FOD) {
			pmap_textincrefidx(PM_FODIDX(curtp[i]));
			tp[i] = curtp[i];
			upages[ndx]++;
			continue;
		}
		if (!(curtp[i] & PM_V)) {
			tp[i] = 0;
			continue;
		}
		/*
		 *	Text is SHARED, not copied.  Copying it per process
		 *	not only wastes a frame per text page per fork, it
		 *	drops PM_TXT and adds PM_RW -- producing a private
		 *	writable copy of a program's own code, which is
		 *	precisely what shared read-only text exists to
		 *	prevent.
		 */
		if (curtp[i] & PM_TXT) {
			pmap_pageincref(btoc(curtp[i] & ~PGOFSET));
			pmap_textincref(btoc(curtp[i] & ~PGOFSET));
			tp[i] = curtp[i];
			upages[ndx]++;
			continue;
		}
		pa = pmap_alloc(1);
		if (pa == 0) {
			printf("pmap_useralloc: out of memory for slot %d\n",
			    ndx);
			pmap_freepages(ndx);
			return (0);
		}
		{
			register unsigned *to, *from;
			register int k;

			to = (unsigned *)ctob(pa);
			from = (unsigned *)(USER_VA + i * NBPG);
			for (k = 0; k < NBPG / sizeof (int); k++)
				to[k] = from[k];
		}
		tp[i] = ctob(pa) | PM_V | PM_RW | PM_U;
		pmap_settype(pa, FR_DATA, ndx);
		upages[ndx]++;
	}

	return (1);
}

/*
 * pmap_freshwindow -- give slot `ndx' an address space of its own and EMPTY.
 *
 *	This is what exec needs, and pmap_useralloc() is not it.
 *	pmap_useralloc() is the FORK routine: it copies every page the loaded
 *	window has, COW-ing the parent's private pages and taking a reference
 *	on its shared text.  That is exactly right when the new process is
 *	going to run the same image, and exactly wrong when it is not.
 *
 *	Measured, and it cost a day.  A shell running a simple command forks
 *	and the child execs, so that child has SVFORK set at the exec -- and
 *	the exec's SVFORK branch called pmap_useralloc(), which gave the new
 *	program a COPY OF THE SHELL'S ENTIRE WINDOW.  The new program's own
 *	image then overwrote the low pages and left everything above it
 *	mapped to the shell's:
 *
 *	  fault 2003000 not served: code 7 pte b5e425 brk 2006000 dsize 4
 *
 *	0xb5e425 is PM_V|PM_U|PM_A|PM_TXT -- a present, read-only, SHARED TEXT
 *	page -- at a heap address.  A write there is a protection fault, the
 *	copy-on-write path declines it because the entry is not PM_COW, and
 *	the process dies of SIGSEGV in code that is correct.  echo's first
 *	malloc'd buffer lived at 0x2003000, which in the shell's window was
 *	one of its text pages.
 *
 *	A process with a window of its own is emptied through
 *	pmap_resetwindow(), which releases its pages properly.  One that only
 *	shares the parent's -- a vfork child -- drops the share and takes a
 *	table of its own, with nothing in it.
 */
int
pmap_freshwindow(ndx)
	int ndx;
{
	extern pmap_resetwindow();
	register int i, pa;
	register unsigned *tp;

	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (0);
	if (uwired[ndx] == W_OWN) {
		/*
		 *	Already ours: empty it, which is the reset that
		 *	releases every page and swap slot this window holds.
		 */
		pmap_resetwindow(ndx);
		return (1);
	}
	if (uwired[ndx] == W_SHARED) {
		/*
		 *	A vfork child, pointing at the PARENT's table.  Drop the
		 *	pointer without touching the table and without zeroing
		 *	it: those are the parent's pages.
		 */
		uwired[ndx] = W_NONE;
		upt[ndx] = 0;
	}
	if (upt[ndx] == 0) {
		pa = pmap_alloc(NCHUNK);
		if (pa == 0) {
			printf("pmap_freshwindow: no page for slot %d table\n",
			    ndx);
			return (0);
		}
		upt[ndx] = (unsigned *)ctob(pa);
	}
	tp = upt[ndx];
	for (i = 0; i < NUSRPTE; i++)
		tp[i] = 0;
	uwired[ndx] = W_OWN;
	upages[ndx] = NCHUNK;	/* the table block itself */
	return (1);
}

/*
 * pmap_cowalloc -- give slot `ndx' its own table, sharing the parent's pages
 * copy-on-write.
 *
 *	This is what makes fork() cheap.  pmap_useralloc() copies every page
 *	the parent has touched; this copies none of them.  Both tables name
 *	the same physical pages, marked read-only and PM_COW, and the first
 *	write by either side faults and takes a private copy
 *	(pmap_cowfault).  A process that forks and execs -- which is most of
 *	what a shell does -- never copies anything.
 *
 *	The reference count goes up for every page shared, so neither side
 *	can free a page the other still maps.
 *
 *	Absent pages stay absent on both sides: the child demains its own
 *	zero page when it touches it, exactly as for a fork of a lazy BSS.
 *
 *	Returns 1 on success, 0 if there is no room for the table.
 */
pmap_cowalloc(ndx)
	int ndx;
{
	extern tlbflush();
	register int i, pa;
	register unsigned *tp, *curtp, e;

	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (0);
	if (uwired[ndx] == W_OWN)
		return (1);
	if (uwired[ndx] == W_SHARED) {
		uwired[ndx] = W_NONE;
		upt[ndx] = 0;
	}

	/*
	 * The pages to share are the ones the CPU is reading USER_VA
	 * through, so the source is the LOADED table -- the identity table
	 * when no slot is loaded, whose entries are all present and must not
	 * be shared.  That case does not arise for a fork (a fork happens in
	 * a process with a window) but the guard is here because getting it
	 * wrong would share the kernel's own identity pages.
	 */
	if (pmap_curslot < 0)
		return (0);
	curtp = upt[pmap_curslot];

	if (upt[ndx] == 0) {
		pa = pmap_alloc(NCHUNK);	/* one table per 4MB chunk */
		if (pa == 0) {
			printf("pmap_cowalloc: no page for slot %d table\n",
			    ndx);
			return (0);
		}
		upt[ndx] = (unsigned *)ctob(pa);
	}
	tp = upt[ndx];
	for (i = 0; i < NUSRPTE; i++)	/* the whole block: NCHUNK chunks */
		tp[i] = 0;

	/*
	 * The table block counts as this slot's allocation, so
	 * pmap_freepages() gives it back.
	 */
	upages[ndx] = NCHUNK;	/* the table block itself */
	uwired[ndx] = W_OWN;

	for (i = 0; i < NUSRPTE; i++) {
		/*
		 *	A page that has CONTENTS but no frame must become
		 *	resident before the fork is allowed to copy anything.
		 *
		 *	Two states are like that.  PM_SWP is a page whose bytes
		 *	are on the swap device; PM_REC is one the clock hand
		 *	invalidated while its frame is still the parent's.
		 *	Neither can be shared as a pte, and the fall-through
		 *	below zeroes the child's entry -- so the child used to
		 *	start with ZEROS where the parent had data.  Silent,
		 *	and it needs memory pressure to happen, which is why
		 *	no boot check had ever lost a page this way.
		 *
		 *	So they are made resident here and then treated as the
		 *	ordinary present page they now are: PM_REC costs
		 *	nothing (it is a re-validation), and PM_SWP costs one
		 *	page read.  A swap-slot reference count would avoid
		 *	that read and is the larger design; this is the
		 *	correct version of the allocation we already have.
		 *
		 *	e is re-read after the demand, because demanding a
		 *	page may evict one -- including from this very table.
		 */
		/*
		 *	A page that has CONTENTS but no frame must become
		 *	resident before the fork is allowed to copy anything.
		 *
		 *	Two states are like that.  PM_SWP is a page whose bytes
		 *	are on the swap device; PM_REC is one the clock hand
		 *	invalidated while its frame is still the parent's.
		 *	Neither can be shared as a pte, and the fall-through
		 *	below zeroes the child's entry -- so the child used to
		 *	start with ZEROS where the parent had data.  Silent,
		 *	and it needs memory pressure to happen, which is why
		 *	no boot check had ever lost a page this way.
		 *
		 *	So they are made resident here and then treated as the
		 *	ordinary present page they now are: PM_REC costs
		 *	nothing (it is a re-validation), and PM_SWP costs one
		 *	page read.  A swap-slot reference count would avoid
		 *	that read and is the larger design; this is the
		 *	correct version of the allocation we already have.
		 *
		 *	e is re-read after the demand, because demanding a
		 *	page may evict one -- including from this very table.
		 */
		if (!(curtp[i] & PM_V) &&
		    (curtp[i] & (PM_SWP | PM_REC)) &&
		    !pmap_demand(pmap_curslot,
			(unsigned)(USER_VA + i * NBPG)))
			return (0);	/* cannot fork: a page will not come back */
		e = curtp[i];
		/*
		 *	A non-resident DATA page: the child inherits the name,
		 *	not a frame.  Sharing a frame here would give two
		 *	processes one page of private data -- the parent's
		 *	write would appear in the child -- and copying the
		 *	page would undo the saving fill-on-demand exists for.
		 *	The child reads its own copy on first touch.
		 */
		/*
		 *	A device mapping (mmap of a frame buffer, an I/O
		 *	card's memory).  The child inherits it: the frame
		 *	belongs to the device, so there is nothing to copy,
		 *	nothing to share by reference count, and nothing the
		 *	child could damage that the parent would not also
		 *	damage.  4.3BSD's fork copies the pte for the same
		 *	reason.
		 */
		if ((e & PM_V) && (e & PM_DEV)) {
			curtp[i] = e;
			tp[i] = e;
			continue;
		}
		if (e & PM_DFOD) {
			dfbase[ndx] = dfbase[pmap_curslot];
			dfend[ndx] = dfend[pmap_curslot];
			dftext[ndx] = dftext[pmap_curslot];
			curtp[i] = e;
			tp[i] = e;
			continue;
		}
		/*
		 *	A non-resident text page: the child inherits the NAME
		 *	and faults it back from the file the same way the
		 *	parent would.  Dropping it would leave the child
		 *	executing a zeroed anonymous page -- see
		 *	pmap_useralloc's note on the same case.
		 */
		if (e & PM_FOD) {
			pmap_textincrefidx(PM_FODIDX(e));
			curtp[i] = e;
			tp[i] = e;
			continue;
		}
		if (!(e & PM_V)) {
			tp[i] = 0;
			continue;
		}
		pa = btoc(e & ~PGOFSET);
		pmap_pageincref(pa);
		/*
		 *	TEXT IS NOT MADE COPY-ON-WRITE.  It is already shared
		 *	and already read-only, so both sides may simply keep
		 *	mapping it: a write would fault and must stay a fault,
		 *	not become a private copy.  Marking it COW would make
		 *	the first write "succeed" with a private copy, silently
		 *	turning a protection violation into a copy -- and the
		 *	page would then belong to the child while the text
		 *	table still counted it.
		 */
		if (e & PM_TXT) {
			pmap_textincref(pa);
			curtp[i] = e;
			tp[i] = e;
			/*
			 *	Counted here as well as in the COW case below:
			 *	upages[] is what p_rssize is read from, and a
			 *	forked process that never counted the pages it
			 *	shares reports a resident set of zero -- which
			 *	is the population the swapper's victim scan is
			 *	about.
			 */
			upages[ndx]++;
			continue;
		}
		/*
		 * Read-only on BOTH sides.  The parent's entry has to lose
		 * RW as well, or the parent's next write would go straight to
		 * the shared page and the child would see it -- which is
		 * precisely what fork must prevent.
		 */
		curtp[i] = (e & ~PM_RW) | PM_COW;
		tp[i] = (e & ~PM_RW) | PM_COW;
		/*
		 *	The frame is now shared two ways, so its type changes
		 *	from private data to COW.  The owner stays as it was:
		 *	a COW frame has several, and pmap_fr_owner names the
		 *	slot to look at first rather than the only one.  The
		 *	COUNT is pfree_ref[], which pmap_pageincref above
		 *	already moved.
		 */
		pmap_settype(btoc(e & ~PGOFSET), FR_COW,
		    pmap_fr_owner[btoc(e & ~PGOFSET)] == FR_OWNER_NONE
		    ? ndx : pmap_fr_owner[btoc(e & ~PGOFSET)]);
		upages[ndx]++;
	}
	/*
	 * One flush, and it must happen: the PARENT's entries changed too
	 * (they lost RW), and the parent may be running on them right now if
	 * it is not the one that called fork.
	 */
	tlbflush();
	return (1);
}

/*
 * pmap_cowfault -- a write to a copy-on-write page: take a private copy.
 *
 *	Called from the page-fault path when the fault is a protection
 *	violation on a write and the entry is marked PM_COW.  It allocates a
 *	page, copies the shared contents into it, and points this slot's
 *	entry at the copy, writable and no longer COW.  The old page's
 *	reference count drops by one: if another process still maps it, it
 *	stays; if not, it goes back to the pool.
 *
 *	Returns 1 if the fault was handled (the instruction may be retried),
 *	0 if the entry was not COW and the fault is somebody else's problem.
 */
pmap_cowfault(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, e, *to, *from;
	register int pa, k;

	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);
	e = tp[UPTX(va)];
	if (!(e & PM_V) || !(e & PM_COW))
		return (0);

	pa = pmap_getframe();
	if (pa == 0)
		return (0);
	to = (unsigned *)ctob(pa);
	from = (unsigned *)ctob(btoc(e & ~PGOFSET));
	for (k = 0; k < NBPG / sizeof (int); k++)
		to[k] = from[k];

	/*
	 * Point this slot's entry at the copy BEFORE releasing the shared
	 * frame.  The old order released first and repointed second, so for
	 * the length of pmap_pageput() the entry still named a frame the
	 * pool had just taken back -- and a checker (or any future code that
	 * sleeps in the release) saw a mapped frame in the free list.
	 */
	tp[UPTX(va)] = ctob(pa) | PM_V | PM_RW | PM_U;
	(void) pmap_pageput(btoc(e & ~PGOFSET));
	/*
	 *	The broken page is PRIVATE now, not COW: this slot has its own
	 *	copy and a write to it must not fault again.  The shared frame
	 *	it came from may still be COW for whoever else maps it, and
	 *	that entry keeps its own type because it is a different frame.
	 */
	pmap_settype(pa, FR_DATA, ndx);
	upages[ndx]++;
	cnt.v_faults++;
	cnt.v_cowfault++;	/* ours: copy-on-write breaks are worth counting */
	faultkind = 0;		/* a copy in memory, no I/O */
	tlbflush();
	return (1);
}

/*
 * pmap_share -- point slot `ndx' at its parent's page table, for vfork.
 *
 * vfork's contract is that the child shares the parent's address space.
 * With one table per slot that is now a literal statement: the child's
 * table pointer becomes the parent's.  W_SHARED marks it so
 * pmap_freepages() knows the pages are the parent's and the table itself is
 * the parent's array, not something to hand back.
 *
 * Note that procdup() does NOT use this: it calls pmap_useralloc(), giving
 * the vfork child a private copy.  That is deliberate -- see the long note
 * there.  This function exists for the case where sharing really is safe.
 */
pmap_share(ndx, parent)
	int ndx, parent;
{

	if (ndx < 0 || ndx >= NPMAPSLOT || parent < 0 || parent >= NPMAPSLOT)
		return (0);
	if (uwired[parent] != W_OWN && uwired[parent] != W_SHARED)
		return (0);
	if (uwired[ndx] == W_OWN)
		pmap_freepages(ndx);
	upt[ndx] = upt[parent];
	uwired[ndx] = W_SHARED;
	return (1);
}

/*
 * pmap_uload -- point the user window at slot `ndx''s page table.
 *
 * Called from the context switch, before the switch, so the incoming process
 * finds its own memory when it next returns to user mode.
 *
 * This is now one store into the page directory instead of 256 into a page
 * table, which is worth stating because it is a real saving and because it
 * is what the per-slot tables bought.  The TLB still has to be flushed or
 * the old translations stay in force -- that is the failure that looks like
 * "the child sees the parent's memory" even though the table says
 * otherwise.
 *
 * A slot with no table must not keep whoever ran last's, so it gets the
 * identity mapping explicitly.
 */
pmap_uload(ndx)
	int ndx;
{
	extern tlbflush();

	if (ndx < 0 || ndx >= NPMAPSLOT) {
		pmap_uload_identity();
		return;
	}
	if (uwired[ndx] == W_NONE) {
		pmap_uload_identity();
		return;
	}
	{
		register int k;

		for (k = 0; k < NCHUNK; k++)
			IdlePTD[PDX(USER_VA) + k] =
			    (unsigned)&upt[ndx][k * NPTEPG] | PM_V | PM_RW | PM_U;
	}
	pmap_curslot = ndx;
	tlbflush();
}

/*
 * pmap_idle_ndx -- the slot process 0's window lives in, or -1.
 *
 *	PROCESS 0 IS A PROCESS WITH MEMORY, which is what 4.3BSD assumes and
 *	this port used to fake.  Its bootstrap code, its self-test and every
 *	syscall routine it drives directly all read and write USER_VA, and
 *	they used to be given an identity mapping that made USER_VA physical.
 *	That cannot survive a window at 1GB, so process 0 gets a real slot
 *	instead and `pmap_uload_identity()' means "go back to process 0's
 *	window".
 *
 *	Set once, after the pool exists, by pmap_setup_idle().
 */

/*
 * pmap_uload_identity -- put process 0's window back.
 *
 * The state pmap_bootstrap() leaves and the state every slot with no window
 * of its own must fall back to.  A window, once loaded, stays in the page
 * directory until something else is loaded -- and "something else" does not
 * happen for a process with no window, so without this the last process's
 * pages would stay reachable and the kernel could read a dead process's
 * memory through an address it did not check.
 *
 * With no idle slot the window is left with nothing mapped, which is what
 * pmap_bootstrap() does and what an access from a context with no memory at
 * all deserves: a fault.
 */
pmap_uload_identity()
{
	extern tlbflush();
	register int k;

	if (pmap_idle_ndx >= 0 && pmap_idle_ndx < NPMAPSLOT &&
	    uwired[pmap_idle_ndx] == W_OWN && upt[pmap_idle_ndx] != 0) {
		for (k = 0; k < NCHUNK; k++)
			IdlePTD[PDX(USER_VA) + k] =
			    (unsigned)&upt[pmap_idle_ndx][k * NPTEPG] |
			    PM_V | PM_RW | PM_U;
		pmap_curslot = pmap_idle_ndx;
	} else {
		for (k = 0; k < NCHUNK; k++)
			IdlePTD[PDX(USER_VA) + k] = 0;
		pmap_curslot = -1;
	}
	tlbflush();
}

/*
 * pmap_setup_idle -- give process 0 a window with `npg' pages present.
 *
 *	Called once the pool exists.  Returns 0 if it could not, which is a
 *	machine too small to boot usefully rather than an error to paper
 *	over: the boot checks that touch USER_VA then fail and say so.
 */
int
pmap_setup_idle(npg)
	int npg;
{
	register int ndx, i;

	ndx = pmap_freeslot();
	if (ndx < 0)
		return (0);
	if (!pmap_useralloc(ndx))
		return (0);
	pmap_idle_ndx = ndx;
	pmap_uload(ndx);		/* not identity: the slot exists now */
	for (i = 0; i < npg; i++)
		if (pmap_demand(ndx, (unsigned)(USER_VA + i * NBPG)) != 1)
			return (0);
	return (1);
}

/*
 * pmap_slot_phys -- where does address `va' live in slot `ndx''s memory?
 *
 * pmap_va() above answers the same question the other way round: it walks
 * the page directory the CPU is using, so it describes the mapping that is
 * *loaded*.  That is the wrong question to ask about user memory.  What is
 * loaded can be a window belonging to somebody else -- pmap_uload() returns
 * early for a slot with no window of its own and leaves the previous
 * process's window in place -- so a kernel routine asking pmap_va() about a
 * user address it has just computed can be told about a different process's
 * page and never know.
 *
 * This answers from the slot instead: upt[ndx] is that slot's own page
 * table, and the entry for the address says whether there is a page there.
 * A slot with no window has no user memory, so there is nothing to resolve
 * and the answer is failure -- not the identity mapping that bootstrap
 * happened to leave behind, which is nobody's memory.
 *
 * The caller supplies the slot because this file has no business knowing
 * what a process is; physaddr() in Locore.c does that part, from
 * u.u_procp->p_ndx.
 *
 * Returns the physical address, or (unsigned)-1 when the address is not in
 * the slot's memory.  Callers test it with `(int)... < 0', because a
 * physical address of 0 is a real address and cannot be the error value.
 */
unsigned
pmap_slot_phys(ndx, va)
	int ndx;
	unsigned va;
{
	register unsigned pte;

	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);
	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (-1);
	/*
	 * A slot with no window has no memory, so there is no physical
	 * address to give.  This used to return `va' itself, because the
	 * identity fallback mapped USER_VA onto physical USER_VA; the window
	 * is at 1GB now and there is no such page.  Answering -1 is also the
	 * truthful answer: a process without a window cannot read or write
	 * user memory, and a caller that believed otherwise would be handed
	 * a physical address that is not that process's.
	 */
	if (uwired[ndx] == W_NONE)
		return (-1);

	/*
	 * Otherwise the answer comes from the SLOT's own table, not from
	 * whatever is loaded.  That distinction is now exact: each slot has
	 * a table of its own, so there is no longer any doubt about which
	 * table describes this process.
	 *
	 * A page that is not present has no physical address, and the caller
	 * must be told so rather than handed a wrong one.  A kernel routine
	 * reaching into user space faults the page in first (uptouch, below).
	 */
	pte = upt[ndx][UPTX(va)];
	if (!(pte & PM_V))
		return (-1);
	return ((pte & ~PGOFSET) + (va & PGOFSET));
}

/*
 * pmap_oomnote -- record that the MACHINE failed to produce a page.
 *
 *	Every place in this file where a fault cannot be served for want of
 *	memory calls this, so the failure is recorded once and reported once.
 *	`faultkind = 3' is the record: trap.c has the u area and turns it into
 *	"pid N: killed -- out of memory" plus a SIGKILL, which is a different
 *	ending from the SIGSEGV a bad address earns.
 *
 *	The report is bounded because these arrive in bursts -- a machine in a
 *	death spiral faults thousands of times a second -- and the budget has
 *	to be SHARED between the paths.  A counter per call site is a slower
 *	way of drowning the log: each site would spend its own eight lines.
 *
 *	Oomtest is what made the sharing necessary.  With only one path
 *	reporting, a run could kill four children -- all of them signal 11,
 *	all of them silent -- while the log showed nothing, and the same run
 *	repeated a minute later reported two.  Which path a dying process took
 *	was a matter of whether the page it faulted had ever been swapped.
 */
static
pmap_oomnote(va)
	unsigned va;
{
	static int oomreported;
	static int oomreport;

	faultkind = 3;
	if (oomreported < 8) {
		oomreported++;
		printf("no frame for address %x (free %d, swap %d)\n",
		    va, pmap_freecount(), swapnpages);
		/*
		 *	The census says WHERE the memory went: present,
		 *	reclaimed, swapped, shared.  A pool that drains with
		 *	few present pages is a leak; one that drains with many
		 *	is simply full.
		 *
		 *	ONCE, though, and the reason is not economy.  A census
		 *	is seven lines and one of them is printed PER SLOT, so
		 *	it runs to several hundred bytes; /dev/klog is a
		 *	4072-byte ring.  Eight of them wrap it -- and wrapping
		 *	it evicts the "pid N: killed -- out of memory" lines
		 *	trap.c prints, which are the lines oomtest exists to
		 *	find.  The diagnostic was erasing itself: measured as
		 *	four children dead of SIGKILL and KLOG-HITS 0, on a
		 *	run where the same four children each dumped a census.
		 *
		 *	A snapshot of where the memory went is most
		 *	informative the first time; the sharing of one budget
		 *	across every call site is what keeps the ring intact,
		 *	and pmap_censusnote() says why.
		 */
		pmap_censusnote();
		/*
		 *	AND WHAT RECLAIM COST, cumulative, here at the point the
		 *	machine has actually run out -- the only moment the totals
		 *	mean anything.  A user program cannot ask (it is ring 3
		 *	and these are kernel symbols), so the kernel says it.
		 *
		 *	One line, and it answers the question VMWRAPPLAN.md
		 *	leaves open: entries examined per frame freed decides
		 *	whether a frame-first blind evictor is worth building.
		 */
		if (oomreport++ == 0) {
			unsigned sc, cl, bl;

			(void)pmap_reclaimreport(&sc, &cl, &bl);
			{
				extern int swapused();

				extern int swpasyncwrites, swpwaits;

				{
					extern int pageoutticks;

					printf("reclaim: scanned %d freed %d %d fails %d per-frame %d\n",
					    (int)sc, (int)cl, (int)bl,
					    (int)cnt.v_evfail,
					    (cl + bl) ? (int)(sc / (cl+bl)) : 0);
					printf("reclaim: swapused %d async %d waits %d daemon %d\n",
					    swapused(), swpasyncwrites, swpwaits,
					    pageoutticks);
				}
			}
		}
	}
}

/*
 * pmap_demand -- make the page holding `va' present, zero-filled.
 *
 *	This is demand paging for ANONYMOUS memory: BSS, the stack, and
 *	anything else a program grows into.  A file-backed page is handled by
 *	the two fill-on-demand paths this function dispatches to --
 *	pmap_datafault() for PM_DFOD (initialised data, read from the
 *	executable) and pmap_textfault() for PM_FOD (shared text, read from
 *	the inode).
 *
 *	The comment here used to end "A file-backed page needs the inode and
 *	is not done here yet", which read as a gap and had been a real one;
 *	the dispatch below is what closed it.
 *
 *	Returns 1 if the page is present afterwards -- whether because it
 *	already was or because it has just been made so -- and 0 if it could
 *	not be, which the caller turns into SIGSEGV.  Answering 1 for a page
 *	that was already there matters: the caller may be a fault that is a
 *	protection fault, and this must not claim to have fixed it.
 */
pmap_demand(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, *to;
	register int pa, k;

	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (0);
	/*
	 * A slot with no window has nothing to demand a page INTO.  This
	 * used to answer 1, because such a slot was mapped to itself and its
	 * pages were "already present"; with the window at 1GB that is not
	 * true and answering 1 would report success for a page that does not
	 * exist.  The boot self-test that called exec_load() from process 0
	 * now loads a window first, which is what a real exec does.
	 *
	 * A vfork child (W_SHARED) still answers 1: it has the parent's
	 * table, so a demand into it is the parent's business.
	 */
	if (uwired[ndx] == W_NONE)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);
	if (tp[UPTX(va)] & PM_V)
		return (1);

	/*
	 *	A DATA page that was named at exec time and never read.  Same
	 *	idea as the text case below, but the page is private: what comes
	 *	back is this process's own copy, writable.
	 */
	if (tp[UPTX(va)] & PM_DFOD)
		return (pmap_datafault(ndx, va));

	/*
	 *	A text page that was given back and must be read from its file.
	 *	4.3BSD's fill-on-demand pte; see pmap_textfault().
	 */
	if (tp[UPTX(va)] & PM_FOD)
		return (pmap_textfault(ndx, va));

	/*
	 *	A swapped page: the contents are on disk and the entry holds the
	 *	slot.  Allocate a frame, read the page back into it, free the
	 *	slot.  This must NOT zero the page -- that would turn every
	 *	swapped page into BSS.
	 */
	/*
	 *	A page the clock hand invalidated: the frame is still ours and
	 *	still holds the contents, so this is a re-validation and not an
	 *	allocation.  Getting this wrong -- falling through to the
	 *	allocation below -- would hand the process a zeroed page where
	 *	its data used to be: silent corruption rather than a crash, so
	 *	it is tested first.
	 */
	if (tp[UPTX(va)] & PM_REC) {
		pa = btoc(tp[UPTX(va)] & ~PGOFSET);
		tp[UPTX(va)] = ctob(pa) | PM_V | PM_RW | PM_U;
		/*
		 *	The clock hand invalidated it and nobody touched it, so
		 *	the frame still holds the contents: a RECLAIM, and a
		 *	minor fault.  Upstream's v_pgrec.
		 */
		cnt.v_pgrec++;
		cnt.v_faults++;
		faultkind = 0;
		tlbflush();
		return (1);
	}

	if (tp[UPTX(va)] & PM_SWP) {
		register int slot, err;

		slot = PM_SWPSLOT(tp[UPTX(va)]);
		pa = pmap_alloc(1);
		if (pa == 0)
			pa = pmap_getframe();
		if (pa == 0) {
			/*
			 *	The page is on the swap device and there is no
			 *	frame to read it back into.  That is the same
			 *	machine failure as a fault on a page that was
			 *	never present, and it used to be reported as
			 *	nothing: faultkind stayed 0, trap.c read that as
			 *	a bad address, and the process died of SIGSEGV
			 *	with /dev/klog silent.
			 *
			 *	This is the path that made oomtest intermittent
			 *	-- four children dead of signal 11 and no
			 *	message, while children that faulted a fresh
			 *	page got one.  A process under pressure faults
			 *	its own evicted pages first, so this is the
			 *	COMMON ending, not the rare one.
			 */
			pmap_oomnote(va);
			return (0);
		}
		/*
		 *	WAIT FOR AN IN-FLIGHT WRITE FIRST.
		 *
		 *	The clock now writes asynchronously, so a slot can be
		 *	handed back to this process microseconds after the
		 *	eviction that filled it -- and reading it then would
		 *	return whatever part of the page the drive had managed
		 *	to write.  swapquiesce() sleeps until the interrupt
		 *	that settles the slot, and returns EIO if that write
		 *	failed, which is a device error rather than a shortage.
		 */
		err = swapquiesce(slot);
		if (err == 0)
			err = swap(slot, (unsigned)ctob(pa), 1);
		if (err != 0) {
			/*
			 *	A device error, not a shortage: a frame was
			 *	found and the read still failed.  Deliberately
			 *	NOT recorded as out of memory -- telling the
			 *	user the machine ran out when the disk answered
			 *	wrongly would send them after the wrong thing.
			 *	The process gets SIGSEGV, which is what an
			 *	unreadable page is.
			 */
			printf("pmap_demand: read of slot %d to pa %x: %d\n",
			    slot, ctob(pa), err);
			(void) pmap_pageput(pa);	/* counted by the allocation */
			return (0);
		}
		swapfree(slot);
		tp[UPTX(va)] = ctob(pa) | PM_V | PM_RW | PM_U;
		upages[ndx]++;
		/*
		 *	A REAL read from the swap device: pgin/pgpgin/pswpin and
		 *	a MAJOR fault.  This is the counter that makes a
		 *	pressure test able to tell "it was evicted and came
		 *	back" from "it never left", which is the difference
		 *	between evidence and a checksum.
		 */
		cnt.v_pgin++;
		cnt.v_pgpgin++;
		cnt.v_pswpin++;
		cnt.v_faults++;
		faultkind = 1;
		tlbflush();
		return (1);
	}

	pa = pmap_alloc(1);
	/*
	 *	Out of frames: try to make one by evicting somebody's page.
	 *	With no swap device pmap_evictsome() cannot help and this is the
	 *	same failure as before -- which is why the machine behaves
	 *	identically when there is no swap partition.
	 */
	/*
	 *	Out of frames.  Run the clock hand FIRST, while the pool is
	 *	below lotsfree: it invalidates and only takes what stayed
	 *	untouched, so a page in active use is left alone.  pmap_evict-
	 *	some() is the last resort -- it takes the first eligible page
	 *	it finds, which is what turns a tight machine into a thrashing
	 *	one.
	 */
	if (pa == 0)
		pa = pmap_getframe();
	if (pa == 0) {
		/*
		 *	A fault that no amount of paging can serve.
		 *
		 *	This used to print once per boot, behind a static flag of
		 *	its own, and the line named a page-table slot
		 *	("ndx 14 va 269a6fc") rather than a process.  Measured
		 *	with oomtest: two children were killed for want of
		 *	memory, /dev/klog contained nothing at all about it --
		 *	one had been lost to the flag, and neither was
		 *	identifiable.
		 *
		 *	Now the failure is RECORDED so that trap.c -- which has
		 *	the u area and so can name a process -- can say what
		 *	happened and who it happened to.  pmap.c deliberately
		 *	has no `u' area, which is why the record is a shared
		 *	faultkind rather than a message printed here.
		 */
		pmap_oomnote(va);
		return (0);
	}
	/*
	 * Zeroed, because an anonymous page must read as zero the first time
	 * it is touched -- that is what a fresh BSS and a fresh stack are.
	 * The page came out of the pool holding whatever the last owner left.
	 */
	to = (unsigned *)ctob(pa);
	for (k = 0; k < NBPG / sizeof (int); k++)
		to[k] = 0;

	tp[UPTX(va)] = ctob(pa) | PM_V | PM_RW | PM_U;
	pmap_settype(pa, FR_DATA, ndx);
	upages[ndx]++;
	/*
	 *	Instrumentation, on the transition rather than on the reader's
	 *	schedule.  v_zfod/v_nzfod are upstream's "filled on demand with
	 *	zeros" pair, v_faults is the total, and this is a MINOR fault:
	 *	no I/O, so it costs the process ru_minflt and not ru_majflt.
	 */
	cnt.v_zfod++;
	cnt.v_nzfod++;
	cnt.v_faults++;
	faultkind = 0;
	tlbflush();
	/*
	 *	Flushed UNCONDITIONALLY, and that is a correctness requirement
	 *	rather than caution.
	 *
	 *	This used to flush only when pmap_curslot said the slot's table
	 *	was the loaded one, on the reasoning that a switch flushes for
	 *	everybody else.  If that bookkeeping is ever wrong -- and it is
	 *	one integer maintained in two places -- the CPU keeps the
	 *	ABSENT translation cached, faults again, is told "already
	 *	present" by the entry now in the table, returns, and faults
	 *	once more: an unbounded loop with no output at all.
	 *
	 *	Measured: `tip' said "connected" and the machine stopped,
	 *	with no panic, no trap and no fault report -- which is what a
	 *	silent loop looks like from outside.
	 *
	 *	The cost of flushing when it was not needed is one invlpg per
	 *	demand fault, against a fault that already costs far more.
	 */
	return (1);
}

/*
 * ---------------------------------------------------------------------
 * Shared read-only text.
 *
 *	Two processes running the same program should map the SAME physical
 *	pages of its text.  Until now each exec read the file into fresh
 *	pages of its own, so `sh' and everything it ran cost a private copy
 *	of every binary's text -- and `cc' running cpp, ccom, as and ld in
 *	sequence allocated and then discarded four text images per
 *	translation unit.
 *
 *	The table below is keyed by what identifies the bytes: the inode,
 *	and the offset in the file.  An entry owns one physical page and
 *	counts how many page tables name it.  exec asks for a page; the
 *	first asker reads the file, later ones just get the same page mapped
 *	read-only.  When the count reaches zero the page goes back to the
 *	pool and the entry is freed.
 *
 *	Soundness rests on the reference counts added for copy-on-write:
 *	pmap_pageput() already gives a page back only at zero, so the table
 *	does not need to track owners -- it needs only to be told when one of
 *	its pages is no longer wanted (pmap_textput), so it can drop the
 *	entry.
 *
 *	Read-only is enforced by the hardware: the entry is mapped without
 *	PM_RW, so a write to text takes a protection fault and the process
 *	gets SIGSEGV.  That is 4.3BSD's behaviour and it is why the kernel
 *	must never copyout() into text -- and why pmap_writable() only ever
 *	touches PM_COW entries.
 */
#define	NTEXTPAGE	512

/*
 *	A free entry used to be marked by tp_dev == 0, and that is wrong: a
 *	device number of 0 is legal, and it is what the ROOT FILESYSTEM has.
 *	Every text page read from the root device therefore looked like a
 *	free slot.  tp_inuse is the marker; tp_dev is just a value.
 */
struct textpage {
	int	tp_inuse;	/* 1 if this entry is in use */
	int	tp_dev;		/* device */
	long	tp_ino;		/* inode number */
	long	tp_off;		/* offset in the file, PAGE-ALIGNED */
	int	tp_pa;		/* physical click, or 0 if the page is not in */
	int	tp_refs;	/* how many page tables NAME it */
	/*
	 *	tp_present -- how many of those mappings actually HOLD the frame.
	 *
	 *	DIFFERENT FROM tp_refs, and the difference is the whole point of
	 *	fill-on-demand: a mapping whose pte names the page without a
	 *	frame (PM_FOD) counts in tp_refs and not here.  So
	 *	tp_present is the text half of pfree_ref[] -- the number of
	 *	references the frame itself carries -- and the invariant that
	 *	matters is tp_present == pmap_pagerefs(tp_pa) whenever the page
	 *	is resident.
	 *
	 *	ADDED BECAUSE THE INVARIANT CHECK WAS GUESSING.  For years
	 *	pmap_pageput() reported
	 *
	 *	    pmap_pageput: 374 freed with 1 text refs
	 *
	 *	on a strict-386 boot, every run, and it read as a corruption.
	 *	Counting the real mappings when it fired settled it:
	 *
	 *	    TEXTDIAG click 374 tp_refs 1 present 0 fod 1
	 *
	 *	-- ZERO mappings held that frame, one fill-on-demand mapping
	 *	named it, and tp_refs 1 was exactly right.  The check was
	 *	reading tp_refs as a frame count, which it is not, and firing
	 *	on a state the design intends.  With tp_present the check can
	 *	ask the real question for the price of one integer.
	 */
	int	tp_present;	/* how many of them HOLD the frame */
	int	tp_dead;	/* purged: never found again, still settling */
	int	tp_len;		/* valid bytes in the page (last page may be short) */
	struct	text *tp_text;	/* the text segment, for its inode */
};

static struct textpage textpage[NTEXTPAGE];

/*
 * pmap_textfind -- the entry for (dev, ino, off), or 0.
 */
static struct textpage *
pmap_textfind(dev, ino, off)
	int dev;
	long ino, off;
{
	register struct textpage *t;

	for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
		if (t->tp_inuse && !t->tp_dead && t->tp_dev == dev
		    && t->tp_ino == ino && t->tp_off == off)
			return (t);
	return ((struct textpage *)0);
}

/*
 * pmap_textpurge -- forget the cached text of one inode.
 *
 *	THE BUG THIS EXISTS FOR: the text table is keyed by (device, inode,
 *	page offset) and nothing else.  An inode number is reused the moment
 *	a file is deleted, and rewriting a file in place keeps both the inode
 *	and the offsets.  So without this, writing a new /bin/cat over an old
 *	one and exec'ing it runs the OLD PROGRAM -- every page the table
 *	still has is served from cache, and the only pages that come from the
 *	file are the ones nobody happened to exec recently.
 *
 *	4.3BSD has exactly this problem and this is exactly its answer:
 *	munhash() is called from itrunc() as each block is freed, and
 *	mpurge() when a mount goes away.  Neither name survives here -- there
 *	is no page cache of which a block could be hashed -- but the event
 *	being reported is the same one, so it is reported to this table.
 *
 *	A page already mapped stays mapped.  Upstream cannot do better
 *	either: a process executing the old text keeps executing it, and
 *	that is the behaviour every Unix has.  What must not happen is a
 *	FUTURE exec finding the stale page, and that is what the retired
 *	entry guarantees -- pmap_textfind() no longer matches it.  The frames
 *	themselves are freed by pmap_textput() when the last mapper goes
 *	away, which still works because the entry keeps its tp_pa.
 *
 *	ino == 0 means every inode on that device.
 */
pmap_textpurge(dev, ino)
	int dev;
	long ino;
{
	register struct textpage *t;

	if (dev == 0)
		return;
	for (t = textpage; t < &textpage[NTEXTPAGE]; t++) {
		if (!t->tp_inuse || t->tp_dev != dev)
			continue;
		if (ino != 0 && t->tp_ino != ino)
			continue;
		if (t->tp_dead)
			continue;
		if (t->tp_refs <= 0) {
			/*
			 *	Nobody maps it: the page goes back now and
			 *	the entry is reusable.
			 */
			(void) pmap_pageput(t->tp_pa);
			t->tp_inuse = 0;
			t->tp_dev = 0;
			t->tp_ino = 0;
			t->tp_off = 0;
			t->tp_pa = 0;
			t->tp_refs = 0;
			continue;
		}
		/*
		 *	Still mapped.  Retire the entry -- tp_dead keeps
		 *	pmap_textfind() from ever matching it again -- while
		 *	leaving the page, the device and the count for
		 *	pmap_textput() to settle when the last mapper goes.
		 *
		 *	A flag, not a magic device number: the self-test uses
		 *	dev -1 as "an inode no real file has", so any sentinel
		 *	in tp_dev can collide with a legal value.
		 */
		t->tp_dead = 1;
	}
}

/*
 * pmap_textmap -- map the text page at (dev, ino, off) into slot `ndx' at
 * `va', read-only.
 *
 *	Returns the physical click, already mapped, or -1.  When the caller
 *	gets back a page it has never seen before it must fill it from the
 *	file; *fresh says which.  Filling it here would need namei and
 *	searching, and this file has no business doing I/O.
 */
int
pmap_textmap(ndx, va, dev, ino, off, len, fresh, xp)
	int ndx;
	unsigned va;
	int dev, len, *fresh;
	long ino, off;
	struct text *xp;
{
	extern tlbflush();
	register struct textpage *t;
	register unsigned *tp;
	register int pa;

	*fresh = 0;
	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (-1);
	tp = upt[ndx];
	if (tp == 0)
		return (-1);
	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);

	t = pmap_textfind(dev, ino, off);
	if (t != (struct textpage *)0) {
		if (t->tp_text == 0)
			t->tp_text = xp;
		if (t->tp_len == 0)
			t->tp_len = len;

		/*
		 *	Known to the table but NOT IN MEMORY -- the segment's
		 *	pages were given back, or the swapper took this one.
		 *	The frame has to be found again and the caller has to
		 *	read the file into it, which is what *fresh says.
		 */
		if (t->tp_pa == 0) {
			pa = pmap_alloc(1);
			if (pa == 0)
				return (-1);
			t->tp_pa = pa;
			/*
			 *	ONE REFERENCE, for THIS mapping.  Existing
			 *	mappings of the page are fill-on-demand -- they
			 *	were counted in tp_refs when they were made and
			 *	they have no frame -- so they neither need nor
			 *	may take a reference here.
			 *
			 *	The invariant that makes this exact, and that
			 *	pmap_textput() maintains: tp_pa != 0 means the
			 *	frame is valid and holds one reference per
			 *	mapping that is PRESENT; tp_pa == 0 means there
			 *	is no frame and every mapping is fill-on-demand.
			 *	Taking a reference for the fill-on-demand ones
			 *	too would leak the frame for ever, because
			 *	releasing a fill-on-demand mapping does not
			 *	release a frame.
			 */
			t->tp_refs++;
			t->tp_present = 1;
			tp[UPTX(va)] = ctob(pa) | PM_V | PM_U | PM_TXT;
			tlbflush();
			*fresh = 1;
			return (pa);
		}

		/*
		 * In memory.  One more table names it, mapped without PM_RW
		 * so a write faults.
		 */
		pmap_pageincref(t->tp_pa);
		t->tp_refs++;
		t->tp_present++;
		tp[UPTX(va)] = ctob(t->tp_pa) | PM_V | PM_U | PM_TXT;
		tlbflush();
		return (t->tp_pa);
	}

	/*
	 * A new one.  Find a free entry, allocate the page, and record it
	 * BEFORE the caller fills it -- the caller may fault or fail, and an
	 * entry that is in the table with refs 1 is easier to reason about
	 * than a page nobody owns.
	 */
	for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
		if (!t->tp_inuse)
			break;
	if (t == &textpage[NTEXTPAGE]) {
		printf("pmap_textmap: text table full\n");
		return (-1);
	}
	pa = pmap_alloc(1);
	if (pa == 0)
		return (-1);

	t->tp_inuse = 1;
	t->tp_dev = dev;
	t->tp_ino = ino;
	t->tp_off = off;
	t->tp_pa = pa;
	t->tp_refs = 1;
	t->tp_present = 1;
	t->tp_len = len;
	pmap_settype(pa, FR_TEXT, -1);
	t->tp_text = xp;
	t->tp_dead = 0;
	tp[UPTX(va)] = ctob(pa) | PM_V | PM_U | PM_TXT;
	tlbflush();
	*fresh = 1;
	return (pa);
}

/*
 * pmap_textput -- one table has stopped naming the text page at `pa'.
 *
 *	Called from pmap_freepages() when an entry with PM_TXT goes away.
 *	The page comes back to the pool only when its count reaches zero,
 *	which pmap_pageput() enforces; what this adds is dropping the table
 *	entry so a later exec re-reads the file instead of mapping a page
 *	that has been reused.
 */
pmap_textput(pa)
	int pa;
{
	register struct textpage *t;

	for (t = textpage; t < &textpage[NTEXTPAGE]; t++) {
		/*
		 *	A PURGED entry must still be found here.  pmap_textpurge
		 *	marks it so that nothing finds it AGAIN -- a later exec
		 *	must read the file rather than be handed the old page --
		 *	but the mappings it already has still have to be
		 *	settled, and this is the only place that can happen.
		 *
		 *	Excluding dead entries left them holding their frame for
		 *	ever with a count that described nothing, so the frame
		 *	was later freed out from under a stale entry:
		 *
		 *	    pmap_pageput: 3fc freed with 1 text refs
		 *
		 *	and a subsequent textput could match that stale entry and
		 *	corrupt the count of whatever page had been given the
		 *	frame in the meantime.
		 */
		if (t->tp_inuse && t->tp_pa == pa) {
			/*
			 *	THIS MAPPING WAS PRESENT -- that is what the
			 *	caller releasing a PM_V|PM_TXT entry means -- so
			 *	both counts move down: the mapping is gone, and
			 *	with it one of the frame's references.
			 */
			if (t->tp_refs > 0)
				--t->tp_refs;
			if (t->tp_present > 0)
				--t->tp_present;
			/*
			 *	If this released the last reference to the
			 *	FRAME, the entry must stop naming it.  Leaving
			 *	tp_pa set with the frame back in the pool is how
			 *	a later fault would map somebody else's page as
			 *	executable code -- and how the second of two
			 *	mappings could end up naming a recycled frame.
			 *
			 *	THE TEST IS tp_present, NOT tp_refs.  It used to
			 *	read `t->tp_refs > 0', which is the mapping
			 *	count: with one fill-on-demand mapping left over,
			 *	that stayed 1 and the entry kept naming a frame
			 *	the pool had just taken back.  Every such case
			 *	printed
			 *
			 *	    pmap_pageput: 374 freed with 1 text refs
			 *
			 *	and the entry then leaked, because nothing would
			 *	ever find it again with a stale tp_pa.  The
			 *	guest-side count proved it: present 0, fod 1.
			 *
			 *	The entry itself can survive: remaining
			 *	mappings are fill-on-demand and will read the
			 *	file again.
			 */
			if (pmap_pageput(pa) && t->tp_present == 0)
				t->tp_pa = 0;
			if (t->tp_refs <= 0) {
				t->tp_dead = 0;
				t->tp_inuse = 0;
				t->tp_dev = 0;
				t->tp_ino = 0;
				t->tp_off = 0;
				t->tp_pa = 0;
				t->tp_refs = 0;
				t->tp_present = 0;
			}
			return;
		}
	}
	(void) pmap_pageput(pa);
}

/*
 * pmap_textincrefidx -- one more page table names text entry `idx'.
 *
 *	For a fill-on-demand entry there is no frame to take a reference on,
 *	so the only thing that moves is the count.  Its counterpart is
 *	pmap_textdropref().
 */
void
pmap_textincrefidx(idx)
	int idx;
{

	if (idx < 0 || idx >= NTEXTPAGE)
		return;
	if (!textpage[idx].tp_inuse) {
		printf("pmap_textincrefidx: stale index %d\n", idx);
		return;
	}
	textpage[idx].tp_refs++;
}

/*
 * pmap_textincref -- another page table now names this text page.
 *
 *	The counterpart of pmap_textput(), for the paths that duplicate a
 *	window instead of mapping a page from the table.  Two counts move
 *	with a mapping and they are not the same count: pfree_ref counts
 *	frames named, which pmap_pageincref() handles, and tp_refs counts
 *	the mappings THIS TABLE knows about.
 *
 *	Missing this is what made a frame reachable for free-while-mapped:
 *	fork shared a text entry and bumped the frame's count but not the
 *	table's, so tp_refs said "one mapping" for two processes, and the
 *	first of them to exit released the frame the other was executing.
 *	Measured with an assertion in pmap_pageput:
 *
 *		PAGEPUT: freeing 4fa, still mapped as text
 */
pmap_textincref(pa)
	int pa;
{
	register struct textpage *t;

	for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
		if (t->tp_inuse && !t->tp_dead && t->tp_pa == pa) {
			t->tp_refs++;
			t->tp_present++;
			return;
		}
}

/*
 * pmap_textdropref -- one page table has stopped naming text entry `idx'.
 *
 *	For a FILL-ON-DEMAND entry there is no frame to give back, so the
 *	mapping's departure is a count and nothing else.  When the count
 *	reaches zero the entry goes: it holds no memory, and keeping it would
 *	fill the table with names for pages nobody maps.
 */
static void
pmap_textdropref(idx)
	int idx;
{

	if (idx < 0 || idx >= NTEXTPAGE)
		return;
	if (!textpage[idx].tp_inuse) {
		printf("pmap_textdropref: stale index %d\n", idx);
		return;
	}
	if (--textpage[idx].tp_refs > 0)
		return;
	textpage[idx].tp_inuse = 0;
	textpage[idx].tp_dev = 0;
	textpage[idx].tp_ino = 0;
	textpage[idx].tp_off = 0;
	textpage[idx].tp_pa = 0;
	textpage[idx].tp_refs = 0;
	textpage[idx].tp_len = 0;
	textpage[idx].tp_text = 0;
	textpage[idx].tp_dead = 0;
}

/*
 * pmap_slotentry -- the raw page-table entry for `va' in slot `ndx'.
 *
 *	For the self-tests, when the question is "is there any mapping here
 *	at all" -- a fill-on-demand entry is absent to the CPU, so
 *	pmap_slot_phys() says no for a page that IS correctly named.
 *	0xffffffff means "no such slot or address".
 */
unsigned
pmap_slotentry(ndx, va)
	int ndx;
	unsigned va;
{

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0xffffffff);
	if (upt[ndx] == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0xffffffff);
	return (upt[ndx][UPTX(va)]);
}

/*
 * pmap_isfod -- is this address a text page waiting to be read back?
 *
 *	The question the eviction test needs to ask, without the test knowing
 *	which bits encode it -- the pte layout is this file's business, and a
 *	test that hardcoded 0x810 would pass on a machine with a different
 *	encoding and mean nothing.
 */
int
pmap_isfod(ndx, va)
	int ndx;
	unsigned va;
{

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	if (upt[ndx] == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	return ((upt[ndx][UPTX(va)] & (PM_FOD|PM_TXT|PM_V)) ==
	    (PM_FOD|PM_TXT));
}

/*
 * pmap_mapdev -- put a device's page at `va' in slot `ndx'.
 *
 *	This is what mmap(2) needs and nothing else did: a mapping whose
 *	frame is not the pool's.  The pte is built by hand, marked PM_DEV so
 *	every release path leaves the frame alone, and given the user and
 *	write bits the caller asked for.
 *
 *	4.3BSD's equivalent is the loop at the end of smmap() in kern_mman.c,
 *	which writes *(int *)pte = pm and pg_pfnum = the device's page.  The
 *	difference is where the frame comes from: there the pte's frame field
 *	is set directly, here the mapping has to go through this table
 *	because a slot's table is the only one the CPU reads.
 *
 *	`writable' sets PM_RW and the mapping permits writes; leaving it 0
 *	leaves PM_RW clear, and a write then faults and takes SIGSEGV, which
 *	is what PROT_READ means.  mmap(2) passes `(prot & PROT_WRITE) != 0'.
 *
 *	THE PARAMETER USED TO BE CALLED `wprot', AND THAT NAME WAS A TRAP.
 *	It read as "write-protect", so the obvious call `pmap_mapdev(...,
 *	1)' looked like "make it read-only" and did the opposite.  A
 *	self-test written on that reading failed at "a write was allowed
 *	through a read-only mapping" and sent its author into the page
 *	tables looking for a useracc() bug that was not there.  The name is
 *	the contract here, so it says what the flag does.
 *
 *	Returns 0, or -1 if the slot has no window to put it in.
 */
int
pmap_mapdev(ndx, va, pa, writable)
	int ndx;
	unsigned va;
	int pa, writable;
{
	extern tlbflush();
	register unsigned *tp, e;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (-1);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);
	e = tp[UPTX(va)];
	/*
	 *	Something else may be mapped here already.  Releasing it is
	 *	the caller's business -- munmap() first -- so this refuses
	 *	rather than quietly freeing a page the process still thinks
	 *	it owns.
	 */
	if (e != 0)
		return (-1);
	tp[UPTX(va)] = (unsigned)pa | PM_V | PM_U | PM_DEV |
	    (writable ? PM_RW : 0);
	tlbflush();
	return (0);
}

/*
 * pmap_unmapdev -- take a device mapping away.
 *
 *	The pte becomes absent, which for this port means demand-zero on the
 *	next touch: the address stays inside the process's window, so a later
 *	read gets a fresh zero page rather than a fault.  That is the same
 *	answer 4.3BSD's munmap() gives -- it rewrites the pte as PG_UW|PG_FOD
 *	with PG_FZERO, "an anonymous page waiting to be filled".
 *
 *	Returns 0, or -1 if there was no device mapping there.
 */
int
pmap_unmapdev(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, e;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (-1);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);
	e = tp[UPTX(va)];
	if (!(e & PM_V) || !(e & PM_DEV))
		return (-1);
	tp[UPTX(va)] = 0;
	tlbflush();
	return (0);
}

/*
 * pmap_datafod -- name a page of initialised data without reading it.
 *
 *	The data half of fill-on-demand, called from exec_load() where 4.3BSD's
 *	vinifod() names PG_FTEXT data pages.  Nothing is allocated and nothing
 *	is read: the first touch reads the file, and a program that never
 *	touches its data never pays for it.  ccom carries 276KB of BSS and arm
 *	of initialised tables a debugger would never look at; neither is read.
 *
 *	The whole segment is described on every call rather than once before
 *	the loop, because the pte is the only thing that must be exact -- a
 *	name that disagrees with the others would read the wrong page, and that
 *	is silent corruption rather than a crash.
 *
 *	Returns 0, or -1 if the process has no window of its own (process 0 and
 *	the boot self-tests, which map through the identity table and must keep
 *	the eager path).
 */
int
pmap_datafod(ndx, va, page, base, end, xp)
	int ndx;
	unsigned va;
	int page;
	long base, end;
	struct text *xp;
{
	extern tlbflush();
	register unsigned *tp;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (-1);
	tp = upt[ndx];
	if (tp == 0)
		return (-1);
	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);
	if (page < 0 || page >= NUSRPTE)
		return (-1);
	dfbase[ndx] = base;
	dfend[ndx] = end;
	dftext[ndx] = xp;
	tp[UPTX(va)] = ((unsigned)page << 12) | PM_DFOD;
	tlbflush();
	return (0);
}

/*
 * pmap_datafault -- read a named data page in.
 *
 *	PM_DFOD resolved: allocate a frame, read the segment's bytes into it,
 *	and make the entry an ordinary private writable page.  From then on
 *	nothing distinguishes it from a BSS page -- which is right, because
 *	after the first touch the data is this process's own.
 *
 *	The frame is ZEROED before the read.  The last page of a segment is
 *	usually short, and the bytes past the end of the data are part of the
 *	page the program can still address; letting the previous owner's
 *	contents show through there would make a program's behaviour depend on
 *	what ran before it.  exec_load()'s eager path zeroes for the same
 *	reason, through pmap_demand().
 *
 *	Returns 1 if the fault is resolved, 0 if it is not a data fault at all.
 */
int
pmap_datafault(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	extern int textreadpage();
	register unsigned *tp;
	register int pa, k, page;
	register unsigned *to;
	long off, len;
	struct text *xp;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	page = PM_DFPAGE(tp[UPTX(va)]);
	off = dfbase[ndx] + (long)page * NBPG;
	len = dfend[ndx] - (long)page * NBPG;
	xp = dftext[ndx];
	if (xp == (struct text *)0 || xp->x_iptr == (struct inode *)0 ||
	    len <= 0)
		return (0);
	if (len > NBPG)
		len = NBPG;

	pa = pmap_alloc(1);
	/*
	 *	Out of frames.  Run the clock hand FIRST, while the pool is
	 *	below lotsfree: it invalidates and only takes what stayed
	 *	untouched, so a page in active use is left alone.  pmap_evict-
	 *	some() is the last resort -- it takes the first eligible page
	 *	it finds, which is what turns a tight machine into a thrashing
	 *	one.
	 */
	if (pa == 0)
		pa = pmap_getframe();
	if (pa == 0) {
		/*
		 *	Out of memory with nothing to evict.  This is a
		 *	SIGSEGV for the faulting program, and saying so once is
		 *	worth more than a silent death: it is the failure mode
		 *	a program can do nothing about.
		 */
		/*
		 *	No `u' here: pmap.c does not include user.h, and the
		 *	slot is enough to identify the process that faulted.
		 */
		printf("pmap_datafault: no frame, slot %d va %x\n",
		    ndx, va);
		return (0);
	}
	to = (unsigned *)ctob(pa);
	for (k = 0; k < NBPG / sizeof (int); k++)
		to[k] = 0;
	if (textreadpage(xp, off, (int)len, (unsigned)ctob(pa)) != 0) {
		/*
		 *	textreadpage() has left its reason in u.u_error, which
		 *	this file cannot clear without including user.h.  It
		 *	does not need to: the answer to a fault is the return
		 *	value, and u.u_error is reset at the next syscall
		 *	entry.
		 */
		printf("pmap_datafault: read failed, slot %d va %x off %d\n",
		    ndx, va, off);
		/*
		 *	pmap_pageput, not pmap_free: the allocation counted
		 *	this frame, so the release has to uncount it.  A bare
		 *	pmap_free leaves pfree_ref at 1 for a frame that is
		 *	back in the pool, and a later put on a stale mapping
		 *	of it then frees it twice.
		 */
		(void) pmap_pageput(pa);
		return (0);
	}
	tp[UPTX(va)] = ctob(pa) | PM_V | PM_RW | PM_U;
	pmap_settype(pa, FR_DFOD, ndx);
	upages[ndx]++;
	cnt.v_exfod++;
	cnt.v_nexfod++;
	cnt.v_faults++;
	faultkind = 1;		/* the bytes came from the executable's file */
	tlbflush();
	/*
	 *	Say so once.  "The data was read correctly" is an answer that
	 *	the EAGER path gives too, so a test that only sums its arrays
	 *	cannot tell the two apart -- and for three attempts this
	 *	mechanism was believed to work while it did not.  This line is
	 *	the difference: it is printed only when a page that exec NAMED
	 *	is actually filled from the file on touch, and never when the
	 *	loader read it up front.
	 */
	{
		static int said;

		if (!said) {
			said = 1;
			printf("data: first page filled on demand, slot %d va %x\n",
			    ndx, va);
		}
	}
	return (1);
}

/*
 * pmap_textfod -- name a text page WITHOUT reading it.
 *
 *	This is the port's form of 4.3BSD's vinifod(), one page at a time: the
 *	entry says "this is a page of that file at that offset", the frame
 *	field holds an index into the text table instead of a frame, and the
 *	first touch reads the file.  Nothing is allocated and nothing is read,
 *	so an exec of a page-demand binary costs the text only when the text
 *	runs.
 *
 *	A page already IN MEMORY is shared rather than made to fault: another
 *	process may have brought it in, and a fault for a page that is here
 *	would be work for nothing.
 *
 *	Only for a process with a window; process 0 and the boot self-tests
 *	map text through the identity mapping and read it eagerly (xfill).
 *
 *	Returns 0, or -1 if there is no window or the table is full.
 */
int
pmap_textfod(ndx, va, dev, ino, off, len, xp)
	int ndx;
	unsigned va;
	int dev, len;
	long ino, off;
	struct text *xp;
{
	extern tlbflush();
	register struct textpage *t;
	register unsigned *tp;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (-1);
	tp = upt[ndx];
	if (tp == 0)
		return (-1);
	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (-1);

	t = pmap_textfind(dev, ino, off);
	if (t == (struct textpage *)0) {
		for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
			if (!t->tp_inuse)
				break;
		if (t == &textpage[NTEXTPAGE]) {
			printf("pmap_textfod: text table full\n");
			return (-1);
		}
		t->tp_inuse = 1;
		t->tp_dev = dev;
		t->tp_ino = ino;
		t->tp_off = off;
		t->tp_pa = 0;		/* not resident: read on first touch */
		t->tp_refs = 0;
		t->tp_present = 0;
		t->tp_dead = 0;
		t->tp_len = len;
		t->tp_text = xp;
	} else {
		if (t->tp_text == 0)
			t->tp_text = xp;
		if (t->tp_len == 0)
			t->tp_len = len;
	}

	if (t->tp_pa != 0) {
		/*
		 *	Already here.  Share it, with a reference for this
		 *	mapping -- tp_pa != 0 means the frame holds one per
		 *	present mapping (see pmap_textmap).
		 */
		pmap_pageincref(t->tp_pa);
		t->tp_refs++;
		t->tp_present++;
		tp[UPTX(va)] = ctob(t->tp_pa) | PM_V | PM_U | PM_TXT;
		tlbflush();
		return (0);
	}

	/*
	 *	Not here: name it.  tp_refs counts the mapping, and no frame
	 *	reference is taken because there is no frame -- which is what
	 *	pmap_textdropref() expects when this mapping goes away.
	 */
	t->tp_refs++;
	tp[UPTX(va)] = ((unsigned)(t - textpage) << 12) | PM_TXT | PM_FOD;
	tlbflush();
	return (0);
}

/*
 * pmap_textfault -- resolve a fill-on-demand text page.
 *
 *	This is 4.3BSD's pagein() for the text case: the pte says "this is a
 *	page of that file at that offset, and it is not in memory", and the
 *	page is made by reading the file.  Returns 1 if the fault is
 *	resolved, 0 if it is not a text fault at all.
 *
 *	The read is done by textreadpage() in vm_text.c, because this file
 *	has no business doing I/O and the segment it needs is over there --
 *	the same split upstream has between pagein() and its pager.
 */
int
pmap_textfault(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	extern int textreadpage();
	register unsigned *tp, e;
	register struct textpage *t;
	register int pa, idx;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	e = tp[UPTX(va)];
	if (!(e & PM_FOD) || (e & PM_V))
		return (0);
	idx = PM_FODIDX(e);
	if (idx >= NTEXTPAGE)
		return (0);
	t = &textpage[idx];
	if (!t->tp_inuse || t->tp_text == 0 || t->tp_text->x_iptr == 0)
		return (0);

	/*
	 *	Somebody else may have brought the page back already -- a
	 *	second process that mapped the same text after the eviction,
	 *	or a fault on another mapping of it.  Then this fault is just
	 *	a mapping: take a reference and use the frame that is there.
	 *
	 *	Overwriting tp_pa instead would allocate a second frame for
	 *	one page, leak the first (nothing names it any more), and
	 *	leave the entry counting two mappings against one frame --
	 *	so an unmap would free a frame another process is
	 *	executing.
	 */
	if (t->tp_pa != 0) {
		pa = t->tp_pa;
		pmap_pageincref(pa);
		t->tp_present++;	/* this mapping now holds the frame */
		tp[UPTX(va)] = ctob(pa) | PM_V | PM_U | PM_TXT;
		cnt.v_xsfrec++;		/* found resident, not read from the file */
		cnt.v_faults++;
		faultkind = 0;
		tlbflush();
		return (1);
	}

	pa = pmap_alloc(1);
	/*
	 *	Out of frames.  Run the clock hand FIRST, while the pool is
	 *	below lotsfree: it invalidates and only takes what stayed
	 *	untouched, so a page in active use is left alone.  pmap_evict-
	 *	some() is the last resort -- it takes the first eligible page
	 *	it finds, which is what turns a tight machine into a thrashing
	 *	one.
	 */
	if (pa == 0)
		pa = pmap_getframe();
	if (pa == 0)
		return (0);
	if (textreadpage(t->tp_text, t->tp_off, t->tp_len,
	    (unsigned)ctob(pa)) != 0) {
		(void) pmap_pageput(pa);	/* counted by the allocation */
		return (0);
	}
	t->tp_pa = pa;
	t->tp_present = 1;
	pmap_settype(pa, FR_TEXT, -1);
	tp[UPTX(va)] = ctob(pa) | PM_V | PM_U | PM_TXT;
	cnt.v_exfod++;
	cnt.v_nexfod++;
	cnt.v_faults++;
	faultkind = 1;		/* the bytes came from the file */
	tlbflush();
	return (1);
}

/*
 * pmap_textevict -- give back a resident text page, keeping the name.
 *
 *	The page is CLEAN -- it was read from the file and is mapped
 *	read-only, so nothing can have written it -- which is why it can go
 *	without being written anywhere.  The pte becomes fill-on-demand and
 *	names the text page; the next touch reads the file again.
 *
 *	This is the operation that makes text reclaimable while a process is
 *	running.  Without it, text pinned memory for the lifetime of the
 *	segment.
 *
 *	Only a page with exactly one mapping is taken: with two, the other
 *	mapping still needs the frame and evicting would only churn.
 */
int
pmap_textevict(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, e;
	register struct textpage *t;
	register int pa, i;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	e = tp[UPTX(va)];
	if (!(e & PM_V) || !(e & PM_TXT))
		return (0);
	pa = btoc(e & ~PGOFSET);
	for (t = textpage, i = 0; t < &textpage[NTEXTPAGE]; t++, i++)
		if (t->tp_inuse && t->tp_pa == pa)
			break;
	if (t == &textpage[NTEXTPAGE] || t->tp_refs != 1)
		return (0);
	/*
	 *	The frame goes, the name stays.  tp_refs does NOT change:
	 *	the mapping still exists, it just does not have a frame.
	 */
	t->tp_pa = 0;
	if (t->tp_present > 0)
		--t->tp_present;	/* that mapping is FOD now */
	tp[UPTX(va)] = PM_TXT | PM_FOD | (i << 12);
	(void) pmap_pageput(pa);
	tlbflush();
	return (1);
}

/*
 * pmap_protect -- set the write permission of a range, for mprotect(2).
 *
 *	Returns 0 on success, or a UNIX error: EACCES when the range would
 *	widen a SHARED text mapping, EINVAL when an address is outside the
 *	slot's window.
 *
 *	`writable' is 1 to permit writes and 0 to withhold them; there is no
 *	third state on this machine, and pmap_protectnone() is why.
 *
 *	THE SHARED-TEXT RULE, which is the half of mprotect that can corrupt.
 *	A text frame is ONE physical page serving every process running that
 *	binary -- pmap_textmap hands the same frame to each, and tp_refs says
 *	how many.  So "make this range writable" cannot simply set PM_RW: that
 *	would let ONE process write into the frame every other process is
 *	executing from, and the next instruction fetch in any of them would
 *	execute the patched bytes.  There is no way to express "writable for
 *	me only" in a shared frame, so each page in the range is given a
 *	PRIVATE COPY first (pmap_textprivate, the same call ptrace uses) and
 *	only then made writable.
 *
 *	That is a copy per page, which is the correct cost: a process that
 *	asks for write access to shared text is asking to replace the
 *	sharing, and 4.3BSD avoids the whole question only because its text
 *	is copied at exec.
 *
 *	Narrowing (writable == 0) needs no copy: every sharer sees the same
 *	read-only frame either way, and clearing PM_RW on this slot's entry
 *	affects only this slot's page table.
 */
int
pmap_protect(ndx, va, len, writable)
	int ndx;
	unsigned va, len;
	int writable;
{
	extern tlbflush();
	register unsigned *tp, e;
	register unsigned a;
	register int i;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (EINVAL);
	tp = upt[ndx];
	if (tp == 0)
		return (EINVAL);
	/*
	 *	Roof-clamp rather than refuse: a range that runs past the end
	 *	of the window is a caller error, but mprotect's own contract is
	 *	"the range must lie within one mapping", and USRSTACK is the
	 *	last address a mapping can name.  Clamping makes a request that
	 *	merely overshoots behave as the caller meant, and the check
	 *	below still refuses one that starts outside.
	 */
	for (a = va; a < va + len; a += NBPG) {
		if (a < (unsigned)USER_VA || a >= (unsigned)USRSTACK)
			return (EINVAL);
		i = UPTX(a);
		/*
		 *	Only entries that NAME something can have their
		 *	permission changed.  An absent page has none to change,
		 *	and demanding it here would populate a range the
		 *	caller may never touch -- mprotect is not a promise
		 *	that the pages exist.
		 */
		e = tp[i];
		if (!(e & PM_V))
			continue;
		if (e & PM_DEV)
			continue;	/* a device mapping's permission is the
					 * driver's, fixed when it was mapped */
		if (writable == 0) {
			/*
			 *	Narrow: clear PM_RW on this slot's entry.  A
			 *	COW page is left as it is -- it is already
			 *	effectively read-only until a write breaks it,
			 *	and clearing PM_RW would make the break look
			 *	like a protection fault rather than a COW one.
			 */
			if (!(e & PM_COW))
				tp[i] = e & ~PM_RW;
			continue;
		}
		if (e & PM_TXT) {
			/*
			 *	Widen over shared text: this slot needs its own
			 *	frame before it may write.
			 */
			if (!pmap_textprivate(ndx, a))
				return (EACCES);
			e = tp[i];
		}
		if (e & PM_COW) {
			/*
			 *	A COW page is ALREADY writable in effect: the
			 *	next write breaks it.  Setting PM_RW now would
			 *	let the write land in the shared frame, which is
			 *	the one thing copy-on-write exists to prevent.
			 */
			continue;
		}
		tp[i] = e | PM_RW;
	}
	if (pmap_curslot == ndx)
		tlbflush();
	return (0);
}

/*
 * pmap_textprivate -- give this slot its OWN copy of a text page.
 *
 *	Text is file-backed and shared, so a write into it would patch every
 *	process running the image.  A debugger must be able to patch one, so
 *	the traced process gets a private frame filled from the resident one;
 *	the text table's frame and refcount are untouched, so everybody else
 *	keeps mapping it.  4.3BSD reaches the same place by copying at exec.
 */
int
pmap_textprivate(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, e;
	register int pa, i, oldpa;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	e = tp[UPTX(va)];
	if (!(e & PM_TXT) || !(e & PM_V))
		return (0);
	oldpa = btoc(e & ~PGOFSET);

	pa = pmap_alloc(1);
	/*
	 *	Out of frames.  Run the clock hand FIRST, while the pool is
	 *	below lotsfree: it invalidates and only takes what stayed
	 *	untouched, so a page in active use is left alone.  pmap_evict-
	 *	some() is the last resort -- it takes the first eligible page
	 *	it finds, which is what turns a tight machine into a thrashing
	 *	one.
	 */
	if (pa == 0)
		pa = pmap_getframe();
	if (pa == 0)
		return (0);
	/*
	 *	Copy the resident frame rather than re-reading the file: the
	 *	contents cannot then be wrong, whatever tp_off means.
	 */
	bcopy((caddr_t)ctob(oldpa), (caddr_t)ctob(pa), NBPG);
	/*
	 *	THIS MAPPING NO LONGER NAMES THE SHARED PAGE, so the shared
	 *	entry must let go of it.  The comment above used to say the
	 *	text refcount was "untouched, so everybody else keeps mapping
	 *	it" -- and everybody else does, because pmap_textput only
	 *	decrements and only frees when the frame has no present
	 *	mapping left.  Not calling it left this mapping counted for
	 *	ever against a page it had stopped mapping, which is the same
	 *	over-count the tp_present field exists to make visible.
	 */
	pmap_settype(pa, FR_DATA, ndx);	/* private, writable, this slot's */
	tp[UPTX(va)] = ctob(pa) | PM_V | PM_U | PM_RW;
	pmap_textput(oldpa);
	tlbflush();
	return (1);
}

/*
 * pmap_textagree -- do the text table's counts agree with the frame pool?
 *
 *	The invariant: for every resident text page, the number of mappings
 *	that HOLD the frame (tp_present) must equal the number of references
 *	the frame carries (pfree_ref[]).  When they disagree by one, one of
 *	the two counts has drifted and the entry will either free a frame
 *	something is executing, or leak a frame for ever.
 *
 *	Returns the number of entries that disagree, so a caller can assert
 *	zero and print the count when it is not.
 */
int
pmap_textagree()
{
	register struct textpage *t;
	register int bad;

	bad = 0;
	for (t = textpage; t < &textpage[NTEXTPAGE]; t++) {
		if (!t->tp_inuse)
			continue;
		/*
		 *	AN ENTRY NAMING A FREE FRAME IS WORSE THAN A COUNT
		 *	THAT DISAGREES: the frame has gone back to the pool
		 *	and will be handed to somebody else, so the next
		 *	mapping of this page would map their memory as
		 *	executable code.  That is what the old
		 *	`tp_refs > 0' test left behind -- it kept tp_pa while
		 *	the pool had already taken the frame, and the count
		 *	looked consistent right up until the pool reused it.
		 */
		if (t->tp_pa != 0 && pmap_pagerefs(t->tp_pa) == 0) {
			bad++;
			continue;
		}
		if (t->tp_pa == 0)
			continue;
		if (t->tp_present != pmap_pagerefs(t->tp_pa))
			bad++;
	}
	return (bad);
}

/*
 * pmap_textcount -- how many text pages are shared?  For the boot checks.
 */
int
pmap_textcount(wantshared)
	int wantshared;
{
	register struct textpage *t;
	register int n;

	n = 0;
	for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
		/*
		 *	A purged entry (tp_dead, see pmap_textpurge) is not a
		 *	cache entry: nothing will ever find it again.  It still
		 *	owns its page until the last mapper goes, but it is not
		 *	a shared page in anybody's accounting.
		 *
		 *	The device test is `!= 0' and not `> 0' on purpose: 0
		 *	marks a free entry, but a NEGATIVE device is a legal
		 *	synthetic value -- the self-test uses -1 precisely
		 *	because no real file can have it.
		 */
		if (t->tp_inuse && !t->tp_dead &&
		    (wantshared == 0 || t->tp_refs > 1))
			n++;
	return (n);
}

/*
 * pmap_evictstill -- is the eviction decision still true after the sleep?
 *
 *	swapasync() COPIES the page and starts the write, but the copy
 *	allocates a buffer first -- geteblk() -> getnewbuf() sleeps when
 *	every buffer is busy -- so it can block between the moment the
 *	entry was chosen and the moment the entry is overwritten and the
 *	frame released.  Anything can happen while it sleeps: the owner
 *	exits and the frame is handed to another process, it forks and the
 *	entry becomes COW, another evictor takes the very same page.  The
 *	unchanged code then wrote a swap slot into an entry that no longer
 *	described the frame and put a reference it no longer held: the
 *	frame went back to the pool with a live present entry naming it --
 *	the duplicate-frame corruption oomtest measured.
 *
 *	Same question and same answer as pmap_evictok(), one state earlier:
 *	the table is the one chosen, the entry is unchanged, and only this
 *	table holds the frame.
 */
static
pmap_evictstill(ndx, tp, i, e, pa)
	int ndx, i, pa;
	unsigned *tp, e;
{

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	if (upt[ndx] != tp)
		return (0);
	if (tp[i] != e)
		return (0);
	if (pmap_pagerefs(pa) != 1)
		return (0);
	return (1);
}

/*
 * pmap_small -- is the process in this slot too small to page against?
 *
 *	4.3BSD's rule, from its pageout scan (vm_page.c:checkpage):
 *
 *		if (rp->p_rssize < saferss - rp->p_slptime)
 *			return (0);
 *
 *	"We protect the last SAFERSS pages against paging and will just
 *	swap you out rather than paging you" (vax/vmparam.h).  A process
 *	that is already down to a handful of resident pages has nothing
 *	left to give: evicting its working set buys a few frames and turns
 *	every wakeup into a fault.  At the limit, when the pool AND swap are
 *	both full, the fault cannot be served and the process is killed for
 *
 *		no frame for address 40005658 (free 0, swap 0)
 *		pid 7: killed -- out of memory
 *
 *	which is what happened to oomtest's parent in the `full' gate: it
 *	woke from sleep(1), faulted its swapped-out `ringring' page, and
 *	died -- so the test never printed OOMTEST READY.  The children, each
 *	holding a 2000-page region, are the ones the machine is supposed to
 *	sacrifice, and they are far above the threshold.
 *
 *	The count comes from the pmap's own upages[] (via pmap_slotpages),
 *	which is exact, rather than p_rssize, which vmmeter refreshes once a
 *	second.  p_slptime decays the protection as upstream does: a
 *	process asleep long past maxslp is deadwood and the swapper -- not
 *	this scan -- is what should take it.
 *
 *	Slot-to-proc is the index p_ndx, assigned as rpp - proc in
 *	kern_fork.c; p_ndx == ndx is checked so the boot self-tests, which
 *	borrow slots by hand, are not protected on somebody else's state.
 */
static
pmap_small(ndx)
	int ndx;
{
	extern struct proc *proc;
	extern int nproc;
	register struct proc *p;

	if (proc == 0 || ndx < 0 || ndx >= nproc)
		return (0);
	p = &proc[ndx];
	if (p->p_ndx != ndx)
		return (0);
	if (p->p_stat != SSLEEP && p->p_stat != SRUN && p->p_stat != SSTOP)
		return (0);
	return (pmap_slotpages(ndx) < SAFERSS - p->p_slptime);
}

/*
 * pmap_evict -- write one page of slot `ndx' out to swap and forget it.
 *
 *	Only pages this slot owns EXCLUSIVELY are eligible: the reference count
 *	must be 1, so no other table maps the page and nothing else can be
 *	surprised by it leaving.  Text is never evicted -- it can be re-read
 *	from the inode, which is cheaper than the swap I/O and uses no swap --
 *	and a COW page is skipped because its contents have to survive for the
 *	other sharers.
 *
 *	Picks from the TOP of the window down: the stack and the high end of
 *	BSS are the least likely to be in use, and a page read again straight
 *	away simply faults back.
 *
 *	Returns 1 if a page went out, 0 if there was nothing to evict.
 */
pmap_evict(ndx)
	int ndx;
{
	extern tlbflush();
	register unsigned *tp, e;
	register int i, pa, slot, pass, noswap;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);

	/*
	 *	SECOND CHANCE, and it is the whole difference between paging
	 *	and thrashing.
	 *
	 *	The loop below takes the first eligible page it meets, walking
	 *	from the TOP of the window down.  For a program whose heap
	 *	grows upward -- which is every program here -- the top of the
	 *	window is where the FRESHEST pages are, so the blind path
	 *	consistently threw away the hottest page in the window and the
	 *	very next instruction faulted it straight back in.
	 *
	 *	Measured, on mempress2's deficit workload: 72178 frames
	 *	allocated for a workload that asked for about 14900 pages --
	 *	4.8x churn -- and the machine filled its whole swap area with
	 *	pages that were still being used.
	 *
	 *	The CPU sets PM_A on every access and nothing in this port
	 *	ever read it.  So: first pass, take a page whose accessed bit
	 *	is CLEAR -- nobody has touched it since the bit was last
	 *	cleared, so it is genuinely cold.  Clearing the bit as we pass
	 *	and taking any page on a second pass would be the textbook
	 *	clock; the two-pass form is the same idea with the hand moved
	 *	to the end of the walk, and it is what a machine one page short
	 *	of disaster can afford.
	 *
	 *	Only if every eligible page has been touched since the last
	 *	scan does this fall back to the old first-fit, because at that
	 *	point there is no cold page to find and something has to go.
	 */
	/*
	 *	THE SAFERSS PROTECTION, which is upstream's and was missing here.
	 *	Applied to the anonymous pages only: a text page costs no swap
	 *	and is re-readable from the inode, so it is still offered to the
	 *	loop below (upstream's `if (c->c_type != CTEXT)').
	 */
	noswap = 0;
	if (!pmap_small(ndx))
	  for (pass = 0; pass < 2 && !noswap; pass++) {
	  for (i = NUSRPTE - 1; i >= 0; i--) {
		e = tp[i];
		cnt.v_scan++;	/* entries examined, cumulative */
		if (!(e & PM_V))
			continue;
		if (e & (PM_TXT|PM_COW))
			continue;
		if (pass == 0 && (e & PM_A))
			continue;	/* recently used: give it a second chance */
		pa = btoc(e & ~PGOFSET);
		if (pmap_pagerefs(pa) != 1)
			continue;

		slot = swapalloc();
		if (slot < 0) {
			/*
			 *	No swap left is not "nothing to evict": the
			 *	text loop below needs no swap and may still
			 *	give back a page.  This used to return 0 here,
			 *	which shut text reclaim off exactly when the
			 *	machine was most in need of it.
			 */
			noswap = 1;
			break;
		}
		/*
		 *	ASYNCHRONOUS, and this is the whole of M5.
		 *
		 *	swap() ends in biowait(), so this call used to stop the
		 *	machine for the length of a disk write -- once per
		 *	evicted page, thousands of times under pressure.  The
		 *	page's contents are taken into a buffer before
		 *	swapasync() returns, so the frame can go back to the
		 *	pool immediately and the drive finishes in its own
		 *	time.
		 *
		 *	A fault on this page in the meantime finds PM_SWP,
		 *	sees the slot is in flight, and waits (swapquiesce) --
		 *	it can never read a half-written page.
		 */
		if (swapasync(slot, (unsigned)ctob(pa)) != 0) {
			printf("pmap_evict: write of pa %x to slot %d failed\n",
			    ctob(pa), slot);
			swapfree(slot);
			continue;
		}
		/*
		 *	swapasync() MAY HAVE SLEPT (geteblk waits for a
		 *	buffer), so the decision made before it has to be
		 *	checked again before the entry is overwritten and the
		 *	frame released.  A stale eviction is abandoned: the
		 *	write is waited out, the slot given back, and the
		 *	search continues.  See pmap_evictstill().
		 */
		if (!pmap_evictstill(ndx, tp, i, e, pa)) {
			static int stalesaid;

			if (stalesaid < 8) {
				stalesaid++;
				printf("pmap_evict: slot %d i %d stale after swapasync\n",
				    ndx, i);
			}
			(void) swapquiesce(slot);
			swapfree(slot);
			continue;
		}
		/*
		 * On its way to the disk: the contents are in the buffer,
		 * so replace the entry with the slot and give the frame
		 * back through pmap_pageput, keeping the reference
		 * bookkeeping consistent with what is mapped.
		 */
		tp[i] = PM_SWP | (slot << 12);
		(void) pmap_pageput(pa);
		upages[ndx]--;
		cnt.v_pgout++;
		cnt.v_pgpgout++;
		cnt.v_pswpout++;
		if (pmap_curslot == ndx)
			tlbflush();
		return (1);
	  }
	}
	/*
	 *	No anonymous page to take.  TEXT IS THE CHEAPEST MEMORY TO
	 *	RECLAIM -- it is shared, read-only and re-readable from its
	 *	file, so giving it back costs nothing but a later read.  This
	 *	is the case that makes text evictable at all.
	 *
	 *	Tried second, not first: an anonymous page that can go costs a
	 *	swap write, but a text page costs an inode read on the next
	 *	touch, and reads are the thing a running program is already
	 *	doing.  Doing it first would churn text every time the pool
	 *	tightened.
	 */
	for (i = NUSRPTE - 1; i >= 0; i--) {
		if (!(tp[i] & PM_V) || !(tp[i] & PM_TXT))
			continue;
		if (pmap_textevict(ndx, (unsigned)(USER_VA + i * NBPG))) {
			upages[ndx]--;
			/*
			 *	A text page given back is not a pageout: nothing
			 *	was written anywhere.  Upstream's v_dfree.
			 */
			cnt.v_dfree++;
			return (1);
		}
	}
	return (0);
}

/*
 * pmap_evictsome -- free a frame by evicting a page from any process.
 *
 *	This is what runs when the pool is empty and somebody needs a page.
 *	It starts above the current slot so the process asking does not
 *	immediately throw away its own working set.
 *
 *	Returns 1 if a frame came free.
 */
pmap_evictsome()
{
	register int i, s;

	for (i = 1; i <= NPMAPSLOT; i++) {
		s = pmap_curslot + i;
		if (s < 0)
			s = i - 1;
		s = s % NPMAPSLOT;
		if (pmap_evict(s)) {
			blindfreed++;
			return (1);
		}
	}
	/*
	 *	NOBODY COULD BE EVICTED, which is the machine at its limit.
	 *	Census it here because this is the moment the question "who is
	 *	holding the memory" has an answer, and the out-of-memory message
	 *	is a different event that may not be reached at all (a workload
	 *	can be squeezed and still finish).
	 *
	 *	BOUNDED TO THREE, and the bound is the fix for a real failure
	 *	rather than economy.  It used to census once every 512 failures,
	 *	which sounds rare and is not: a machine held at `free 0` fails to
	 *	evict continuously, so 512 comes round every few milliseconds and
	 *	the dumps -- seven lines each, one of them per slot -- lap the
	 *	4072-byte /dev/klog ring faster than anything that reads it.  The
	 *	ring is where oomtest looks for the "pid N: killed -- out of
	 *	memory" lines, so the census was evicting the diagnostic it was
	 *	meant to explain.  Measured: four kills on the console,
	 *	`OOMTEST KLOG-HITS 0`, test undiagnosed.
	 *
	 *	Three is enough to answer the question when it first has an
	 *	answer; past that the numbers are the same numbers with a few
	 *	more allocations on top, and /dev/klog is more valuable holding
	 *	the messages that say WHO died.
	 */
	cnt.v_evfail++;		/* a full sweep that found nothing */
	pmap_censusnote();
	return (0);
}

/*
 * pmap_writeok -- MAY the page holding `va' be written, without making it
 * so?
 *
 *	The question a RANGE check needs, and it is not pmap_writable()'s.
 *	That one breaks a copy-on-write page, which is right when the write
 *	is certain and wastefully wrong when the write is only being
 *	considered: copyout() walks a range, and if the third page of it
 *	turns out to be text the first two have already been unshared for a
 *	copy that never happens.
 *
 *	So this answers the same protection question and changes nothing:
 *	an absent page is DEMANDED (a page nobody has touched is not a page
 *	that cannot be written -- it is the ordinary first touch of a lazy
 *	stack or BSS page), a page whose mapping does not permit a write is
 *	refused, and a COW page is allowed because it can be made private in
 *	a moment.
 *
 *	THE RULE IS THE MAPPING'S PERMISSION, NOT A LIST OF SPECIAL CASES.
 *	It used to name PM_TXT and nothing else, from a time when text was
 *	the only read-only thing a process could map.  That stopped being
 *	true when mmap(2) arrived: pmap_mapdev() records a read-only device
 *	mapping by leaving PM_RW clear, exactly as a text page does, and the
 *	old check let a B_WRITE through it.  Nothing in the tree asked for a
 *	read-only device mapping yet, so it was latent -- but it was one
 *	caller away from live, and it is the same shape as the text bug this
 *	check was written for.
 *
 *	So: a PRESENT page that is neither writable (PM_RW) nor a COW page
 *	that can be made writable is refused, whatever it is.  That covers
 *	text, a read-only device mapping, and anything a future mapping type
 *	records the same way, without this function needing to learn about
 *	it.  PM_TXT is still tested first, not because the general rule
 *	misses it -- a text page never carries PM_RW -- but because text is
 *	the one case where the caller has a bug rather than a permissions
 *	mistake, and the specific test documents that.
 *
 *	A 386 has no CR0.WP, so ring 0 ignores the read-only bit in the page
 *	table and this software check is the ONLY check there is.  That is
 *	why it answers for every bit that could withhold permission rather
 *	than for the one bit that happened to be in use.
 *
 *	Returns 1 if the page may be written.
 */
int
pmap_writeok(ndx, va)
	int ndx;
	unsigned va;
{
	register unsigned *tp, e;

	if (!pmap_demand(ndx, va))
		return (0);
	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (1);		/* identity slot: nothing shared */
	tp = upt[ndx];
	if (tp == 0)
		return (1);
	e = tp[UPTX(va)];
	if (e & PM_TXT)
		return (0);		/* shared text: a kernel write is a bug */
	/*
	 *	Present and not writable, and not a COW page that copyout()
	 *	would break: the mapping itself refuses the write.  A page that
	 *	is absent here cannot occur -- pmap_demand() above either made
	 *	it present or answered 0 -- so this is a statement about the
	 *	permission bits of a page that exists.
	 */
	if ((e & PM_V) && !(e & PM_RW) && !(e & PM_COW))
		return (0);
	return (1);
}

/*
 * pmap_writable -- make the page holding `va' present AND private, for a
 * write that is about to happen from inside the kernel.
 *
 *	A user-mode write to a COW page faults and trap.c handles it.  A
 *	KERNEL-mode write does not: copyout() and the subyte/suword/fubyte/
 *	fuword primitives
 *	write straight through the user address, and on a COW page that
 *	address is the SHARED physical page -- so a read(2) into a fork
 *	child's buffer would write into the parent's memory and the parent
 *	would see it.  That is the one thing fork must never allow.
 *
 *	So the kernel asks this before writing, and gets a private page.
 *	It is pmap_demand() plus the COW break, which is exactly what the
 *	fault handler does for a user write.
 *
 *	Returns 1 if the page is present and private afterwards.
 */
pmap_writable(ndx, va)
	int ndx;
	unsigned va;
{
	register unsigned *tp;

	if (!pmap_demand(ndx, va))
		return (0);
	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (1);		/* identity slot: nothing shared */
	tp = upt[ndx];
	if (tp == 0)
		return (1);
	if (tp[UPTX(va)] & PM_TXT)
		return (0);		/* text: a kernel write is a bug */
	if (tp[UPTX(va)] & PM_COW)
		return (pmap_cowfault(ndx, va));
	return (1);
}

/*
 * pmap_resetwindow -- throw the slot's memory away, keeping its page table.
 *
 *	Called by exec, which is about to put a different program in the same
 *	address space.  The table stays (and stays loaded if it is the
 *	current one), so exec's own writes through USRTEXT need nothing but
 *	pmap_demand() to land in fresh pages.
 *
 *	Not pmap_freepages(): that also hands the table page back, which
 *	would leave the page directory pointing at freed memory for the rest
 *	of exec.
 */
pmap_resetwindow(ndx)
	int ndx;
{
	extern tlbflush();
	register int i;
	register unsigned *tp;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return;
	/*
	 *	Not process 0's window: exec resets a window because it is about
	 *	to put a different program in it, and process 0's holds the
	 *	bootstrap self-test's own pages.
	 */
	if (ndx == pmap_idle_ndx)
		return;
	tp = upt[ndx];
	if (tp == 0)
		return;
	for (i = 0; i < NUSRPTE; i++) {
		register unsigned e = tp[i];

		/*
		 *	Clear before releasing, for the same reason
		 *	pmap_freepages does: the entry is what says the page is
		 *	mapped, so a check inside the release must not see it.
		 */
		tp[i] = 0;
		if (e & PM_FOD) {
			pmap_textdropref(PM_FODIDX(e));
		} else if ((e & PM_V) && (e & PM_DEV)) {
			/*
			 *	A device page: forget the mapping, release
			 *	nothing.  The frame belongs to the device.
			 */
		} else if (e & PM_V) {
			if (e & PM_TXT)
				pmap_textput(btoc(e & ~PGOFSET));
			else
				(void) pmap_pageput(btoc(e & ~PGOFSET));
		} else if (e & PM_SWP) {
			/*
			 *	Contents on the swap device: the SLOT is
			 *	this slot's to give back, and nothing else
			 *	will.  Without this an exec discarded the
			 *	entry and left the slot set in the bitmap
			 *	for ever -- the area slowly shrinking with
			 *	no owner and no way to find it.
			 */
			extern int swapfree();

			swapfree(PM_SWPSLOT(e));
		} else if (e & PM_REC) {
			/*
			 *	A frame the clock hand invalidated while it
			 *	was still this slot's.  It is not PM_V, so
			 *	the arm above does not see it.
			 */
			(void) pmap_pageput(btoc(e & ~PGOFSET));
		}
	}
	upages[ndx] = NCHUNK;
	/*
	 *	The name goes with the pages.  A window reset is exec or the
	 *	boot self-test taking a slot over, and a stale name would let
	 *	a fault in the NEW image read a page of the old one's file.
	 */
	dfbase[ndx] = 0;
	dfend[ndx] = 0;
	dftext[ndx] = (struct text *)0;
	if (pmap_curslot == ndx)
		tlbflush();
}

/*
 * pmap_freepages -- give slot `ndx''s pages back.
 *
 * Called when a process's slot is reaped, so a long-running system does not
 * lose memory per process it ever ran.  Walks the slot's own table and
 * returns every page it finds; a page that is not present has nothing to
 * return, which is the whole point of lazy allocation.
 */
/*
 * pmap_pageput -- give up one reference to a click.
 *
 *	The count is what makes copy-on-write safe.  A page is only handed
 *	back to the pool when the LAST table naming it lets go, so a child
 *	exiting first cannot free a page its parent is still running on.
 *
 *	Returns 1 if the page went back to the pool, which the caller does
 *	not usually care about but a diagnostic does.
 */
int
pmap_pageput(pa)
	int pa;
{

	if (pa < pmap_lo || pa >= pmap_hi) {
		printf("pmap_pageput: %x outside [%x,%x)\n", pa, pmap_lo,
		    pmap_hi);
		return (0);
	}
	if (pfree_ref[pa] > 1) {
		pfree_ref[pa]--;
		return (0);
	}
	/*
	 *	A PUT WITH NO REFERENCE IS A BUG, AND MUST NOT FREE.
	 *
	 *	The count reaching here at zero means either the frame is
	 *	already back in the pool -- so this is the second half of a
	 *	DOUBLE FREE -- or it was freed by a path that did not keep
	 *	the count, and this put is the leftover.  Freeing again is
	 *	how the pool ends up handing one frame to two owners, which
	 *	shows up much later as a program's data changing under it.
	 *
	 *	It is reachable, and the shape is a race: the clock hand
	 *	decides to evict a page, calls swap(), and SWAPS SLEEPS;
	 *	while it sleeps the owner exits, frees that same frame and
	 *	clears the entry.  The scan wakes holding a decision about a
	 *	frame nobody owns any more.  pmap_pagescan() re-validates
	 *	now and does not take the decision; this is the second line
	 *	of defence, at the point where the damage would be done.
	 *
	 *	Reported rather than silently dropped: a call here from a
	 *	path that is not the scanner's race is a new bug, and one
	 *	line in the log is how it gets found.
	 */
	if (pfree_ref[pa] == 0) {
		/*
		 *	BOUNDED, and the bound is the point: this fired 117
		 *	times in one oomtest run, which is 117 lines against a
		 *	4072-byte /dev/klog ring -- enough to evict the
		 *	"pid N: killed -- out of memory" lines the test was
		 *	reading, so the diagnostic erased the evidence of the
		 *	event it was reporting.  Measured, not assumed.
		 *
		 *	The count is kept and printed once at the eighth, so
		 *	one line still says how bad it was.
		 */
		static int noref;

		if (noref < 8)
			printf("pmap_pageput: click %x had no reference\n", pa);
		else if (noref == 8)
			printf("pmap_pageput: further no-reference puts suppressed\n");
		noref++;
		return (0);
	}
	/*
	 *	INVARIANT: a text frame goes back only when the text table says
	 *	nobody names it.  This is cheap (512 entries, and only when a
	 *	page is actually being freed) and it is the check that found
	 *	the swap-out bug above: a frame with a live mapping but a
	 *	zero reference count is a page that will be handed to the next
	 *	demand and zeroed under a running program.
	 */
	{
		register struct textpage *t;

		/*
		 *	THE REAL QUESTION: does any mapping still HOLD this
		 *	frame?  Not "does any mapping name the page" -- a
		 *	fill-on-demand mapping names it and holds nothing, which
		 *	is the point of the mechanism.
		 *
		 *	This test used to read `t->tp_refs > 0' and therefore
		 *	fired on a state the design intends, once per boot:
		 *
		 *	    pmap_pageput: 374 freed with 1 text refs
		 *
		 *	Counting the actual mappings at that moment settled it --
		 *	present 0, fod 1, tp_refs 1 -- so nothing was wrong with
		 *	the frame and the check was asking the wrong question.
		 *	tp_present is maintained for exactly this.
		 */
		for (t = textpage; t < &textpage[NTEXTPAGE]; t++)
			if (t->tp_inuse && t->tp_pa == pa &&
			    t->tp_present > 0) {
				printf("pmap_pageput: %x freed with %d present refs\n",
				    pa, t->tp_present);
				break;
			}
	}
	pfree_ref[pa] = 0;
	pmap_free(pa, 1);
	return (1);
}

/*
 * pmap_pageincref -- another table now names this click.
 */
pmap_pageincref(pa)
	int pa;
{

	if (pa < pmap_lo || pa >= pmap_hi)
		return;
	if (pfree_ref[pa] < 255)
		pfree_ref[pa]++;
}

/*
 * pmap_pagerefs -- how many tables name this click?  For the boot checks.
 */
int
pmap_pagerefs(pa)
	int pa;
{

	if (pa < pmap_lo || pa >= pmap_hi)
		return (0);
	return (pfree_ref[pa]);
}

pmap_freepages(ndx)
	int ndx;
{
	register int i;
	register unsigned *tp;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] == W_NONE)
		return;
	/*
	 *	PROCESS 0'S WINDOW IS PERMANENT.
	 *
	 *	It is allocated once, after the pool exists, and every bootstrap
	 *	self-check that drives a syscall routine directly reads and writes
	 *	through it.  Nothing legitimately frees it, and a test that did
	 *	would take the pages out from under the tests that follow --
	 *	measured: the window was still loaded when the clock section ran,
	 *	with no page in it.
	 */
	if (ndx == pmap_idle_ndx)
		return;
	if (uwired[ndx] == W_SHARED) {
		/* the table is the parent's; its pages are the parent's */
		upt[ndx] = 0;
		uwired[ndx] = W_NONE;
		upages[ndx] = 0;
		return;
	}
	/*
	 * The page table itself is about to go back to the pool, so if it is
	 * the one the page directory is pointing at, the directory has to
	 * stop pointing at it FIRST.
	 *
	 * This is the exiting process being reaped: it is still the current
	 * process, and its table is still loaded.  Freeing that page and
	 * leaving it in the page directory means USER_VA names memory the
	 * allocator may hand to somebody else at any moment -- and the
	 * reaping path does go on to touch USER_VA before the next switch.
	 * With one shared UPT this could not happen, because the table was
	 * never freed.
	 */
	if (pmap_curslot == ndx)
		pmap_uload_identity();

	tp = upt[ndx];
	if (tp != 0) {
		for (i = 0; i < NUSRPTE; i++) {
			/*
			 * A text page is the table's, not this slot's:
			 * pmap_textput drops the entry when the last
			 * process lets go.  Anything else -- COW or
			 * private -- is this slot's to release, and
			 * pmap_pageput gives it back only when no other
			 * table names it.
			 */
			{
				register unsigned e = tp[i];

				/*
				 *	Cleared BEFORE the release, not after.
				 *	The entry is what says the page is
				 *	mapped, so a check that runs inside the
				 *	release has to see it gone or it reports
				 *	the page it is releasing as a live
				 *	mapping.
				 */
				tp[i] = 0;
				if (e & PM_FOD) {
					/*
					 *	Named but not in memory: only
					 *	the count has to go.
					 */
					pmap_textdropref(PM_FODIDX(e));
				} else if ((e & PM_V) && (e & PM_DEV)) {
					/* the device's page, not the pool's */
				} else if (e & PM_V) {
					if (e & PM_TXT)
						pmap_textput(btoc(e & ~PGOFSET));
					else
						(void) pmap_pageput(
						    btoc(e & ~PGOFSET));
				} else if (e & PM_SWP) {
					/*
					 *	The slot, on the way out of
					 *	an exiting process, for the
					 *	same reason exec gives it
					 *	back: nothing else owns it.
					 */
					extern int swapfree();

					swapfree(PM_SWPSLOT(e));
				} else if (e & PM_REC) {
					(void) pmap_pageput(
					    btoc(e & ~PGOFSET));
				}
			}
		}
		/*
		 * And the table page itself.  Clearing it first means a
		 * second freepages() call on this slot cannot free a page
		 * that pmap_alloc() has already handed to someone else.
		 */
		/*
		 *	The table BLOCK: NCHUNK contiguous pages, allocated as
		 *	one run.  Freeing one would leak the other three and
		 *	leave the next block short of contiguity.
		 */
		{
			register int k;

			for (k = 0; k < NCHUNK; k++)
				(void) pmap_pageput(btoc((unsigned)tp) + k);
		}
		upt[ndx] = 0;
	}
	upages[ndx] = 0;
	uwired[ndx] = W_NONE;
}

/*
 * pmap_releasetest -- does a window teardown give back a SWAPPED page?
 *
 *	A page out on swap has no frame and is not PM_V, so the arms that
 *	release present pages never saw it: exec reset the window and left
 *	the slot set in the bitmap for ever, and an exiting process did the
 *	same through pmap_freepages().  Nothing owned the slot afterwards and
 *	nothing could find it, so the swap area shrank silently over a
 *	machine's lifetime.
 *
 *	The test puts a page on swap in a scratch window and then tears the
 *	window down BOTH ways, requiring the swap free-page count to come
 *	back each time.  Returns 1, 0, or -1 when it cannot run.
 */
int
pmap_releasetest()
{
	extern tlbflush();
	extern int swapalloc(), swapfree(), swap(), swapnpages;
	extern int swapasync(), swapquiesce();
	extern int pmap_writable();
	register unsigned *tp;
	register int i, pa, slot, ndx, slot0, before, ok;

	if (swapnpages <= 0)
		return (-1);

	ndx = -1;
	for (i = 0; i < NPMAPSLOT; i++)
		if (uwired[i] == W_NONE) {
			ndx = i;
			break;
		}
	if (ndx < 0)
		return (-1);

	slot0 = pmap_curslot;
	if (!pmap_useralloc(ndx))
		return (-1);
	pmap_uload(ndx);
	tp = upt[ndx];

	ok = 1;

	/*
	 *	One page, present, then pushed out to swap by hand.
	 *
	 *	pmap_writable() first: a bare store through USER_VA is a
	 *	KERNEL write, and this kernel treats a kernel-mode fault on a
	 *	user address as fatal rather than demandable.  The first
	 *	version of this test stored directly and panicked inside
	 *	itself -- measured, `page fault ... pc pmap_releasetest+0x1a4'
	 *	-- once resetwindow had zeroed the entries.
	 */
	if (!pmap_writable(ndx, (unsigned)USER_VA))
		ok = -1;
	else {
		*(unsigned *)USER_VA = 0xDDDDDDDD;
		tlbflush();
	}
	if (ok == 1 && (tp[0] & PM_V)) {
		pa = btoc(tp[0] & ~PGOFSET);
		before = swapnpages;
		slot = swapalloc();
		if (slot < 0 || swap(slot, (unsigned)ctob(pa), 0) != 0) {
			ok = -1;
		} else {
			tp[0] = PM_SWP | (slot << 12);
			(void) pmap_pageput(pa);
			upages[ndx]--;
			tlbflush();

			pmap_resetwindow(ndx);
			/*
			 *	The slot must come back: the count has to be
			 *	exactly what it was before the eviction.  The
			 *	first version of this compared `<=', which is
			 *	true when they are EQUAL -- so it failed on a
			 *	correct kernel and would have passed a leak.
			 */
			if (swapnpages != before)
				ok = 0;
		}
	} else
		ok = -1;

	/*
	 *	And the other door: an exiting process.
	 */
	if (ok == 1) {
		if (!pmap_writable(ndx, (unsigned)USER_VA))
			ok = -1;
		else {
			*(unsigned *)USER_VA = 0xEEEEEEEE;
			tlbflush();
		}
		if (ok == 1 && (tp[0] & PM_V)) {
			pa = btoc(tp[0] & ~PGOFSET);
			before = swapnpages;
			slot = swapalloc();
			if (slot < 0 ||
			    swap(slot, (unsigned)ctob(pa), 0) != 0) {
				ok = -1;
			} else {
				tp[0] = PM_SWP | (slot << 12);
				(void) pmap_pageput(pa);
				upages[ndx]--;
				tlbflush();

				pmap_freepages(ndx);
				if (swapnpages != before)
					ok = 0;
			}
		} else
			ok = -1;
	}

	if (uwired[ndx] != W_NONE) {
		pmap_uload(slot0);
		pmap_freepages(ndx);
	}
	pmap_uload(slot0);
	return (ok);
}

/*
 * pmap_brkfree -- release the pages of the address range [from, to).
 *
 *	brk() shrinking a program's data has to give the pages back; 4.3BSD's
 *	obreak() calls expand() with a negative count for exactly this.  This
 *	port demands pages lazily inside the window and had nothing to undo
 *	that, so a program that shrank its heap kept the memory for as long
 *	as it lived -- and sh's stakchk() shrinks by 512 bytes whenever its
 *	arena has slack, so it does this constantly.
 *
 *	Three states hold a resource and each is released once:
 *
 *	  present page	frame returned through pmap_pageput(), which keeps
 *			the reference counts honest when the page is COW and
 *			shared -- the frame goes only when the last holder
 *			lets go.
 *	  PM_REC	a frame the clock hand invalidated but still owns
 *	  PM_SWP	a slot on the swap device
 *
 *	TEXT is skipped, not because it cannot be in the range (brk() is
 *	bounded below the data) but because releasing a shared text frame is
 *	the text table's business and this walk must never do it by accident.
 *
 *	Returns how many entries it released, which is what lets a test see
 *	that anything happened.
 */
int
pmap_brkfree(ndx, from, to)
	int ndx;
	unsigned from, to;
{
	extern tlbflush();
	extern int swapfree();
	register unsigned *tp, e;
	register int i, pa, freed;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);

	freed = 0;
	for (i = 0; i < NUSRPTE; i++) {
		e = tp[i];
		if ((unsigned)(USER_VA + i * NBPG) < from ||
		    (unsigned)(USER_VA + i * NBPG) >= to)
			continue;
		if (e & PM_SWP) {
			swapfree(PM_SWPSLOT(e));
			tp[i] = 0;
			upages[ndx]--;
			freed++;
			continue;
		}
		if (!(e & (PM_V | PM_REC)))
			continue;	/* nothing there */
		if (e & PM_TXT)
			continue;	/* text is the text table's to free */
		pa = btoc(e & ~PGOFSET);
		tp[i] = 0;
		(void) pmap_pageput(pa);
		upages[ndx]--;
		freed++;
	}
	tlbflush();
	return (freed);
}

/*
 * pmap_brktest -- does a release range free exactly the pages it covers?
 *
 *	Runs on a scratch slot, which is the only place this boot code may
 *	allocate and then throw away whole pages.  It makes three pages
 *	present, confirms the slot's page count rose, releases the middle
 *	one's range and requires the count to fall by the right number and
 *	the entries to be empty -- and that the pages OUTSIDE the range are
 *	still mapped, because a release that takes too much is worse than
 *	one that takes too little.
 *
 *	Returns 1, 0, or -1 when it cannot run.
 */
int
pmap_brktest()
{
	extern tlbflush();
	extern int pmap_demand(), pmap_freepages();
	extern pmap_uload(), pmap_uload_identity();
	register unsigned *tp;
	register int i, n0, n1, n2, ok, slot0, slot;

	slot = -1;
	for (i = 0; i < NPMAPSLOT; i++)
		if (uwired[i] == W_NONE) {
			slot = i;
			break;
		}
	if (slot < 0)
		return (-1);

	slot0 = pmap_curslot;
	if (!pmap_useralloc(slot))
		return (-1);
	pmap_uload(slot);
	tp = upt[slot];

	/*
	 *	Three consecutive pages, DEMANDED and then written so they are
	 *	certainly present and owned by this slot.
	 *
	 *	The demand is new.  A fresh slot used to inherit the identity
	 *	map, so the stores below found memory; the window is at 1GB now
	 *	and an unwritten page is not there, which made the first store
	 *	a kernel-mode fault at 0x40000000.
	 */
	for (i = 0; i < 3; i++)
		if (pmap_demand(slot, (unsigned)(USER_VA + i * NBPG)) != 1) {
			pmap_freepages(slot);
			pmap_uload_identity();
			return (-1);
		}
	*(unsigned *)(USER_VA + 0 * NBPG) = 0x11111111;
	*(unsigned *)(USER_VA + 1 * NBPG) = 0x22222222;
	*(unsigned *)(USER_VA + 2 * NBPG) = 0x33333333;
	tlbflush();
	n0 = upages[slot];

	ok = 1;
	if (pmap_brkfree(slot, USER_VA + 1 * NBPG, USER_VA + 2 * NBPG) != 1)
		ok = 0;
	n1 = upages[slot];
	if (n1 != n0 - 1)
		ok = 0;
	if (tp[0] == 0 || tp[2] == 0)
		ok = 0;			/* outside the range: still mapped */
	if (tp[1] & PM_V)
		ok = 0;			/* inside it: gone */

	/*
	 *	And the whole window, which is what exec-time teardown and a
	 *	program that shrinks to nothing both need.
	 */
	n2 = pmap_brkfree(slot, USER_VA, USER_VA + USER_SZ);
	if (n2 <= 0)
		ok = 0;
	if (upages[slot] < 0)
		ok = 0;

	pmap_uload(slot0);
	pmap_freepages(slot);
	return (ok);
}

/*
 * pmap_cowtest -- does a forked child inherit a SWAPPED page's contents?
 *
 *	A page whose bytes are on the swap device has no frame, so a fork
 *	cannot share it and must not simply drop it: the child would start
 *	with zeros where the parent had data.  That is silent corruption,
 *	and it takes memory pressure to reach, which is why no boot check
 *	had ever seen it.
 *
 *	So the test makes the condition rather than waiting for it: write a
 *	known word to a page, push that page out to swap by hand (the three
 *	steps pmap_evict takes -- allocate a slot, write, replace the entry
 *	with the slot), then fork the slot and inspect both entries.
 *
 *	What must be true afterwards, and fails before the fix:
 *
 *	  - the parent's entry is present again and marked COW (it was made
 *	    resident rather than left pointing at the swap slot);
 *	  - the child's entry is present and COW -- not zero;
 *	  - the frame they share holds the word that was written.
 *
 *	It runs on a SCRATCH slot that it loads itself.  The kernel self-test
 *	runs with no window loaded -- pmap_curslot is -1 and USER_VA is the
 *	identity map -- and pmap_cowalloc() refuses in that state, rightly,
 *	because a real fork always happens with a window.  Loading a scratch
 *	window is safe from kernel mode: the kernel addresses everything
 *	physically, and pmap_maptest() has been writing through USER_VA the
 *	same way since it was written.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when the test cannot
 *	run (no swap, no free slot, no memory).  The caller reports the last
 *	as a skip rather than a failure -- but a skip that is silent is how a
 *	test stops testing, so it says which condition was missing.
 */
int
pmap_cowtest()
{
	extern tlbflush();
	extern int swapalloc(), swapfree(), swap(), swapnpages;
	extern int swapasync(), swapquiesce();
	extern int pmap_demand(), pmap_freepages();
	extern pmap_uload();
	register unsigned *tp, *ctp, save;
	register int i, pa, slot, parent, child, ok, slot0;
	unsigned want = 0x5A5A1234;

	if (swapnpages <= 0) {
		DT("        cowtest: no swap area\n");
		return (-1);
	}

	parent = -1;
	child = -1;
	for (i = 0; i < NPMAPSLOT; i++) {
		if (uwired[i] != W_NONE)
			continue;
		if (parent < 0)
			parent = i;
		else {
			child = i;
			break;
		}
	}
	if (parent < 0 || child < 0) {
		printf("        cowtest: no free slot pair\n");
		return (-1);
	}

	slot0 = pmap_curslot;
	if (!pmap_useralloc(parent)) {
		printf("        cowtest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(parent);		/* USER_VA is now this slot's */
	tp = upt[parent];
	save = tp[0];

	/*
	 *	Make the page present with a known word, then push it out.
	 *
	 *	Demanded first: a fresh slot no longer inherits the identity
	 *	map, so a bare store here is a kernel write to an unmapped
	 *	window and panics rather than being caught by the PM_V test
	 *	just below.
	 */
	if (pmap_demand(parent, (unsigned)USER_VA) != 1) {
		pmap_uload(slot0);
		pmap_freepages(parent);
		return (-1);
	}
	*(unsigned *)USER_VA = want;
	tlbflush();
	if (!(tp[0] & PM_V)) {
		tp[0] = save;
		tlbflush();
		pmap_uload(slot0);
		pmap_freepages(parent);
		return (-1);
	}
	pa = btoc(tp[0] & ~PGOFSET);

	slot = swapalloc();
	if (slot < 0) {
		tp[0] = save;
		tlbflush();
		pmap_uload(slot0);
		pmap_freepages(parent);
		return (-1);
	}
	if (swap(slot, (unsigned)ctob(pa), 0) != 0) {
		swapfree(slot);
		tp[0] = save;
		tlbflush();
		pmap_uload(slot0);
		pmap_freepages(parent);
		return (-1);
	}
	tp[0] = PM_SWP | (slot << 12);
	(void) pmap_pageput(pa);
	upages[parent]--;
	tlbflush();

	/*
	 *	The fork.
	 */
	ok = 1;
	if (!pmap_cowalloc(child))
		ok = 0;
	if (ok) {
		ctp = upt[child];
		/*
		 *	Four separate tests rather than one
		 *	`a && b && c && d'.  The compound form is what an
		 *	earlier version of this function used, and pcc
		 *	produced an object file truncated part-way through it
		 *	for reasons it did not report.  Whether the expression
		 *	or something else was responsible is not established;
		 *	this shape compiles, so it is the one kept.
		 */
		if (!(tp[0] & PM_V))
			ok = 0;
		if (!(tp[0] & PM_COW))
			ok = 0;
		if (!(ctp[0] & PM_V))
			ok = 0;
		if (!(ctp[0] & PM_COW))
			ok = 0;
		if (ok) {
			/*
			 *	Both entries name one frame, and it must
			 *	hold the word -- read through the identity
			 *	map, because the kernel runs on that.
			 */
			pa = btoc(tp[0] & ~PGOFSET);
			if (*(unsigned *)ctob(pa) != want)
				ok = 0;
		}
	}

	/*
	 *	Put the window back.  The frame the demand created is left
	 *	mapped by `save' being restored over it -- one page leaked
	 *	once at boot, which is cheaper than getting the reference
	 *	counts wrong here and corrupting the pool.
	 */
	tp[0] = save;
	tlbflush();
	pmap_uload(slot0);
	pmap_freepages(child);	/* returns at once if the fork never ran */
	pmap_freepages(parent);
	return (ok);
}

/*
 * pmap_marktext -- mark a present page of a slot as shared read-only text,
 * so a protection check can be exercised.
 *
 *	There is no cheap way to produce a REAL shared text page inside the
 *	boot self-test: pmap_textmap() wants an inode and a device, and the
 *	self-test runs before any file is open.  What useracc()'s B_WRITE
 *	path has to get right is the PROTECTION decision -- an entry with
 *	PM_TXT set must be refused -- and that is exactly what this sets.  It
 *	tests the check, not the text-mapping machinery, and the name says so
 *	rather than pretending to be more.
 *
 *	Returns 1 if the page is present now and PM_TXT was set on it.
 */
int
pmap_marktext(ndx, va)
	int ndx;
	unsigned va;
{
	register unsigned *tp;

	if (!pmap_demand(ndx, va))
		return (0);
	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);
	tp[UPTX(va)] |= PM_TXT;
	return (1);
}

/*
 * pmap_loaded() -- which slot's page table the CPU is reading USER_VA
 * through, or -1 for the identity map.
 *
 *	pmap_curslot is static, and stays that way: it is the pmap's own
 *	state and nothing outside this file should be able to set it.  But a
 *	self-test that loads a scratch window and gives it back needs to know
 *	what was there BEFORE, so there is one read-only accessor rather than
 *	an exported variable that anyone could write.
 */
int
pmap_loaded()
{

	return (pmap_curslot);
}

/*
 * pmap_freeslot -- an unused process slot, or -1.
 *
 *	A test that needs a window of its own asks for one here rather than
 *	walking the slot array itself: NPMAPSLOT and the w_ired[] states are
 *	this file's business, and a test that hardcoded them would go on
 *	compiling after the array changed shape and quietly test the wrong
 *	slot.
 */
int
pmap_freeslot()
{
	register int i;

	for (i = 0; i < NPMAPSLOT; i++)
		if (uwired[i] == W_NONE)
			return (i);
	return (-1);
}

/*
 * pmap_maptest -- does changing the mapping actually change what an address
 * means?
 *
 * The decisive test for a context switch, because every other kind of
 * "memory is shared" bug looks the same from outside.  Two pages are mapped
 * at USER_VA in turn, a different byte is written through each, and the
 * first is mapped again and read.  If the TLB is not flushed the read still
 * goes to the second page and the answer is wrong.
 *
 * It edits the table that is LOADED, which used to be the single UPT and is
 * now the current slot's.  With no slot loaded -- the usual case during the
 * boot checks -- that is the identity table, and the entries are put back
 * afterwards.
 *
 * Returns 1 for correct, 0 for a stale translation.
 */
pmap_maptest()
{
	extern tlbflush();
	extern int pmap_useralloc(), pmap_freepages();
	extern pmap_uload(), pmap_uload_identity();
	register int a, b, ok, ndx;
	register unsigned *tp, save;

	/*
	 *	A SLOT, LOADED, because that is the only thing the page
	 *	directory is ever pointed at.  This used to write into UPT when
	 *	no slot was loaded, which worked while UPT was the window's
	 *	identity fallback and the page directory named it.  The window
	 *	is at 1GB and UPT is not wired to anything now, so writing a
	 *	page table entry there installed nothing and the store to
	 *	USER_VA below faulted at 0x40000000 -- which is exactly what it
	 *	looked like from the console.
	 */
	ndx = 76;
	if (!pmap_useralloc(ndx))
		return (-1);
	pmap_uload(ndx);

	a = pmap_alloc(1);
	b = pmap_alloc(1);
	if (a == 0 || b == 0) {
		pmap_freepages(ndx);
		pmap_uload_identity();
		return (-1);		/* no memory to test with */
	}

	tp = upt[ndx];
	save = tp[0];

	tp[0] = ctob(a) | PM_V | PM_RW | PM_U;
	tlbflush();
	*(char *)USER_VA = 0x11;

	tp[0] = ctob(b) | PM_V | PM_RW | PM_U;
	tlbflush();
	*(char *)USER_VA = 0x22;

	tp[0] = ctob(a) | PM_V | PM_RW | PM_U;
	tlbflush();
	ok = (*(char *)USER_VA == 0x11);

	tp[0] = save;
	tlbflush();
	pmap_free(a, 1);
	pmap_free(b, 1);
	pmap_freepages(ndx);
	pmap_uload_identity();
	return (ok);
}

/*
 * pmap_canalloc -- is there room for one more process window?
 *
 * Asked by fork before it creates a child, so that a system at its limit
 * refuses with EAGAIN -- which every program handles -- rather than starting
 * a process with nowhere to run.
 */
/*
 * How much room a fork needs before it is allowed.
 *
 *	With copy-on-write and demand paging a fork allocates one page -- the
 *	child's page table -- and nothing else.  So the test cannot be "the
 *	whole window fits": that was true when a fork copied every page, and
 *	keeping it now would refuse a fork that costs 4KB.
 *
 *	It cannot be "one page" either, or a fork would be allowed into a pool
 *	with nothing left, and the child would die on its first stack push
 *	instead of its parent getting EAGAIN.  A child needs room to start:
 *	the table, the pages exec will instantiate on its behalf, and a
 *	little slack to run in.
 *
 *	PMRESERVE is that margin, and it is a policy number rather than a
 *	derived one.  Without a swap device, running out of memory is fatal
 *	to whichever process touches next -- there is nowhere to put a page
 *	-- so the reserve is what keeps the failure at a fork() a program
 *	can handle rather than a signal it cannot.  Stage 5 (swap) is what
 *	would let the machine go past this instead of refusing.
 */
#define	PMRESERVE	32

pmap_canalloc()
{

	return (pfree_count >= PMRESERVE);
}

/*
 * pmap_swapoutslot -- move a whole process's memory to swap.
 *
 *	This is 4.3BSD's swapout() at the level of the page table: every page
 *	the process actually has goes to the swap area and the entry is left
 *	holding the slot.  The page table therefore BECOMES the swap map --
 *	which is what upstream keeps in u_dmap/u_smap, an array of page table
 *	entries in the u area.  Same idea, and here it needs no extra space.
 *
 *	What is deliberately not swapped:
 *
 *	  text     shared and file-backed; dropping our reference is enough.
 *		   Every other user keeps their page and a later exec re-reads
 *		   from the inode.  Upstream detaches the text and may write
 *		   it to the drum; with the text table (stage 4) the inode is
 *		   the backing store, so the drum is not needed for this.
 *	  COW      another process maps it and its contents must survive.
 *
 *	Returns the number of pages written, or -1 if swap ran out.  On -1 the
 *	pages already written stay on swap -- they are still correct there and
 *	still named by their entries -- and the caller must not mark the
 *	process swapped out.
 */
int
pmap_swapoutslot(ndx)
	int ndx;
{
	extern tlbflush();
	register unsigned *tp, e;
	register int i, pa, slot, done;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);

	done = 0;
	for (i = 0; i < NUSRPTE; i++) {
		e = tp[i];
		if (e & PM_FOD) {
			/*
			 *	Text already given back.  The mapping is
			 *	still this process's, so the name has to
			 *	survive the swap-out -- and it does, because
			 *	the pte is left exactly as it is.  What must
			 *	NOT happen is the reference going away: a
			 *	swap-out is not a detach, and the process
			 *	will fault this page back in when it runs.
			 */
			continue;
		}
		if (!(e & PM_V))
			continue;
		if (e & PM_TXT) {
			/*
			 *	TEXT STAYS MAPPED, and that is a correction
			 *	rather than a shortcut.
			 *
			 *	This used to detach the text -- drop the
			 *	table's reference and clear the entry, on the
			 *	reasoning that "one fewer sharer is all that
			 *	process being gone means".  The reasoning is
			 *	fine; the consequence was not, because
			 *	nothing puts the text BACK.  pmap_swapinslot()
			 *	faults in exactly the PM_SWP entries, and a
			 *	cleared text entry is not one of them, so a
			 *	swapped-out process came back with its text
			 *	ABSENT -- and the first instruction fetch
			 *	demanded a fresh anonymous page, which is
			 *	zeroed.
			 *
			 *	The symptom was a program executing
			 *	"add %al,(%eax)" for ever:
			 *
			 *	    page fault at pc 20001d8
			 *	    address 0, pid 23 (update) killed
			 *	      code: 00 00 00 00 00 00 00 00
			 *
			 *	`update` sleeps in pause() and is the first
			 *	program here to be swapped out, which is why
			 *	it was the only one that found it.
			 *
			 *	Keeping text mapped is also the cheaper
			 *	choice: text is shared and read-only, so a
			 *	swapped-out process pins no private memory by
			 *	keeping it.  Upstream can afford to detach
			 *	because it has a way to re-establish the
			 *	mapping (xlink on swap-in, plus fill-on-demand
			 *	pte's); until that exists here, dropping the
			 *	entry loses the page for good.
			 */
			continue;
		}
		if (e & PM_COW)
			continue;	/* somebody else's contents */
		pa = btoc(e & ~PGOFSET);
		if (pmap_pagerefs(pa) != 1)
			continue;
		slot = swapalloc();
		if (slot < 0)
			return (-1);
		/*
		 *	ASYNCHRONOUS, for the same reason the clock's write is:
		 *	this loop moves a whole process out, and a hundred
		 *	synchronous writes in one kernel context stall the
		 *	machine for the whole of it.  That is exactly what the
		 *	pageout daemon's comment says makes it unable to pay --
		 *	the cost is proportional to the resident set and the
		 *	benefit is zero unless the I/O overlaps execution.
		 *
		 *	A page whose write is still in flight is safe to leave
		 *	as PM_SWP: the fault path calls swapquiesce() before
		 *	reading it, so a process swapped out and immediately
		 *	swapped back waits for the settle rather than reading a
		 *	half-written page.
		 */
		if (swapasync(slot, (unsigned)ctob(pa)) != 0) {
			swapfree(slot);
			return (-1);
		}
		/*
		 *	swapasync() may have slept (geteblk), and the process
		 *	being swapped out is not frozen while it does: it can
		 *	be woken, fault, fork or exit.  Re-check the decision
		 *	before overwriting the entry and releasing the frame,
		 *	exactly as pmap_evict() does.  A stale one is dropped:
		 *	wait for the write, give the slot back, keep going.
		 */
		if (!pmap_evictstill(ndx, tp, i, e, pa)) {
			static int stalesaid;

			if (stalesaid < 8) {
				stalesaid++;
				printf("pmap_swapoutslot: slot %d i %d stale after swapasync\n",
				    ndx, i);
			}
			(void) swapquiesce(slot);
			swapfree(slot);
			continue;
		}
		tp[i] = PM_SWP | (slot << 12);
		(void) pmap_pageput(pa);
		upages[ndx]--;
		done++;
	}
	if (pmap_curslot == ndx)
		tlbflush();
	return (done);
}

/*
 * pmap_swapinslot -- bring a swapped-out process's memory back.
 *
 *	Every PM_SWP entry is faulted back.  Anything that fails leaves its
 *	entry as it was, so a second attempt picks up where this one stopped.
 *	Returns the number of pages read in, or -1 if a frame was unavailable.
 */
int
pmap_swapinslot(ndx)
	int ndx;
{
	register unsigned *tp;
	register int i, done;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);

	done = 0;
	for (i = 0; i < NUSRPTE; i++) {
		if (!(tp[i] & PM_SWP))
			continue;
		if (!pmap_demand(ndx, (unsigned)(USER_VA + i * NBPG)))
			return (-1);
		done++;
	}
	return (done);
}

/*
 * pmap_swappedcount -- how many pages of this slot are on swap?
 */
int
pmap_swappedcount(ndx)
	int ndx;
{
	register unsigned *tp;
	register int i, n;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0)
		return (0);
	for (i = 0, n = 0; i < NUSRPTE; i++)
		if (tp[i] & PM_SWP)
			n++;
	return (n);
}

/*
 * ---------------------------------------------------------------------
 * The clock: two hands over the resident pages.
 *
 *	This is 4.3BSD's pageout() scanner (vm_page.c), and the mechanism it
 *	needs here is smaller than upstream's because the port frees only
 *	pages with a single owner.
 *
 *	Upstream walks a core map -- one entry per physical page saying which
 *	process and which virtual page names it -- because a VAX page can be
 *	shared and the scanner must find every mapper.  Here a page with
 *	pmap_pagerefs() == 1 has exactly one page-table entry naming it, so
 *	the entry IS the ownership record and the hands can walk page tables.
 *	Shared text and copy-on-write pages are skipped: text is backed by its
 *	inode, and a COW page belongs to whoever writes it first.
 *
 *	The reference simulation is two bits:
 *
 *	  front hand	clear PM_V, set PM_REC.  The frame is not freed and the
 *			refcount does not change; the page merely stops being
 *			valid, so the next touch faults.  One 4KB write per page
 *			examined instead of a disk transfer.
 *	  back hand	if the entry is still PM_REC, nobody touched it in the
 *			interval and it goes to swap.  If PM_V is set again, the
 *			hardware earned it another lap.
 *
 *	Both hands skip slots with no table WITHOUT consuming budget, so a
 *	revolution costs the resident pages and not NPMAPSLOT * NUSRPTE.
 *	That matters: eighty-four slots of 256 entries is 21504 positions, and
 *	a hand that spent its budget on empty windows would never finish a lap
 *	on a machine running four processes.
 *
 *	The spacing is the grace period: upstream's HANDSPREAD, and the same
 *	512 pages is right here -- long enough that a page in a working set is
 *	touched before the back hand arrives, short enough that dead pages do
 *	not wait.
 */
#define	PMPSCANSPREAD	512	/* pages between the two hands */

static int	scanfront;	/* next page the front hand examines */
static int	scanback;	/* next page the back hand examines */
static int	scantotal = -1;	/* NPMAPSLOT * NUSRPTE, computed once */

/*
 * pmap_scanstep -- advance pos to the next position whose slot has a table.
 *
 *	Returns -1 when no slot has a table, which is the boot case and the
 *	reason this cannot be a do/while: with no user process there is no
 *	position to find and the caller must not spin.
 */
static int
pmap_scanstep(pos)
	int pos;
{
	register int n, i;

	if (scantotal < 0)
		scantotal = NPMAPSLOT * NUSRPTE;
	n = scantotal;
	for (i = 0; i < n; i++) {
		if (++pos >= n)
			pos = 0;
		if (uwired[pos / NUSRPTE] == W_OWN &&
		    upt[pos / NUSRPTE] != 0)
			return (pos);
	}
	return (-1);
}

/*
 * pmap_evictok -- is the eviction decision still true?
 *
 *	The clock decides on a page, then writes it to swap, and the write
 *	BLOCKS.  Everything else in the machine runs while it blocks, so the
 *	decision has to be checked again before it is acted on.  This is that
 *	check, in one place, so the scan and the boot self-test cannot
 *	disagree about what "still true" means.
 *
 *	Returns 1 if the page is still this pass's to evict.
 */
int
pmap_evictok(ndx, tp, i, e, pa)
	int ndx, i, pa;
	unsigned *tp, e;
{

	/*
	 *	The slot's table is the one the decision was made about.  A
	 *	reaped slot can be handed straight to another process, and
	 *	that process gets a table of its own -- or, after
	 *	pmap_freepages(), no table at all.  Either way `tp' may name
	 *	a page that has gone back to the pool.
	 */
	if (upt[ndx] != tp)
		return (0);
	/*
	 *	The entry still says exactly what it said.  This catches the
	 *	owner faulting the page back (pmap_demand's PM_REC arm sets
	 *	PM_V on the same frame) and the owner exiting (the entry
	 *	becomes zero).  It also covers a slot handed to a new process,
	 *	because a fresh window starts with zeroed entries.
	 */
	if (tp[i] != e)
		return (0);
	/*
	 *	It is still an invalidated page that a frame is held for.  The
	 *	first half is implied by the entry test for every caller that
	 *	got `e' from a PM_REC read, but it is stated here because the
	 *	test is also called directly.
	 */
	if (!(e & PM_REC) || (e & PM_V))
		return (0);
	/*
	 *	Nobody else names the frame.  A fork during the write makes the
	 *	page copy-on-write and adds a reference; evicting it then would
	 *	take the page out from under the child.
	 */
	if (pmap_pagerefs(pa) != 1)
		return (0);
	return (1);
}

/*
 * pmap_evicttest -- does the eviction decision survive the sleep?
 *
 *	The clock decides on a page, writes it to swap, and BLOCKS in the
 *	write.  Every other process runs in that window.  Three things can
 *	happen to the page, and each of them means the frame is no longer
 *	the scan's to free:
 *
 *	  the owner faults it back in -- revalidated, same frame, PM_V set;
 *	  the owner exits            -- entry cleared, the frame is back in
 *	                                the pool;
 *	  the page is forked         -- a second table now names the frame.
 *
 *	pmap_evictok() is that check.  This drives it through all three,
 *	starting with the CONTROL -- an unchanged page must still be
 *	evictable, or a check that answers "no" to everything would pass.
 *
 *	The state is built by hand rather than by running the clock, because
 *	the point is the decision's truth at an instant, and a real clock
 *	pass would have to be raced to reach the same instant.  Each step
 *	sets the entry exactly as the function named beside it sets it.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when it cannot run.
 */
int
pmap_evicttest()
{
	extern tlbflush();
	extern int pmap_demand(), pmap_freepages(), pmap_evictok();
	extern pmap_uload(), pmap_pageput();
	register unsigned *tp, e, rec;
	register int slot, slot0, pa, i, ok;
	unsigned want = 0xC0FFEE01;

	slot = pmap_freeslot();
	if (slot < 0) {
		printf("        evicttest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	if (!pmap_useralloc(slot)) {
		printf("        evicttest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(slot);
	tp = upt[slot];

	if (pmap_demand(slot, (unsigned)USER_VA) != 1) {
		pmap_uload(slot0);
		pmap_freepages(slot);
		return (-1);
	}
	*(unsigned *)USER_VA = want;
	tlbflush();
	pa = btoc(tp[0] & ~PGOFSET);
	i = 0;

	/*
	 *	Put it in the state the clock leaves a page in: invalidated,
	 *	frame kept.  Built by hand with the same expression
	 *	pmap_recmark() uses, because recmark refuses a slot with one
	 *	page (it will not reduce a process to nothing).
	 */
	rec = (tp[0] & ~(PM_V|PM_A)) | PM_REC;
	tp[0] = rec;
	tlbflush();
	e = tp[0];

	ok = 1;
	/* CONTROL: nothing moved, so the decision holds. */
	if (pmap_evictok(slot, tp, i, e, pa) != 1)
		ok = 0;

	/* THE OWNER FAULTS IT BACK: exactly pmap_demand's PM_REC arm. */
	tp[0] = ctob(pa) | PM_V | PM_RW | PM_U;
	if (pmap_evictok(slot, tp, i, e, pa) != 0)
		ok = 0;
	tp[0] = rec;
	if (pmap_evictok(slot, tp, i, e, pa) != 1)
		ok = 0;			/* and back to a candidate */

	/* THE PAGE IS FORKED: a second table names the frame. */
	pmap_pageincref(pa);
	if (pmap_evictok(slot, tp, i, e, pa) != 0)
		ok = 0;
	(void) pmap_pageput(pa);	/* back to one name */
	if (pmap_evictok(slot, tp, i, e, pa) != 1)
		ok = 0;

	/*
	 *	THE SLOT'S TABLE IS REPLACED: the decision was about a table
	 *	that is no longer this slot's.
	 */
	if (slot + 1 < NPMAPSLOT) {
		register unsigned *other = tp;

		if (pmap_evictok(slot, other, i, e, pa) != 1)
			ok = 0;
		/* a table that is not upt[slot] cannot be the one decided on */
		if (pmap_evictok(slot + 1, other, i, e, pa) != 0)
			ok = 0;
	}

	/*
	 *	THE OWNER EXITS: the entry is cleared and the frame goes back.
	 *	This one frees the frame, so it is last.
	 */
	tp[0] = 0;
	(void) pmap_pageput(pa);
	if (pmap_evictok(slot, tp, i, e, pa) != 0)
		ok = 0;


	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(slot);
	return (ok);
}

/*
 * pmap_puttest -- does a second put of one frame free it twice?
 *
 *	pmap_pageput() hands a frame back when its reference count reaches
 *	one, and a put with NO reference left is the second half of a double
 *	free.  The guard refuses that one, and refusing it is the difference
 *	between a diagnostic and a pool that hands one frame to two owners.
 *
 *	THE CONTROL IS THE FIRST PUT.  It must free the frame and report 1;
 *	a guard that quietly refused everything would pass a test that only
 *	checked the second put.
 *
 *	The frame is allocated again at the end, which also shows the pool
 *	is still coherent -- a double free that got as far as the bitmap
 *	would leave a frame that can be handed out twice, and this is where
 *	that would show.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when it cannot run.
 */
int
pmap_puttest()
{
	extern int pmap_freecount();
	extern pmap_pageput();
	register int pa, fc, ok;

	pa = pmap_alloc(1);
	if (pa == 0) {
		printf("        puttest: no frame\n");
		return (-1);
	}
	ok = 1;
	fc = pmap_freecount();

	/* CONTROL: the first put frees it and says so. */
	if (pmap_pageput(pa) != 1)
		ok = 0;
	if (pmap_freecount() != fc + 1)
		ok = 0;

	/*
	 *	THE DOUBLE PUT: the frame is already in the pool, so this must
	 *	be refused and must not add a second free.
	 */
	if (pmap_pageput(pa) != 0)
		ok = 0;
	if (pmap_freecount() != fc + 1)
		ok = 0;

	/*
	 *	THE POOL IS STILL COHERENT: a frame comes back out, and giving
	 *	it back again leaves the count where the test found it -- which
	 *	also means the test leaks nothing.
	 */
	{
		register int again;

		again = pmap_alloc(1);
		if (again == 0)
			ok = 0;
		else if (pmap_freecount() != fc)	/* one frame taken */
			ok = 0;
		else if (pmap_pageput(again) != 1)
			ok = 0;
		else if (pmap_freecount() != fc + 1)
			ok = 0;
	}

	return (ok);
}

/*
 * pmap_pagescan -- run the clock for `budget' pages.  Returns frames freed.
 *
 *	The front hand invalidates; the back hand evicts what stayed invalid.
 *	Neither touches a page with more than one owner, a text page, or the
 *	last page of a process -- a process with nothing resident cannot fault
 *	anything back in, so the swap-out path is what handles "this process
 *	has nothing", not the scanner.
 */
int
pmap_pagescan(budget, doclear)
	int budget;
	int doclear;
{
	extern tlbflush();
	extern int swapalloc(), swapfree(), swap();
	register unsigned *tp, e;
	register int n, i, ndx, pa, slot, freed;

	if (scantotal < 0)
		scantotal = NPMAPSLOT * NUSRPTE;

	/*
	 *	Put the back hand a spread behind the front one the first
	 *	time, so the first lap does not immediately evict pages the
	 *	front hand has only just invalidated.
	 */
	if (scanfront == 0 && scanback == 0) {
		for (i = 0; i < PMPSCANSPREAD; i++) {
			n = pmap_scanstep(scanfront);
			if (n < 0)
				break;
			scanfront = n;
			scanback = 0;
		}
	}

	freed = 0;
	for (i = 0; i < budget; i++) {
		/*
		 *	---- the front hand ----
		 */
		cnt.v_scan++;		/* entries examined, cumulative */
		n = pmap_scanstep(scanfront);
		if (n < 0)
			break;
		scanfront = n;
		ndx = n / NUSRPTE;
		/*
		 *	Process 0's memory is the kernel's.  It cannot be
		 *	swapped -- there is no process context to swap it back
		 *	into -- and evicting it takes the pages out from under
		 *	the bootstrap self-test, which is what happened: the
		 *	idle window was present when it was made and empty by
		 *	the time the clock section ran.
		 */
		if (ndx == pmap_idle_ndx)
			continue;
		tp = upt[ndx];
		e = tp[n % NUSRPTE];
		if ((e & PM_V) && !(e & (PM_TXT|PM_COW))) {
			pa = btoc(e & ~PGOFSET);
			/*
			 *	Two user pages, not one.  The clock must not
			 *	be what reduces a process to nothing -- that is
			 *	a decision for the swapper, which moves the
			 *	whole address space -- so it stops short of the
			 *	last one.
			 */
			/*
			 *	SECOND CHANCE: a page the CPU has touched since
			 *	the last pass is not a candidate.  Clear the
			 *	reference and leave it, which is what makes this
			 *	a CLOCK rather than a sweeper -- and what makes
			 *	the pageout daemon safe to run on a machine at
			 *	capacity.
			 *
			 *	Without it the front hand invalidated every page
			 *	it met, hot or cold, so a daemon that ran the
			 *	clock every second forced a fault on a page that
			 *	was about to be used again.  Measured on
			 *	mempress2 with the daemon enabled: 74823 frame
			 *	allocations against 72265 without it, and the
			 *	workload stopped finishing at all.
			 *
			 *	PM_A was one of the port's dead bits -- defined,
			 *	set by the CPU on every access, read by nothing.
			 */
			if ((e & PM_A) && pmap_pagerefs(pa) == 1) {
				/*
				 *	A hot page is skipped.  Whether its
				 *	reference is CLEARED is the caller's
				 *	decision, and that is what makes a
				 *	second hand possible at all: a peeker
				 *	(the pageout daemon) leaves PM_A set,
				 *	so the fault-driven hand still sees the
				 *	page as hot and leaves it alone too.
				 *
				 *	The first version always cleared it, so
				 *	the daemon's pass made pages look cold
				 *	to the next fault-driven pass -- and
				 *	swap went from a 3271-page peak to
				 *	full.  Two callers at different rates
				 *	break a bit that only means anything
				 *	relative to one hand.  This is the fix.
				 */
				if (doclear)
					tp[n % NUSRPTE] = e & ~PM_A;
				continue;
			}
			if (pmap_pagerefs(pa) == 1 && pmap_slotpages(ndx) > 1) {
				/*
				 *	Invalidate and keep the frame and the
				 *	dirty bit.  PM_A goes: it is clear, so
				 *	the page was not touched since the last
				 *	pass.
				 */
				tp[n % NUSRPTE] = (e & ~(PM_V|PM_A)) | PM_REC;
				if (pmap_curslot == ndx)
					tlbflush();
			}
		}

		/*
		 *	---- the back hand ----
		 */
		n = pmap_scanstep(scanback);
		if (n < 0)
			break;
		scanback = n;
		ndx = n / NUSRPTE;
		if (ndx == pmap_idle_ndx)
			continue;	/* process 0's memory is not pageable */
		tp = upt[ndx];
		e = tp[n % NUSRPTE];
		if (!(e & PM_REC) || (e & PM_V))
			continue;	/* reclaimed, or not a candidate */
		pa = btoc(e & ~PGOFSET);
		if (pmap_pagerefs(pa) != 1)
			continue;
		/*
		 *	THE SAFERSS PROTECTION, applied where upstream applies it:
		 *	the front hand may have invalidated the page (a reclaim is
		 *	cheap and revalidates on touch), but the BACK hand must not
		 *	page a small process's working set out.  Put the entry back
		 *	the same way the no-swap branch below does.
		 */
		if (pmap_small(ndx)) {
			tp[n % NUSRPTE] = ctob(pa) | PM_V | PM_RW | PM_U;
			if (pmap_curslot == ndx)
				tlbflush();
			continue;
		}
		/*
		 *	Nobody touched it.  It has to go to SWAP, because an
		 *	anonymous page's contents exist nowhere else -- "clean,
		 *	so just drop it" is only valid for a page that came
		 *	from the swap area, and this port frees the slot when
		 *	it pages one back in.
		 */
		slot = swapalloc();
		if (slot < 0) {
			/*
			 *	No swap space.  Put it back rather than lose
			 *	it; the next lap tries again.
			 */
			tp[n % NUSRPTE] = ctob(pa) | PM_V | PM_RW | PM_U;
			if (pmap_curslot == ndx)
				tlbflush();
			continue;
		}
		if (swap(slot, (unsigned)ctob(pa), 0) != 0) {
			swapfree(slot);
			tp[n % NUSRPTE] = ctob(pa) | PM_V | PM_RW | PM_U;
			if (pmap_curslot == ndx)
				tlbflush();
			continue;
		}
		/*
		 *	RE-VALIDATE THE DECISION: swap() SLEPT.
		 *
		 *	The entry above was chosen, then swap() blocked on the
		 *	synchronous write, and while it blocked other processes
		 *	ran.  Three things can happen to this page in that
		 *	window, and all three mean the frame is no longer this
		 *	pass's to free:
		 *
		 *	  the owner faults it back in -- pmap_demand()'s PM_REC
		 *	  arm revalidates the same frame at the same address;
		 *
		 *	  the owner exits -- pmap_resetwindow() clears the entry
		 *	  and gives the frame back, so it is in the pool now;
		 *
		 *	  the slot is reaped and handed to another process, and
		 *	  tp no longer describes the table this decision was
		 *	  made about.
		 *
		 *	Acting on the stale decision wrote a swap entry into a
		 *	table that no longer belonged to that process -- or
		 *	straight into a freed page if the table itself had gone
		 *	-- and freed a frame the pool had already taken back.
		 *	That is the "pmap_free: click X is already free" seen
		 *	once under oomtest, where children are killed while the
		 *	clock is mid-pass, and it is a use-after-free of a page
		 *	table as well as a double free.
		 *
		 *	So the table and the entry are compared against what was
		 *	decided on.  A mismatch abandons the eviction: the slot
		 *	goes back, the frame stays with whoever owns it now, and
		 *	the page still says what it said.  The entry test alone
		 *	would do; the table-identity test costs one pointer
		 *	compare and catches a slot whose table was replaced.
		 */
		if (!pmap_evictok(ndx, tp, n % NUSRPTE, e, pa)) {
			swapfree(slot);
			continue;
		}
		tp[n % NUSRPTE] = PM_SWP | (slot << 12);
		(void) pmap_pageput(pa);
		upages[ndx]--;
		freed++;
		if (pmap_curslot == ndx)
			tlbflush();
	}
	return (freed);
}

/*
 * pmap_fault -- can the memory system resolve this fault?
 *
 *	Returns 1 if it did and the instruction should be re-run, 0 if this is
 *	a real fault and the process should get a signal.
 *
 *	THE BUG THIS EXISTS FOR.  The trap handler used to ask pmap_demand()
 *	about every page fault, and pmap_demand() answers 1 for any PRESENT
 *	page -- correctly, since its callers mean "make sure this is here".
 *	But a write to read-only text IS a fault on a present page: the error
 *	code says present (bit 0), pmap_cowfault() declines because the entry
 *	is PM_TXT and not PM_COW, and then pmap_demand() said "already there",
 *	the instruction was re-run, faulted again, and the machine span
 *	forever with no output at all.
 *
 *	So the decision has to be made from the error code, which is the
 *	hardware's own statement of what happened:
 *
 *	  present + write	only a COW break can help
 *	  present + read	a protection violation, full stop
 *	  not present		demand paging, or a reclaim, or swap-in
 *
 *	That is 4.3BSD's structure too -- its trap handler tests the VAX
 *	protection code and only falls into the pager for a page that is not
 *	valid.
 */
int
/*
 *	Returns 0 for a fault not resolved, 1 for one served from memory and
 *	2 for one that had to read the swap device or the executable.  The
 *	caller (trap.c) turns that into ru_minflt or ru_majflt; the split
 *	lives here because only this file knows which path was taken, and it
 *	stays a return value because this file does not include user.h.
 */
/*
 *	pmap_fault -- resolve a page fault.
 *
 *	Returns 0 if the fault cannot be served (a real bad address), 1 for a
 *	minor fault, 2 for one that read the page back from swap or from the
 *	executable, and 3 if it could not be served because THE MACHINE IS
 *	OUT OF MEMORY -- which is a different thing from a bad address and is
 *	the difference between a user seeing "your program has a bug" and
 *	"the machine ran out".
 */
pmap_fault(ndx, va, code)
	int ndx;
	unsigned va;
	int code;
{
	extern int pmap_cowfault();
	register int r;

	faultkind = 0;
	if (code & 1) {
		if ((code & 2) && pmap_cowfault(ndx, va))
			return (faultkind ? 2 : 1);
		return (0);
	}
	r = pmap_demand(ndx, va);
	if (r == 0)
		return (faultkind == 3 ? 3 : 0);
	return (faultkind ? 2 : 1);
}

/*
 *	pmap_pte -- the raw page-table entry for (slot, address), or 0.
 *
 *	For the fault report in trap.c, which can say WHERE a fault happened
 *	and who took it but not WHY the pager declined.  The entry is the why:
 *	present + write-protected is a COW break that was refused, and the
 *	PM_ bits say whether the page was shared text, private COW, fill on
 *	demand, or swapped.  Exported rather than decoded in trap.c so that
 *	the bit layout stays in the one file that owns it.
 */
unsigned
pmap_pte(ndx, va)
	int ndx;
	unsigned va;
{
	if (ndx < 0 || ndx >= NPMAPSLOT)
		return (0);
	if (va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	if (upt[ndx] == 0)
		return (0);
	return (upt[ndx][UPTX(va)]);
}

/*
 * The census, for the "no frame" message: where did the pool go?
 *
 *	Four numbers, because the four cases are different bugs.  Present
 *	pages are in use.  Invalidated ones are resident but marked for the
 *	clock hand.  Swap ones are off the machine.  Shared ones have more
 *	than one owner, which is the one thing nothing may evict -- a pool
 *	that drains with a large shared count is a refcount leak, not a
 *	shortage.
 */
void
pmap_census()
{
	register unsigned *tp, e;
	register int i, n, pa;
	int present, rec, swp, shared, slots, dirty, upsum, accessed, uniq;

	present = rec = swp = shared = slots = 0;
	dirty = upsum = accessed = 0;
	for (n = 0; n < NPMAPSLOT; n++) {
		if (uwired[n] != W_OWN || (tp = upt[n]) == 0)
			continue;
		slots++;
		upsum += upages[n];
		for (i = 0; i < NUSRPTE; i++) {
			e = tp[i];
			if (e & PM_SWP) {
				swp++;
				continue;
			}
			if (e & PM_REC) {
				rec++;
				continue;
			}
			if (!(e & PM_V))
				continue;
			present++;
			if (e & PM_D)
				dirty++;
			if (e & PM_A)
				accessed++;
			pa = btoc(e & ~PGOFSET);
			if (pmap_pagerefs(pa) != 1)
				shared++;
		}
	}
	/*
	 *	UNIQUE FRAMES, and that is the number that settles who is
	 *	holding the machine's memory.
	 *
	 *	`present' counts ENTRIES, so a shared text page appears once per
	 *	slot that names it and the total can exceed the pool while
	 *	nothing is wrong.  What has to balance is: unique frames named
	 *	by the page tables, plus free frames, against the whole pool.
	 *	A gap there means frames are allocated and named by nothing --
	 *	a leak, and the one thing no policy can paper over.
	 */
	uniq = 0;
	if (pmap_hi > pmap_lo) {
		static char used[16384];
		register int pg, npg = pmap_hi - pmap_lo;

		if (npg <= (int)sizeof(used)) {
			for (pg = 0; pg < npg; pg++)
				used[pg] = 0;
			for (n = 0; n < NPMAPSLOT; n++) {
				if (uwired[n] != W_OWN || (tp = upt[n]) == 0)
					continue;
				for (i = 0; i < NUSRPTE; i++) {
					e = tp[i];
					if (!(e & PM_V) || (e & PM_REC))
						continue;
					pg = btoc(e & ~PGOFSET) - pmap_lo;
					if (pg >= 0 && pg < npg && !used[pg]) {
						used[pg] = 1;
						uniq++;
					}
				}
			}
		}
	}
	{
		extern int swapused(), nswap;

		/*
		 *	The bitmap's own count, next to swapnpages and the
		 *	number of PM_SWP entries.  "swap 0" with "used 0" and
		 *	no PM_SWP entries means the area was never enabled;
		 *	"used 4064" with no entries means slots leaked.
		 */
		printf("pmap census: slots %d present %d reclaimed %d swapped %d shared %d bitmap %d\n",
		    slots, present, rec, swp, shared, swapused());
		{
			/*
			 *	WHO ELSE HOLDS A FRAME.  The text table can hold
			 *	a page that no slot currently names (its entries
			 *	are fill-on-demand, with no PM_V), and each
			 *	owned slot holds NCHUNK pages of page table.
			 *	These are the two candidates that are neither
			 *	free nor user-mapped.
			 */
			extern struct textpage textpage[];
			register int ti, tcnt = 0, tabs = 0;

			for (ti = 0; ti < NTEXTPAGE; ti++)
				if (textpage[ti].tp_inuse &&
				    textpage[ti].tp_pa != 0)
					tcnt++;
			for (n = 0; n < NPMAPSLOT; n++)
				if (uwired[n] == W_OWN)
					tabs += NCHUNK;
			/*
			 *	AND THE FREE LIST ITSELF.  pfree_count is a
			 *	counter; PMFREE() is the bitmap.  If they
			 *	disagree, every "no frame" decision in the
			 *	kernel is being made from a wrong number, and
			 *	the gap would be frames that ARE free but
			 *	unaccounted for -- a bookkeeping bug, not a
			 *	leak.
			 */
			{
				register int p, nfree = 0;

				for (p = pmap_lo; p < pmap_hi; p++)
					if (PMFREE(p))
						nfree++;
				printf("pmap census: held text %d tables %d bitmapfree %d count %d\n",
				    tcnt, tabs, nfree, pfree_count);
				/*
				 *	AND WHERE THE REST ARE.  A frame that is
				 *	not free and not named by any page table
				 *	is charged to something; its ADDRESS says
				 *	what, because the kernel's own regions
				 *	(identity map, buffers, page tables) sit
				 *	in known places.
				 */
				{
					register int p, miss = 0, shown = 0;
					static char u2[16384];

					if (pmap_hi - pmap_lo <= (int)sizeof(u2)) {
						for (p = 0; p < pmap_hi - pmap_lo; p++)
							u2[p] = 0;
						for (n = 0; n < NPMAPSLOT; n++) {
							if (uwired[n] != W_OWN ||
							    (tp = upt[n]) == 0)
								continue;
							for (i = 0; i < NUSRPTE; i++) {
								e = tp[i];
								if (!(e & PM_V) ||
								    (e & PM_REC))
									continue;
								p = btoc(e & ~PGOFSET) - pmap_lo;
								if (p >= 0 && p < pmap_hi - pmap_lo)
									u2[p] = 1;
							}
						}
						printf("pmap census: missing");
						for (p = pmap_lo; p < pmap_hi; p++) {
							/*
							 *	The window is
							 *	not a frame at
							 *	all; see the
							 *	note above.
							 */
							if (p >= btoc(USER_VA) &&
							    p < btoc((unsigned)USER_VA +
							    (unsigned)USER_SZ))
								continue;
							if (!PMFREE(p) &&
							    !u2[p - pmap_lo]) {
								miss++;
								if (shown < 6) {
									printf(" %x",
									    ctob(p));
									shown++;
								}
							}
						}
						printf(" (%d total)\n", miss);
					}
				}
			}
		}
		/*
		 *	THE WINDOW WAS CARVED OUT OF THE POOL, AND IS NOT ANY
		 *	MORE.
		 *
		 *	pmap_init_pages() used to skip USER_VA..USER_VA+USER_SZ
		 *	-- 32MB to 40MB -- because the identity map put a slot's
		 *	page table there, so a pool page in that range was
		 *	addressable only while no slot was loaded.  Those pages
		 *	were RAM the machine could not use.
		 *
		 *	The window is at 1GB now, above any physical address, so
		 *	nothing is skipped and `win' comes out zero: USER_VA is
		 *	past pmap_hi, so the clamp below leaves hi2 <= lo2.  The
		 *	arithmetic and the print stay, because the census is what
		 *	proves the pool is the whole machine.
		 */
		{
			register int win = 0, lo2, hi2;

			lo2 = btoc(USER_VA);
			hi2 = btoc((unsigned)USER_VA + (unsigned)USER_SZ);
			if (lo2 < pmap_lo)
				lo2 = pmap_lo;
			if (hi2 > pmap_hi)
				hi2 = pmap_hi;
			if (hi2 > lo2)
				win = hi2 - lo2;
			{
				extern int pageoutticks;

				printf("pmap census: pageout ticks %d\n",
				    pageoutticks);
			}
			printf("pmap census: FRAMES uniq %d free %d usable %d gap %d window %d\n",
			    uniq, pfree_count, pmap_hi - pmap_lo - win,
			    (pmap_hi - pmap_lo - win) - uniq - pfree_count, win);
			/*
			 *	AND THE CORE MAP, which is the half of this
			 *	census that was not there before: how many
			 *	frames are unclassified (a missing
			 *	pmap_settype() somewhere) and what the rest
			 *	are.  Under pressure this is where a frame
			 *	that nothing can account for shows up.
			 */
			{
				int tally[6];
				register int untyped;

				/*
				 *	SEQUENCED, not passed as arguments.  The
				 *	first version wrote
				 *
				 *	    printf(..., pmap_typedcheck(tally),
				 *	        tally[1], tally[2], ...);
				 *
				 *	and K&R C leaves argument evaluation order
				 *	UNSPECIFIED, so the tally was read before
				 *	it was filled -- `text 16384 dfod 16384`
				 *	on a 15554-frame machine, which is the
				 *	array's uninitialised contents and not a
				 *	census of anything.
				 *
				 *	AND `untyped' IS EXPECTED TO BE NON-ZERO
				 *	HERE, by exactly the number of frames the
				 *	allocator is in the middle of handing
				 *	back.  pmap_census() is called from
				 *	INSIDE pmap_alloc(), before the caller
				 *	has written the pte that classifies the
				 *	frame -- so `untyped 1' means "one
				 *	allocation in progress", not a leak.
				 *	Measured: 1 during the deficit workload,
				 *	0 at a quiet moment.  The assertion that
				 *	no frame is PERMANENTLY untyped is the
				 *	boot check, which runs where nothing is
				 *	allocating.
				 */
				untyped = pmap_typedcheck(tally);
				printf("pmap census: FRAMES untyped %d sys %d data %d text %d cow %d dfod %d\n",
				    untyped, tally[1], tally[2], tally[3],
				    tally[4], tally[5]);
			}
		}
		/*
		 *	PER SLOT, when the gap is large: upages[] is what the
		 *	slot believes it holds, present is what its page table
		 *	actually names, and the difference is frames charged to
		 *	the slot that nothing maps.
		 */
		if ((pmap_hi - pmap_lo) - uniq - pfree_count > 256) {
			static int saidslot;
			register int sl;

			if (saidslot < 2) {
				saidslot++;
				for (sl = 0; sl < NPMAPSLOT; sl++) {
					register int np = 0;

					if (uwired[sl] != W_OWN ||
					    (tp = upt[sl]) == 0)
						continue;
					for (i = 0; i < NUSRPTE; i++) {
						e = tp[i];
						if (!(e & PM_V) || (e & PM_REC))
							continue;
						np++;
					}
					printf("pmap census: slot %d upages %d present %d\n",
					    sl, upages[sl], np);
				}
			}
		}
		/*
		 *	Dirty is the number this port has never counted: a page
		 *	the CPU has written.  If most of what is resident is
		 *	dirty then "drop a clean page instead of writing it to
		 *	swap" cannot help, and the swap area is the binding
		 *	constraint for a different reason.  upages is what the
		 *	page tables say each slot holds, which is the only
		 *	number that says whether a process holds more pages
		 *	than its program asked for.
		 */
		{
			extern int clockfreed, blindfreed, desscan;

			extern int pageoutbudget_dbg, inpageout_dbg;

			printf("pmap census: dirty %d accessed %d upages %d free %d clock %d blind %d desscan %d budget %d inp %d\n",
			    dirty, accessed, upsum, pfree_count, clockfreed,
			    blindfreed, desscan, pageoutbudget_dbg,
			    inpageout_dbg);
			{
				extern int clkticks, allocs;

				printf("pmap census: clkticks %d allocs %d\n",
				    clkticks, allocs);
			}
		}
	}
}

/*
 * pmap_pageout -- have the clock hand take some pages, if the pool is low.
 *
 *	THE POLICY, in one place, so that both of its callers cannot drift
 *	apart: if the free pool is at or above `lotsfree' there is nothing
 *	to do, and otherwise the clock hand runs for a bounded number of
 *	steps.  A caller that had to know `lotsfree' itself would have made
 *	this a second decision.
 *
 *	Two callers, and between them they are what replaces a pageout
 *	daemon:
 *
 *	  idle()		the machine has nothing runnable: the moment
 *			4.3BSD's proc[2] would be the only thing running.
 *	  the fault paths	the machine is under load and allocations are
 *				starting to fail, which is when a daemon's
 *				work is actually needed.
 *
 *	It is not a daemon process, and this kernel COULD have one:
 *	kernfork(p, entry, arg) in kern_exit.c makes a process that begins
 *	in kernel mode at entry(arg), which is what main() uses to start
 *	init.  An earlier version of this comment claimed otherwise; it was
 *	wrong, and the correction is here rather than deleted.
 *
 *	What a daemon buys upstream is a context that may sleep and a
 *	priority of its own, so that the scan happens whether or not the
 *	machine is busy.  This design gets the sleeping from the two
 *	contexts that already have it -- every fault, which is also what
 *	makes the scan run UNDER LOAD, and idle() -- and it does not get the
 *	priority: with every processor busy and no fault failing, nothing
 *	runs the clock hand at all.  That gap is real and is recorded in
 *	MISCTODO rather than papered over; the pressure test passes without
 *	it because a machine under pressure is a machine taking faults.
 *
 *	Returns the number of frames freed.
 */
static int	pageoutbudget = -1;	/* clock-hand steps left this second */

/*
 *	pmap_getframe -- a free frame, by the best means available.
 *
 *	1. allocate one; if that works, done.
 *	2. run the clock, which invalidates first and takes only pages that
 *	   stayed untouched across a spread.
 *	3. if the clock is already running (a pass can sleep on the swap
 *	   write), WAIT for it and try again -- do NOT fall through to the
 *	   blind evictor, which writes a working-set page to swap and is what
 *	   made a second reclaim driver so expensive.
 *	4. only when there is no clock running and no progress to be had,
 *	   let the blind evictor take whatever it finds.
 */
pmap_getframe()
{
	extern int pmap_pageout(), pmap_evictsome(), pmap_freecount();
	extern int sleep();
	register int tries, pa;

	pa = pmap_alloc(1);
	if (pa != 0)
		return (pa);
	for (tries = 0; tries < 4; tries++) {
		if (pmap_pageout(32, 1))
			break;
		if (pmap_inpageout) {
			/*
			 *	A pass is running.  It will wake this channel
			 *	when it finishes; a bounded number of waits
			 *	keeps a stuck scan from hanging the fault.
			 */
			(void) sleep((caddr_t)&pmap_scanchan, PRIBIO);
			continue;
		}
		break;
	}
	pa = pmap_alloc(1);
	if (pa == 0 && pmap_evictsome())
		pa = pmap_alloc(1);
	return (pa);
}

/*
 *	WHO frees the frames.  "reclaimed 0" in the
 *	census turned out to say nothing -- the clock can invalidate and
 *	evict so promptly that no PM_REC entry is ever seen.  What matters
 *	is whether frames come from the clock hand (which prefers pages
 *	that stayed untouched) or from the blind emergency path (which
 *	takes whatever it meets and always spends a swap slot).  Removed
 *	with the fix.
 */
int	clockfreed, blindfreed;		/* frames, by reclaim path */
int	pageoutbudget_dbg, inpageout_dbg;	/* what the clock saw */
int	allocs;					/* frames ever allocated */

/*
 * pmap_newsec -- refill the clock hand's second of work.
 *
 *	Called by vmmeter() once a second.  THE RATE IS THE WHOLE POINT of
 *	this variable: without a budget, a fault calls pmap_pageout(), the
 *	scan evicts something, the next fault calls it again, and the clock
 *	hand runs as fast as the machine can fault -- which is not paging,
 *	it is a machine eating its own working set.  Measured: the first
 *	version had no budget and the machine reached "free 0 swap 0" --
 *	RAM full AND the whole swap area written -- after only four of ten
 *	children had filled, with 30MB of data on a 54MB pool.
 *
 *	desscan is upstream's "pages to examine per second", the number
 *	schedpaging() computes from how far memory has sunk.
 */
void
pmap_newsec()
{
	extern int desscan;

	pageoutbudget = desscan;
}

int
pmap_pageout(npages, doclear)
	int npages;
	int doclear;		/* 1: a page seen hot loses PM_A (second chance);
				   0: leave the reference alone (a peeker) */
{
	extern int lotsfree;

	/*
	 *	No re-entry.  pmap_pagescan() can sleep (the swap write is
	 *	synchronous), and a waking path must not start a second pass
	 *	over the same hands.
	 */
	if (pmap_inpageout)
		return (0);
	if (pmap_freecount() >= lotsfree)
		return (0);
	if (pageoutbudget < 0)
		pageoutbudget = 0;	/* vmmeter() has not run yet */
	if (npages > pageoutbudget)
		npages = pageoutbudget;
	if (npages <= 0)
		return (0);
	pageoutbudget -= npages;
	pmap_inpageout = 1;
	npages = pmap_pagescan(npages, doclear);
	pmap_inpageout = 0;
	wakeup((caddr_t)&pmap_scanchan);
	clockfreed += npages;
	pageoutbudget_dbg = pageoutbudget;
	inpageout_dbg = pmap_inpageout;
	return (npages);
}

/*
 * pmap_textprotect -- set the protection of the window's text pages.
 *
 *	4.3BSD's settprot(): walk the process's first u_tsize pte's and put
 *	tprot in each.  Same walk here, restricted to the entries this port
 *	actually knows are text (PM_TXT), because an anonymous page in the
 *	window must keep its own writability.
 *
 *	`ro' non-zero makes them read-only.  Writing text then takes a
 *	protection fault, pmap_fault() declines to resolve it, and the
 *	process gets SIGSEGV -- which is 4.3BSD's behaviour and the reason
 *	a program cannot overwrite its own instructions.
 */
pmap_textprotect(ndx, ro)
	int ndx, ro;
{
	extern tlbflush();
	register unsigned *tp;
	register int i, n;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return;
	tp = upt[ndx];
	if (tp == 0)
		return;
	for (i = 0, n = 0; i < NUSRPTE; i++) {
		/*
		 *	PM_TXT specifically: the test used to be
		 *	"(PM_V | PM_TXT)", true for any PRESENT page, so
		 *	settprot(RO) took write permission from data and
		 *	stack as well.
		 */
		if (!(tp[i] & PM_V) || !(tp[i] & PM_TXT))
			continue;
		if (ro)
			tp[i] &= ~PM_RW;
		else
			tp[i] |= PM_RW;
		n++;
	}
	if (n != 0 && pmap_curslot == ndx)
		tlbflush();
}

/*
 * pmap_recmark -- do to one page exactly what the front hand does.
 *
 *	Factored out so the self-test exercises the SHIPPED code rather than
 *	a copy of it: a test that reimplements the thing it tests can pass
 *	while the real path is broken.
 *
 *	Returns 1 if the page was made reclaimable, 0 if it was not a
 *	candidate (not present, shared, or the process's last page).
 */
int
pmap_recmark(ndx, va)
	int ndx;
	unsigned va;
{
	extern tlbflush();
	register unsigned *tp, e;
	register int pa;

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	tp = upt[ndx];
	if (tp == 0 || va < USER_VA || va >= USER_VA + USER_SZ)
		return (0);
	e = tp[UPTX(va)];
	if (!(e & PM_V) || (e & (PM_TXT|PM_COW)))
		return (0);
	pa = btoc(e & ~PGOFSET);
	if (pmap_pagerefs(pa) != 1 || pmap_slotpages(ndx) <= 1)
		return (0);
	tp[UPTX(va)] = (e & ~(PM_V|PM_A)) | PM_REC;
	if (pmap_curslot == ndx)
		tlbflush();
	return (1);
}

/*
 * pmap_slotpages -- how many resident pages slot ndx has.
 *
 *	For the self-tests and for anything that wants to ask the question
 *	"has this process been reduced to nothing" without reaching into the
 *	allocator's private arrays.
 */
int
pmap_slotpages(ndx)
	int ndx;
{

	if (ndx < 0 || ndx >= NPMAPSLOT || uwired[ndx] != W_OWN)
		return (0);
	/*
	 *	upages[] counts the slot's page-TABLE BLOCK as well as the
	 *	pages in it -- it starts at NCHUNK for an empty window, because
	 *	freepages() gives the block back through the same count.  So the
	 *	number of resident user pages is NCHUNK fewer, and that is the
	 *	number that matters here: "does this process still have
	 *	anything".
	 */
	if (upages[ndx] <= NCHUNK)
		return (0);
	return (upages[ndx] - NCHUNK);
}

/*
 * pmap_scanreset -- put the hands back at the start.
 *
 *	Called when the pool is rebuilt, so a stale cursor cannot index a
 *	table that no longer exists.
 */
pmap_scanreset()
{

	scanfront = 0;
	scanback = 0;
	scantotal = -1;
}

/*
 * A HIGH water mark, for the pageout daemon rather than for admission.
 *
 *	PMRESERVE keeps a fork from starting with too little; this is the
 *	level the daemon pages down to while the machine is idle, so that the
 *	reserve is not being spent the moment something asks.  Paging out at
 *	the last moment means the allocation that needs a page waits for a
 *	disk write; paging out early means it usually finds one ready.
 *
 *	128 pages is a sixteenth of the pool on this machine -- enough to
 *	absorb a burst without evicting a process's whole working set.
 */
#define	PMHIGHWATER	128

pmap_needspageout()
{

	return (pfree_count < PMHIGHWATER);
}

/*
 * pmap_lowmem -- is the pool running out?
 *
 *	Asked where a failure should be reported as "no memory" rather than
 *	as a bad address.  Without swap there is no page to write out and no
 *	page to bring back, so this is the difference between a program
 *	seeing ENOMEM and one seeing a segmentation fault for a reason that
 *	is not its fault.
 */
pmap_lowmem()
{

	return (pfree_count < PMRESERVE);
}

/*
 * pmap_freecount -- how many clicks are free?
 *
 * Used by the boot checks and, later, by fork to decide whether it can afford
 * a child before it starts copying one.
 */
pmap_freecount()
{

	return (pfree_count);
}

/*
 * pmap_top -- the exclusive top of the pool, in clicks.
 *
 *	For the boot self-test, which has to prove that a page ABOVE the user
 *	window can be written through the identity mapping.  That is the one
 *	claim the change from a 32MB ceiling to the top of RAM rests on, and a
 *	claim nothing else exercises: allocation ascends from the bottom, so a
 *	page up there is handed out only after 13 megabytes have been used --
 *	which is exactly the luck that hid the missing map the first time.
 */
pmap_top()
{

	return (pmap_hi);
}

/*
 * pmap_bot -- the inclusive bottom of the pool, in clicks.
 *
 *	With pmap_top(), this describes the pool as the one contiguous run it
 *	is: every click above the kernel image, up to the top of RAM.  It used
 *	to be two runs with the user window's chunk carved out between them.
 */
pmap_bot()
{

	return (pmap_lo);
}
