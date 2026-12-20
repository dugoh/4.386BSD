/*
 * mbufmem.c -- where the network's mbufs and clusters live.
 *
 * 4.3BSD gets this memory from the VM system.  sys/uipc_mbuf.c asks its
 * machine for a run of pages by calling memall() with an array of page
 * table entries, then makes them addressable with vmaccess(); on the VAX
 * that is vax/machdep.c, which owns Mbmap[] and memall().
 *
 * THIS KERNEL HAS PAGE TABLES, and this paragraph used to say it did not.
 * What is true is narrower and is what matters here: there is no DYNAMIC
 * kernel virtual space to build a mapping in.  The kernel runs on one
 * identity map -- kernel virtual equal to physical, fixed at boot -- so there
 * is nothing for memall() to build, and the substrate is a static arena,
 * exactly as kmem.c does for kernel malloc, and for the same reason: the
 * allocator above it stays 4.3BSD's own unmodified file.
 *
 *	The distinction is worth keeping because "no page tables" reads as
 *	"this port is a toy" while "no dynamic kernel map" says precisely
 *	which capability is missing and what adding it would cost.
 *
 * What is here, matching the names upstream uses:
 *
 *	mbutl		the arena, which mbuf.h's cltom()/mtocl() index into
 *	Mbmap		the page-table array memall() is handed
 *	mbmap		the resource map that says which pages are in use
 *	memall		would map pages; here it says yes, bounded by mbmap
 *	mbufmem_setup	builds the resource map, at boot, after malloc is up
 *
 * The honest cost, stated plainly: the arena is a fixed 512K and running
 * out is a "mbuf map full" complaint rather than a page fault.  When this
 * kernel grows real page tables, memall() becomes 4.3BSD's and this file
 * reduces to the arena declaration.
 *
 * The arena is 512K because that is what the 4.3BSD defaults ask for: 256
 * clusters of MCLBYTES plus 256K of mbufs, with room over.  Size is not the
 * constraint on this machine.
 */

#include "param.h"
#include <machine/pte.h>
#include "systm.h"
#include "dir.h"
#include "map.h"
#include "mbuf.h"
#include "time.h"		/* struct timeval, which kernel.h needs */
#include "kernel.h"
#include "proc.h"

/*
 * MBMEM_PAGES comes from machparam.h: mbuf.h derives NMBCLUSTERS -- and so
 * the length of mclrefcnt[] -- from it, and an array sized from a constant
 * that lives in a .c file cannot be kept in step with it.
 */

/*
 * The arena.
 *
 * mbutl is the base that mbuf.h's cltom() and mtocl() add to and subtract
 * from, and two other macros do arithmetic on addresses *within* it by
 * masking:
 *
 *	MTOCL(m) = mtod((m), int) & ~MCLOFSET	round DOWN to a cluster
 *	dtom(x)  = (int)(x) & ~(MSIZE-1)	round DOWN to an mbuf
 *
 * Both assume the arena starts on a cluster boundary.  On the VAX that is
 * true by construction -- mbutl is the start of a network memory region the
 * VM system hands out.  A static array carries no such promise: this one
 * landed at 0x187d5c, which is 348 bytes into a 1024-byte cluster and 92
 * into a 128-byte mbuf.
 *
 * What that did: a cluster's address masked down to a boundary that is not
 * the cluster's own start, so MCLFREE decremented mclrefcnt[] at the wrong
 * index and pushed a pointer that is not an mbuf onto mclfree; MCLALLOC then
 * handed it out, and the first free of it found m_type == MT_FREE and
 * panicked.  "echo hi | cat" died on it.
 *
 * So the storage is over-sized by one cluster and mbutl is pointed at the
 * first cluster boundary inside it, at boot, before anything can use it.
 * That keeps both masks exact.  The array is no longer 4-aligned-by-accident
 * important -- what matters is the pointer.
 */
static	char mbutl_store[ctob(MBMEM_PAGES) + MCLBYTES];
struct	mbuf *mbutl;

