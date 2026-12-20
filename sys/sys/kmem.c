/*
 * TEMPORARY MINIATURE -- the kernel address space backing malloc.
 *
 * 4.3BSD's kern_malloc.c allocates from a kernel map described by
 * kmemmap, a resource map over pages, and hands the pages back through
 * vmemall()/vmaccess(), which build page tables.
 *
 *	THIS KERNEL HAS PAGE TABLES (pmap.c) but no DYNAMIC kernel map: one
 *	identity-mapped address space, kernel virtual equal to physical,
 *	fixed at boot.  So there is nothing for vmemall() to build a mapping
 *	in, and the *substrate* is what has to be different.  It is faked here
 *	rather than deleted, so that the allocator above it can be 4.3BSD's
 *	own file.
 *
 * What this provides, deliberately matching the names upstream uses:
 *
 *	kmembase	the base of a contiguous arena of kernel memory
 *	kmemmap		a resource map over that arena, in pages
 *	kmemusage	per-cluster bookkeeping, for btokup()
 *	kmemfreemem	pages of the arena still available, which M_NOWAIT
 *			consults.  NOT the machine's free-page count: that is
 *			`freemem`, which vmmeter() keeps and the swapper
 *			reads.  The two were one name once and it poisoned
 *			both -- see the declaration below.
 *	vmemall		would build page tables; here it reserves
 *	vmaccess	would set protection; nothing to set
 *	vmemfree	would tear page tables down; here it releases
 *
 * What is genuinely absent, and will have to be built before this file
 * goes: page tables, and with them the ability to have a kernel address
 * that is not its physical address.  When that exists, vmemall() becomes
 * 4.3BSD's and this file reduces to the arena declaration.
 *
 * Until then the arena is static.  That is the honest cost of no VM: the
 * kernel's dynamic memory is a fixed 256K, and running out is a malloc
 * failure rather than a page fault.
 */

#include "param.h"
#include <machine/i386.h>
#include "systm.h"
#include "map.h"
#include "malloc.h"
#include "errno.h"

#define	NKEMPG	64			/* pages of kernel malloc arena */
#include <machine/pte.h>	/* struct pte, kmempt, ekmempt */

/*
 * The kernel map's entries.  Upstream allocates this at boot, one pte per
 * page of the kernel map.
 *
 *	This kernel HAS page tables, but not a MAP for them: the kernel runs
 *	on one identity map fixed at boot, so there is no dynamic kernel
 *	virtual space for these entries to describe and they carry nothing.
 *	The array still exists because kern_malloc.c counts its length and
 *	indexes into it.
 */
static	struct pte kmemseg[NKEMPG + 1];
struct	pte *kmempt = kmemseg;
struct	pte *ekmempt = &kmemseg[NKEMPG];

#define	CTOC(x)	((x) / CLSIZE)
#define	NKEMPMAP	(NKEMPG + 8)	/* resource map entries needed */

/*
 * kmembase is declared in malloc.h as "extern char kmembase[]", so it is
 * defined as an array here rather than as a pointer to one.  That is also
 * how upstream defines it: the arena is the name.
 */
char		kmembase[ctob(NKEMPG)];

/*
 * The map header and its entries, as ONE object.
 *
 * This matters more than it looks.  rminit() and rmalloc() both reach the
 * entries as `(struct mapent *)(mp + 1)` -- the storage immediately after
 * the header -- which is what 4.3BSD does, because valloc() gives it one
 * contiguous block and the entries are meant to sit inside that block.
 *
 * These were two separate objects, a `struct map` and a `struct mapent[]`
 * declared next to it, so `mp + 1` pointed at whatever the compiler happened
 * to place after the header -- here `kmemusagestore[]`, the per-page
 * bookkeeping for the arena.  The map and that array then overwrote each
 * other: `malloc`'s free-list build wrote frame numbers into kmemusage, and
 * `malloc`'s own ku_indx store wrote into the map's first entry.  The visible
 * symptom was a resource map whose first block read "size 4194310, address
 * 2", so the third allocation of a page returned address 65547, and
 * kmemxtob(65547) is 0x101561a0 -- unmapped, hence a page fault inside
 * malloc the first time anything asked for a page after the second.
 *
 * The array is inside the struct so the two cannot part company.
 */
struct	kmemmapstore_t {
	struct	map m;
	struct	mapent e[NKEMPMAP];
} kmemmapstore;
struct	map *kmemmap = &kmemmapstore.m;