/*
 * The arena's size and NMBCLUSTERS are written in two places -- here and
 * mbuf.h -- for the reason mbuf.h gives: that header is included on its own
 * and cannot name NBPG.  A disagreement between them is an out-of-bounds
 * write into mclrefcnt[], which is silent until it corrupts something else,
 * so it is checked here rather than trusted.
 *
 * The struct trick makes this a compile-time check: the array size is
 * (condition) ? 1 : -1, and a negative size is an error.
 */
struct	nmbclusters_check {
	char	size_agrees[(NMBCLUSTERS ==
	    (MBMEM_PAGES * NBPG) / MCLBYTES) ? 1 : -1];
};

/*
 * The page-table array memall() is given.  Upstream's Mbmap is Mbmax ptes,
 * allocated at boot by the VM system; nothing reads them here, but the
 * caller indexes into it on the way in, so it has to exist and be long
 * enough for one entry per page of the arena.
 */
struct	pte Mbmap[MBMEM_PAGES + 1];

/*
 * The resource map over the arena, in pages.  Static storage for the same
 * reason kmem.c's is static: upstream valloc()s it at boot.
 *
 * A page-aligned arena is not a requirement of rmalloc, but the map has to
 * describe whole pages because that is the unit memall() is asked for.
 */
/*
 * The header and its entries as ONE object, for the reason kmem.c spells out
 * at its own map: rminit() and rmalloc() reach the entries as
 * `(struct mapent *)(mp + 1)`, so the entries must physically follow the
 * header.  Kept static because nothing outside this file has business with
 * the storage -- the map is reached through the `mbmap' pointer.
 */
static	struct mbmapstore_t {
	struct	map m;
	struct	mapent e[MBMEM_PAGES + 8];
} mbmapstore;

/*
 * memall -- give a run of pages to the caller.
 *
 * Upstream fills in page table entries here, and can fail if the pages are
 * not available.  On this machine the pages are already part of the
 * identity map, so the only way to fail is to have handed out more pages
 * than there are -- which rmalloc, one layer up, already prevents.  It
 * succeeds, and says why that is not an evasion.
 */
int
memall(seg, npages, p, rw)
	struct pte *seg;
	int npages;
	struct proc *p;
	int rw;
{
	seg = seg;
	p = p;
	rw = rw;
	return (npages > 0);
}

/*
 * mbufmem_setup -- hand the arena to the mbuf allocator.
 *
 * Called once, from main(), after kmem_setup(): the map is a resource map
 * like any other and is initialised the same way.  4.3BSD's VM system does
 * this for the VAX when it sets up the network memory, and its mbinit()
 * assumes mbmap is already valid.
 */
mbufmem_setup()
{

	/*
	 * rminit(map, size, unitsize, name, nentries).  The units are pages,
	 * because pages are what memall() is asked for, and every page is
	 * free at boot.  This is exactly what kmeminit() does for the malloc
	 * map, one layer up.
	 */
	/*
	 * rminit's addresses start at one -- rmalloc answers 0 for failure,
	 * so unit 0 can never be a valid allocation.  The map therefore
	 * covers units 1..MBMEM_PAGES, which is one unit *past* the end of an
	 * array of MBMEM_PAGES pages: cltom(MBMEM_PAGES * NBPG / MCLBYTES)
	 * is mbutl + ctob(MBMEM_PAGES), the byte after the arena.
	 *
	 * So the map is one unit narrower than the array, and page 0 of the
	 * arena is the one hole that buys.  Upstream does not have to do this
	 * because its mbutl is address space the VM system hands out, not a
	 * fixed array with an end.
	 */
	/*
	 * Align the arena before anything can use it.  Everything that turns
	 * an address into a cluster or an mbuf does so by masking, so the
	 * base has to be on a cluster boundary -- see the comment on mbutl.
	 * MCLBYTES is a power of two and a multiple of MSIZE, so one rounding
	 * satisfies both masks.
	 */
	mbutl = (struct mbuf *)(((int)mbutl_store + (MCLBYTES - 1)) &
	    ~(MCLBYTES - 1));

	mbmap = &mbmapstore.m;
	rminit(mbmap, (long)(MBMEM_PAGES - 1), (long)1, "mbuf map",
	    MBMEM_PAGES + 7);
}