/*
 * The storage that malloc.h's "extern struct kmemusage *kmemusage" points
 * at.  kern_malloc.c defines the pointer; this is what it points to, one
 * entry per cluster of the arena.  CLSIZE is 1 on this machine, so a
 * cluster is a page.
 */
struct	kmemusage kmemusagestore[CTOC(NKEMPG) + 1];

/*
 *	kmemfreemem -- free pages in the MALLOC ARENA, and nothing else.
 *
 *	This counter used to be called `freemem', which is also the name
 *	4.3BSD gives the machine's free physical page count -- the one
 *	vmmeter() recomputes every second (vm_sched.c: `freemem =
 *	pmap_freecount()') and the swapper compares against lotsfree.
 *
 *	One name, two meanings, two writers.  kmem_setup() set it to
 *	NKEMPG (64), memfree() added to it, and once a second vmmeter()
 *	overwrote it with thousands.  So for up to a second after any
 *	kmem free the swapper read 64 and thought the machine was out of
 *	memory; and M_NOWAIT's arena test read whatever vmmeter() had last
 *	put there, which is a number about the pool and not the arena.
 *
 *	Two counters, two names.  This one is the arena's.
 */
int	kmemfreemem;			/* arena pages free; M_NOWAIT tests this */

/*
 * kmem_setup -- the part of initialization this machine's substrate has to
 * do itself.
 *
 * kern_malloc.c's own kmeminit() builds the resource map from
 * ekmempt - kmempt and nothing else; it does not know where kmemusage
 * lives or how many pages are free, because upstream's VM system sets
 * those.  This provides them.  main() calls this, then kmeminit().
 */
kmem_setup()
{
	extern struct kmemusage *kmemusage;

	kmemusage = kmemusagestore;
	kmemfreemem = NKEMPG;
}

/*
 * vmemall -- give a segment its pages.
 *
 * Upstream allocates and fills in page table entries here, because on a
 * VAX a kernel virtual address is not its physical address.  On this
 * machine it is, and the arena is already mapped by the identity mapping
 * the kernel runs under, so there is nothing to do but record that the
 * range is in use.
 *
 * The signature is upstream's so that the call site in kern_malloc.c does
 * not have to change when this becomes real.
 */
int
vmemall(seg, npages, p, rw)
	struct pte *seg;
	int npages;
	struct proc *p;
	int rw;
{

	seg = seg;
	npages = npages;
	p = p;
	rw = rw;
	/*
	 * If this ever has to do something, the assertion that will fail is
	 * here: a segment whose address is not its physical address needs
	 * page tables, and there are none.
	 */
	return (0);
}

/*
 * vmaccess -- set access on a mapped range.  Nothing is protected here.
 */
vmaccess(seg, addr, npages)
	struct pte *seg;
	caddr_t addr;
	int npages;
{

	seg = seg;
	addr = addr;
	npages = npages;
}

/*
 * memfree -- give a segment's pages back to the free pool.
 *
 * Upstream tears down page tables here and returns the pages to the free
 * list; this machine has neither, so the only thing that has to happen is
 * that the ARENA count goes up, which is what M_NOWAIT tests.  It must not
 * touch `freemem`: that is the machine's free-page count and belongs to
 * vmmeter() and the swapper.
 */
memfree(seg, npages, rw)
	struct pte *seg;
	int npages, rw;
{

	seg = seg;
	rw = rw;
	kmemfreemem += npages;
}

/*
 * vmemfree -- release the pages of a segment, returning how many went.
 *
 *	Upstream walks npages pte's from `seg' and hands each resident page
 *	back, counting them so that callers can keep x_rssize and p_rssize
 *	honest.  It never touches a pte here: a process's pages are named by
 *	pmap.c's per-slot page table, not by a contiguous array reachable
 *	from a pte pointer, and the pages are released by pmap_freepages().
 *
 *	So it frees nothing and returns 0.  Callers that subtract the result
 *	from a resident-set count are therefore subtracting zero, which is
 *	correct only while nothing increments those counts -- and nothing
 *	does: they are the pmap's numbers here.  It must RETURN, though, and
 *	not fall off the end: xfree() does
 *
 *		xp->x_rssize -= vmemfree(...);
 *		if (xp->x_rssize != 0)
 *			panic("xfree rssize");
 *
 *	and a function with no return statement made that panic fire with
 *	"text rssize" on the first exec, because the garbage return value
 *	was subtracted from a count that started at zero.
 */
int
vmemfree(seg, npages)
	struct pte *seg;
	int npages;
{

	seg = seg;
	npages = npages;
	return (0);
}
