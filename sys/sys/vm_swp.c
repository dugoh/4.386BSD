/*
 * vm_swp.c -- 4.3BSD's text, and this machine's.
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
 *	@(#)vm_swp.c	7.4 (Berkeley) 5/6/88
 */

/*
 * The swap area: allocation of blocks on it, and the I/O that moves pages
 * to and from it.
 *
 * 4.3BSD allocates swap with a `swapmap' -- a resource map in vm_subr.c --
 * handing out variable-length runs, because whole text and data segments
 * move in one transfer.  This port swaps ONE PAGE at a time, because that is
 * what demand paging asks for: a page is evicted when the pool is short, not
 * a segment when a process is scheduled out.  A page is a fixed size, so the
 * allocator here is a bitmap rather than a resource map, and there is no
 * fragmentation to manage.
 *
 * SEVERAL DEVICES, 4.3BSD's WAY.  4.3BSD can be configured with more than
 * one swap area -- `config vmunix root on ra0 swap on ra0 and ra1 and ra2' --
 * and swstrategy() in sys/sys/vm_sw.c lays the swap address space out as
 * dmmax-block chunks taken round-robin from the devices in swdevt[].  This
 * machine has four IDE disks (wd0-wd3), each with a partition b, and the same
 * layout is used here: a virtual swap block selects its device by
 *
 *	chunk = block / dmmax;  index = chunk % nswdev;
 *	local = (chunk / nswdev) * dmmax + block % dmmax;
 *
 * so consecutive 2MB runs of the area go to different disks and a page never
 * moves between devices.  swapon(2) enables one device at a time (its entry
 * in swdevt[]), and the blocks of only the enabled devices are free in the
 * map.  The disk driver adds the partition offset to b_blkno, so a block
 * number here is relative to the start of the partition.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "buf.h"
#include "conf.h"
#include "file.h"		/* FREAD, for the open that proves the device */
#include "inode.h"
#include "vm.h"

/*
 * How many swap blocks per page.  The area is measured in the device's
 * 512-byte sectors and a page is 4096 bytes, so a page is 8 of them -- and
 * they must be CONTIGUOUS, because the pager issues one transfer per page.
 */
#define	SWBLKPERPAGE	(NBPG / 512)

/*
 * The map: one bit per VIRTUAL swap block, 1 meaning free.
 *
 * NSWPBLK is the whole virtual space, not one device's: with the dmmax
 * interleave the address space of nswdev devices is nswdev * roundup(size)
 * blocks.  A 512K-block map is 256MB, which gives four devices 64MB each at
 * dmmax=4096 -- more than the 16MB partition b of the XT-2190 target -- and
 * stays below 0x80000 blocks, the point where a slot's pte encoding
 * (PM_SWPSLOT is 20 bits, pmap.c) would set the sign bit when shifted into
 * place.  The allocation itself still refuses anything past NSWPBLK rather
 * than silently using part of an area: "some of your swap is missing" is a
 * fault that looks like memory pressure.
 */
#define	NSWPBLK		(512 * 1024)

/*
 * 4.3BSD's DMMAX: the largest run of swap blocks sent to one device before
 * the next one is used (vax/vmparam.h: 4096 blocks, 2MB).  dmmax is a
 * variable because 4.3BSD's vminit() may shrink it; this port sets it in
 * swapinit() when nothing else has, and the mapping below reads it.
 */
#define	SWPDEFDMMAX	4096

static unsigned char	swap_bitmap[(NSWPBLK + 7) / 8];

/*
 *	swpbusy -- swap pages with an I/O in flight.
 *
 *	A WRITE is asynchronous (swapasync below), so between starting it and
 *	the drive's interrupt the page is neither in memory nor safely on the
 *	disk.  A fault that wants it back must wait rather than read a page
 *	that is half written, and this is the bitmap that says which pages to
 *	wait for.  One bit per PAGE, not per block.
 *
 *	This is the whole reason asynchronous swap is possible without
 *	changing the pte format: the entry already says "on the swap device,
 *	slot N", and a reader only has to know whether slot N is settled yet.
 */
static unsigned char	swpbusy[(NSWPBLK / SWBLKPERPAGE + 7) / 8];
static int		swpinflight;

/*
 *	swpbad -- a page whose write failed.
 *
 *	Once the frame has been released the data lives only in the buffer,
 *	so a failed write loses it.  A later read of that slot must fail
 *	cleanly rather than hand back whatever the drive left there.  A bad
 *	swap write means the disk is broken; this makes that show up as a
 *	SIGSEGV on one page instead of as silent corruption.
 */
static unsigned char	swpbad[(NSWPBLK / SWBLKPERPAGE + 7) / 8];

#define	SWPBUSY(s)	(swpbusy[((s) / SWBLKPERPAGE) / 8] & \
			 (1 << (((s) / SWBLKPERPAGE) % 8)))
#define	SWPSETBUSY(s)	(swpbusy[((s) / SWBLKPERPAGE) / 8] |= \
			 (1 << (((s) / SWBLKPERPAGE) % 8)))
#define	SWPCLRBUSY(s)	(swpbusy[((s) / SWBLKPERPAGE) / 8] &= \
			 ~(1 << (((s) / SWBLKPERPAGE) % 8)))
#define	SWPBAD(s)	(swpbad[((s) / SWBLKPERPAGE) / 8] & \
			 (1 << (((s) / SWBLKPERPAGE) % 8)))
#define	SWPSETBAD(s)	(swpbad[((s) / SWBLKPERPAGE) / 8] |= \
			 (1 << (((s) / SWBLKPERPAGE) % 8)))
#define	SWPCLRBAD(s)	(swpbad[((s) / SWBLKPERPAGE) / 8] &= \
			 ~(1 << (((s) / SWBLKPERPAGE) % 8)))

/*
 *	The sleep channel.  One for all swap I/O rather than one per page: a
 *	waiter rechecks its own bit after waking, so a spurious wakeup costs a
 *	loop and not a correctness argument.  A per-page channel would need an
 *	8192-entry array of channels to save that loop.
 */
static int	swpchan;

/*
 *	Counters that prove the asynchronous path is real, not dead code:
 *	how many writes were started, and how many faults had to WAIT for one.
 *
 *	A count of zero on the second is a red flag rather than good news --
 *	it would mean no fault ever met an in-flight page, so the wait logic
 *	had never run.  That distinction is the one this session keeps
 *	having to make: "the code is there" and "the code ran" are different
 *	claims.
 */
int	swpasyncwrites;
int	swpwaits;

/*
 *	nswap -- the SIZE of the area, in swap blocks.  Not a free count.
 *
 *	It used to be both, and that is the bug this pair of comments
 *	replaces.  swapalloc() took `limit = nswap' as its scan bound and
 *	also did `nswap -= SWBLKPERPAGE' on every allocation, so the bound
 *	shrank as the area filled.  And because it hands out from the
 *	front, the free run it wanted always sat above the bound: after k
 *	of n pages were taken, the used blocks were [0, 8k) and the bound
 *	was 8(n-k), so a free run existed only while 8k < 8(n-k).
 *
 *	That is k < n/2: ONLY HALF THE SWAP AREA COULD EVER BE USED.
 *	Measured by the arithmetic on a four-page area -- allocations
 *	returned blocks 0 and 8 and then -1, with two pages still free --
 *	and it is what the boot check "the whole swap area can be
 *	allocated, not just half" now asserts.
 *
 *	So: nswap is capacity, set once by swapenable(), and swapnpages is
 *	the free count, which is what the pager compares against.
 */
int	nswap;			/* swap BLOCKS in the area (capacity) */
int	swapnpages;		/* free pages, which is what the pager counts */
/*
 * swpmapend -- the virtual block one past the last block any enabled device
 * owns.  With several devices the virtual space has holes where devices are
 * not enabled, so the scan bound for swapalloc() is this, not nswap (which
 * counts only real blocks and is the capacity the scheduler and reservation
 * use).  swpnext is a page-aligned hint so an allocation does not rescan
 * the map from zero every time.
 */
static int	swpmapend;
static int	swpnext;

/*
 * swapcommitted -- pages promised to processes that are not yet resident.
 *
 *	This is 4.3BSD's swap RESERVATION (its per-process dmap), reduced to
 *	the one number this port needs.  Upstream reserves swap for a
 *	process's data and stack at exec and at fork, so a process cannot
 *	start unless it could be swapped out; here a process's pages are
 *	admitted against one global budget instead of two segment maps,
 *	because the swap area is a flat bitmap and no segment needs
 *	contiguous space (see swapalloc).
 *
 *	The point is admission, not allocation: a page is still allocated by
 *	swapalloc() when it is actually written, and freed by swapfree() when
 *	it is read back.  What the reservation stops is the machine ACCEPTING
 *	work it has nowhere to put -- which today it does, and then discovers
 *	the shortage as a swkill() at a point the program cannot see.
 */
int	swapcommitted;		/* pages promised to processes */
int	swaptotal;		/* pages the area holds, set by swapenable */

/*
 * swapcommit -- how many pages a process of this shape is committed to.
 *
 *	ONE PLACE, so reservation and release cannot drift.  swpexpand()
 *	commits by this figure at fork and exec; vrelvm() gives back by the
 *	same figure at reap.  Two separate expressions for the same quantity
 *	is how a budget leaks: the release was written as p_dsize + p_ssize,
 *	and p_ssize at reap time is the whole remaining window, so every
 *	reaped process would have handed back ~2000 pages it never reserved
 *	and inflated the budget for everybody else.
 *
 *	The stack term is BOUNDED for the reason swpexpand() records: this
 *	port sizes a stack to the whole window at exec rather than growing
 *	it, so the raw figure is not what a process has committed to.  The
 *	initial stack (DFLSSIZ) is the honest commitment; growth beyond it is
 *	the pager's problem, not the reservation's.
 *
 *	ds and ss are in clicks, as u_dsize and u_ssize are.
 */
int
swapcommit(ds, ss)
	long ds, ss;
{
	long stack;

	stack = ss;
	if (stack > (long)btoc(DFLSSIZ))
		stack = (long)btoc(DFLSSIZ);
	if (ds < 0)
		ds = 0;
	if (stack < 0)
		stack = 0;
	return ((int)(ds + stack));
}

/*
 * swapreserve -- commit `pages' more pages of swap, or refuse.
 *
 *	Returns 1 and records the commitment, or 0 when the area cannot
 *	cover it.
 *
 *	THE BUDGET IS TOTAL CAPACITY (pool + swap), NOT SWAP ALONE, and that
 *	is a deliberate deviation from upstream.  4.3BSD reserves against the
 *	swap area on the assumption that swap is generously sized -- commonly
 *	twice RAM -- so "every page of this process could be swapped out" is
 *	the right admission test there.  This machine's swap is 4064 pages
 *	against a 15556-page pool: 26% of RAM.  Applying upstream's test here
 *	refuses the FIFTH of sixteen children that each want 1000 pages, on a
 *	machine that can hold and run all sixteen -- measured as
 *	`MEMPRESS2 FORK-FAIL 4 at child 4`, after which the pressure test
 *	never finishes.
 *
 *	What this machine can actually answer is "would this process fit at
 *	all", and that is pool plus swap.  The tighter, truly upstream test --
 *	"could this process be swapped out in full, right now" -- needs a swap
 *	area sized for it, and this one is not.  Recorded here rather than
 *	quietly loosening the check: a port with a properly sized swap area
 *	could make this figure swap-only again, and this comment says where
 *	the line is.
 *
 *	The comparison is against capacity, not against the free count: a
 *	reserved page is one a process MAY need, and pages already written out
 *	are still counted in swapnpages until they come back.  Double-counting
 *	them would refuse a fork the machine could survive, so the budget is
 *	capacity minus prior commitments, and the free count is a separate,
 *	smaller number that the pager reads.
 *
 *	NO SWAP AREA MEANS NO RESERVATION, and the choice is deliberate.
 *	With swaptotal 0 this answers 1 -- "nothing to reserve against" --
 *	rather than 0.  A machine with no swap device runs processes that
 *	stay resident, which is exactly what it does today and what the boot
 *	self-test depends on before swapenable() runs: refusing would make
 *	fork fail on every no-swap machine and take the whole boot with it.
 *	Admission control is only meaningful where there is an area to run
 *	out of; where there is none, "does it fit in RAM" is not this
 *	function's question.
 */
int
swapreserve(pages)
	int pages;
{
	if (pages <= 0)
		return (1);
	if (swaptotal == 0)
		return (1);		/* no swap area: nothing to reserve */
	if (swapcommitted + pages > swaptotal)
		return (0);
	swapcommitted += pages;
	return (1);
}

/*
 * swapunreserve -- give back a commitment made by swapreserve.
 *
 *	Called when a process exits and when an exec replaces an image with a
 *	smaller one.  Over-releasing would hand the machine more budget than
 *	it has, so the count is floored at zero rather than allowed to go
 *	negative.
 */
swapunreserve(pages)
	int pages;
{
	if (pages <= 0)
		return;
	if (pages > swapcommitted)
		swapcommitted = 0;
	else
		swapcommitted -= pages;
}

/*
 * swapdev itself is declared in systm.h, as it is in 4.3BSD -- it is read
 * from outside this file (ufs_subr.c compares against it), and one
 * declaration in the header is where a global belongs.
 */

#define	SWFREE(b)	(swap_bitmap[(b) >> 3] & (1 << ((b) & 7)))
#define	SWSET(b)	(swap_bitmap[(b) >> 3] |= (1 << ((b) & 7)))
#define	SWCLR(b)	(swap_bitmap[(b) >> 3] &= ~(1 << ((b) & 7)))

/*
 * swapmapblock / swapunmapblock -- the 4.3BSD dmmax interleave.
 *
 *	The virtual swap address space is laid out in dmmax-block chunks
 *	taken round-robin from swdevt[]: chunk 0 on device 0, chunk 1 on
 *	device 1, ..., chunk nswdev on device 0 again.  This is 4.3BSD's
 *	swstrategy() mapping (sys/sys/vm_sw.c), moved to the two places a
 *	page is read or written because this port transfers a page at a time
 *	rather than a segment.
 *
 *	swapmapblock returns 0 with *devp and *blkp filled in, or -1 when the
 *	virtual block is not in a configured device.  swapunmapblock is the
 *	inverse, for the asynchronous completion routine, which gets back
 *	only the buffer the driver was handed.
 */
int
swapmapblock(vblk, devp, blkp)
	int vblk;
	dev_t *devp;
	int *blkp;
{
	register int chunk, idx;

	if (nswdev <= 0 || dmmax <= 0)
		return (-1);
	chunk = vblk / dmmax;
	idx = chunk % nswdev;
	if (swdevt[idx].sw_dev == 0)
		return (-1);
	*devp = swdevt[idx].sw_dev;
	*blkp = (chunk / nswdev) * dmmax + (vblk % dmmax);
	return (0);
}

static int
swapunmapblock(dev, blk)
	dev_t dev;
	int blk;
{
	register int i, chunk;

	if (nswdev <= 0 || dmmax <= 0)
		return (-1);
	for (i = 0; i < nswdev; i++)
		if (swdevt[i].sw_dev == dev) {
			chunk = i + (blk / dmmax) * nswdev;
			return (chunk * dmmax + (blk % dmmax));
		}
	return (-1);
}

/*
 * swapinit -- count the configured swap devices, empty the map, and report.
 *
 *	Called once at boot.  swdevt's terminating entry has sw_dev == 0, so a
 *	config with no swap device leaves swapdev 0 and every caller below
 *	reports "no space" -- the honest answer, and the one the miniatures
 *	relied on.
 *
 *	The map starts EMPTY, exactly as 4.3BSD's does: init_main.c upstream
 *	says "some of this space will not be available until a swapon()".  A
 *	device becomes usable when something asks -- /etc/swapon through the
 *	syscall, or the boot self-test through swapenable() below.  The first
 *	version of this walked swdevt and turned on the configured partition
 *	at boot, which made the swapon syscall unnecessary and therefore
 *	untested.  It is the wrong shape: which devices are swap is a policy
 *	decision made by rc, not by the kernel.
 *
 *	The dump device is a different question from the swap area: it is
 *	armed whether or not anything has called swapon(), because the panic
 *	worth dumping is the one during boot, before /etc/rc has run.  For a
 *	"swap generic" kernel i386/swapgeneric.c arms it from the root disk in
 *	setconf(); for an explicit configuration the generated swap file
 *	initialises dumpdev.  The area itself stays disabled.
 */
swapinit()
{
	register int i;
	register struct swdevt *sp;

	for (i = 0; i < (NSWPBLK + 7) / 8; i++)
		swap_bitmap[i] = 0;
	for (i = 0; i < (NSWPBLK / SWBLKPERPAGE + 7) / 8; i++) {
		swpbusy[i] = 0;
		swpbad[i] = 0;
	}
	nswdev = 0;
	for (sp = swdevt; sp->sw_dev; sp++) {
		sp->sw_freed = 0;
		if (sp->sw_nblks == 0)
			sp->sw_nblks = 32512;	/* fallback: swapon asks the label */
		nswdev++;
	}
	if (dmmax == 0)
		dmmax = SWPDEFDMMAX;
	nswap = 0;
	swapnpages = 0;
	swapdev = 0;
	swpmapend = 0;
	swpnext = 0;
	swpinflight = 0;
	swaptotal = 0;
	printf("swap: none (nswap 0)\n");
	/*
	 *	Only the device is named here.  How much of it the dump can use
	 *	is a question for dumpsys(), which asks at panic time, after the
	 *	disklabel has certainly been read: asking it here would call
	 *	wdpsize() before anything has necessarily opened the disk, and a
	 *	partition size of "the whole drive, no label yet" is how a dump
	 *	ends up written over a file system.  (For a swap-generic build
	 *	setconf() re-arms dumpdev from the root disk after the boot
	 *	device is known; this line reports the configured default.)
	 */
	if (dumpdev != NODEV)
		printf("dump: dev %x\n", dumpdev);
}

/*
 * swapenable -- turn on one swap device: `dev', which holds `nblks'
 * 512-byte blocks.
 *
 *	This is the part swapon() and the boot self-test share, and it is
 *	4.3BSD's swfree() for this port's page bitmap: the device's blocks are
 *	entered at the virtual chunks the dmmax interleave gives its entry in
 *	swdevt[].  A second, third or fourth device can be enabled the same
 *	way -- swapon(2) named each one, which is what `swapon -a' over
 *	/etc/fstab does -- and allocations then run across all of them in
 *	dmmax-block runs.  Only the blocks of ENABLED devices are free in the
 *	map; a chunk belonging to a device not enabled stays zero and the
 *	allocator skips it.
 *
 *	Returns 0, or EBUSY for an already enabled device, EINVAL for a
 *	device not in swdevt[], ENXIO for none or not present, ENOMEM when
 *	no block of the area fits the map.
 */
int
swapenable(dev, nblks)
	dev_t dev;
	int nblks;
{
	register int i, k, b, base, blocks, take, pages, remaining, added;
	register struct swdevt *sp;
	extern int pmap_freecount();

	if (dev == 0 || nblks <= 0)
		return (ENXIO);
	for (i = 0; swdevt[i].sw_dev; i++)
		if (swdevt[i].sw_dev == dev)
			break;
	if (swdevt[i].sw_dev == 0)
		return (EINVAL);
	sp = &swdevt[i];
	if (sp->sw_freed)
		return (EBUSY);
	/*
	 *	AND THE DEVICE HAS TO EXIST.
	 *
	 *	A device number is a compile-time fact: swdevt names wd0b
	 *	whether or not there is a wd0 on the machine, so being handed
	 *	one proves nothing.  Opening it is the only honest question,
	 *	and it is the question swapon(2) has already put to namei
	 *	before it gets here.
	 *
	 *	THE BOOT SELF-TEST DOES NOT GO THROUGH namei.  It calls this
	 *	directly, so without this check a machine with no disk
	 *	"enabled" swap on a device that is not there, then tested it,
	 *	and a floppy-only machine -- which needs no swap to boot --
	 *	failed its own boot over a facility it does not have and does
	 *	not need.  That is the tail wagging the dog: the test's
	 *	assumption, not the machine, was wrong.
	 *
	 *	Answering ENXIO here is the same answer the open gives, so a
	 *	caller cannot tell the two apart -- which is right, because
	 *	from outside they are the same fact.
	 */
	if (major(dev) >= nblkdev || bdevsw[major(dev)].d_open == 0)
		return (ENXIO);
	if ((*bdevsw[major(dev)].d_open)(dev, FREAD) != 0)
		return (ENXIO);
	if (nswdev <= 0)
		return (ENXIO);		/* swapinit() has not run */
	if (dmmax <= 0)
		dmmax = SWPDEFDMMAX;

	/*
	 *	Place the device's blocks at the virtual chunks for its table
	 *	index: index i owns chunks i, i+nswdev, i+2*nswdev, ...  The
	 *	last chunk may hold fewer than dmmax blocks, and the partial
	 *	page (if the label's size is not a multiple of a page) is not
	 *	usable by this pager: one transfer is one page.
	 */
	added = 0;
	remaining = nblks;
	for (k = 0; remaining > 0; k++) {
		base = (i + k * nswdev) * dmmax;
		if (base + SWBLKPERPAGE > NSWPBLK)
			break;
		take = remaining > dmmax ? dmmax : remaining;
		remaining -= take;
		blocks = take & ~(SWBLKPERPAGE - 1);
		if (base + blocks > NSWPBLK)
			blocks = (NSWPBLK - base) & ~(SWBLKPERPAGE - 1);
		/*
		 *	Don't use the first cluster of the device, in case it
		 *	starts with a label or boot block -- 4.3BSD's swfree()
		 *	does the same (vm_sw.c: "Don't use the first cluster
		 *	of the device in case it starts with a label or boot
		 *	block").  On this machine it is not caution but a
		 *	measured refusal: wdstrategy() returns EROFS for a
		 *	write at block 0 unless the label write has been
		 *	enabled, and a swap area whose partition starts at
		 *	sector 0 (the swap disk's partition b) cannot be
		 *	written there at all.  CLSIZE is 1 here, so the
		 *	cluster is one page.
		 */
		if (k == 0) {
			base += SWBLKPERPAGE;
			blocks -= SWBLKPERPAGE;
		}
		if (blocks <= 0)
			continue;
		for (b = base; b < base + blocks; b++)
			SWSET(b);
		added += blocks;
		if (base + blocks > swpmapend)
			swpmapend = base + blocks;
	}
	if (added == 0)
		return (ENOMEM);

	pages = added / SWBLKPERPAGE;
	swapnpages += pages;
	nswap += added;
	sp->sw_freed = 1;
	if (swapdev == 0)
		swapdev = dev;
	/*
	 *	The admission budget, and it is NOT the swap size: see
	 *	swapreserve's comment.  Pool plus all enabled swap is what the
	 *	machine can hold; swap alone is what it can page out, which on
	 *	this configuration is far smaller.
	 */
	swaptotal = nswap / SWBLKPERPAGE + pmap_freecount();
	printf("swap: %d blocks, %d pages, dev %x\n", added, pages, dev);
	return (0);
}

/*
 * swapused -- how many pages of the area are allocated.
 *
 *	nswap counts the blocks of the enabled devices and swapnpages the
 *	free pages, so their difference is the used count.  (A scan of the
 *	bitmap cannot be used for the count now that the map has holes at
 *	the chunks of devices that are not enabled: a hole and an allocated
 *	block both read zero.)
 */
int
swapused()
{

	return (nswap / SWBLKPERPAGE - swapnpages);
}

/*
 * swapdisable -- turn every swap area off and empty the map.
 *
 *	4.3BSD has no "unswapon" syscall and this is not one: it exists so the
 *	boot self-test can put the machine back the way it found it, leaving
 *	/etc/swapon genuinely fresh devices to enable.  Without it the self
 *	test would consume the enables the machine has, and the swapon
 *	command could only ever be shown failing with EBUSY.
 *
 *	A page that is ON swap when this runs is lost -- its slot is freed and
 *	nothing brings it back.  That is why it is for the self-test, where
 *	the pages were made by the self-test, and not something userland can
 *	call.
 */
swapdisable()
{
	register int i;
	register struct swdevt *sp;

	for (i = 0; i < (NSWPBLK + 7) / 8; i++)
		swap_bitmap[i] = 0;
	for (i = 0; i < (NSWPBLK / SWBLKPERPAGE + 7) / 8; i++) {
		swpbusy[i] = 0;
		swpbad[i] = 0;
	}
	for (sp = swdevt; sp->sw_dev; sp++)
		sp->sw_freed = 0;
	swapdev = 0;
	swapnpages = 0;
	nswap = 0;
	swpmapend = 0;
	swpnext = 0;
	swpinflight = 0;
	swaptotal = 0;
}

/*
 * swapon -- system call: start swapping on the device `name'.
 *
 *	4.3BSD's: look the name up in swdevt[], insist on a block device,
 *	refuse a device already enabled with EBUSY, refuse an unknown one
 *	with EINVAL.  One call enables one device; `swapon -a' in rc calls it
 *	for every swap line of /etc/fstab, and each enabled device gets its
 *	chunks of the interleaved swap address space (swapenable below).
 *	The allocation underneath differs -- this port swaps whole pages out
 *	of a bitmap rather than segments out of a resource map -- but the
 *	contract and the table are 4.3BSD's.
 */
swapon()
{
	struct a {
		char	*name;
	} *uap = (struct a *)u.u_ap;
	register struct inode *ip;
	dev_t dev;
	register struct swdevt *sp;
	register struct nameidata *ndp = &u.u_nd;

	if (!suser())
		return;
	ndp->ni_nameiop = LOOKUP | FOLLOW;
	ndp->ni_segflg = UIO_USERSPACE;
	ndp->ni_dirp = uap->name;
	ip = namei(ndp);
	if (ip == NULL)
		return;
	if ((ip->i_mode & IFMT) != IFBLK) {
		u.u_error = ENOTBLK;
		iput(ip);
		return;
	}
	dev = (dev_t)ip->i_rdev;
	iput(ip);
	if (major(dev) >= nblkdev) {
		u.u_error = ENXIO;
		return;
	}
	for (sp = &swdevt[0]; sp->sw_dev; sp++)
		if (sp->sw_dev == dev) {
			register long nb;

			if (sp->sw_freed) {
				u.u_error = EBUSY;
				return;
			}
			/*
			 *	HOW BIG THE AREA IS comes from the LABEL.
			 *
			 *	swdevt carries a number too, and it is a second
			 *	copy of a fact the disk already knows -- so on a
			 *	disk whose partition b was resized, the kernel's
			 *	copy is silently wrong and the pager is handed
			 *	less area than the disk has.  Asking the label
			 *	is what makes a swap DISK work at all, since
			 *	swdevt cannot know how big wd1b is.
			 *
			 *	THIS IS SAFE HERE AND NOT AT swapinit().  The
			 *	label read goes through wdstrategy() and blocks
			 *	on sleep(), so it must not run during boot
			 *	before the scheduler is up: doing it there
			 *	panicked with "sleep: NULL channel" on every
			 *	boot and took the whole gate down.  swapon(2)
			 *	is called from /etc/rc, with the disks probed and
			 *	processes running, which is where 4.3BSD expects
			 *	a device to be opened.
			 */
			nb = 0;
			if (major(dev) >= 0 && major(dev) < nblkdev &&
			    bdevsw[major(dev)].d_psize != 0)
				nb = (*bdevsw[major(dev)].d_psize)(dev);
			if (nb > 0)
				sp->sw_nblks = nb;
			u.u_error = swapenable(sp->sw_dev, sp->sw_nblks);
			return;
		}
	u.u_error = EINVAL;
}

/*
 * swapalloc -- one page's worth of contiguous swap blocks.
 *
 *	Returns the first block, or -1 when the area is full.  Contiguity is
 *	required because the transfer is one operation of NBPG bytes.
 *
 *	Every free page is aligned to SWBLKPERPAGE (8 blocks) and so are the
 *	dmmax chunk boundaries (dmmax is a multiple of 8); the 8 blocks of a
 *	page therefore also occupy exactly one byte of swap_bitmap, with 0xff
 *	meaning all eight free.  A hole -- a chunk belonging to a device that
 *	is not enabled -- is zero and is skipped like an allocated page.
 *
 *	The scan is over the whole VIRTUAL map up to swpmapend and starts at
 *	swpnext, which moves past the page just handed out and wraps.  That is
 *	what keeps an allocation cheap when the map is interleaved with three
 *	devices' worth of address space and only one device is enabled: the
 *	holes cost a byte test each, once, rather than a rescan from zero on
 *	every allocation.
 */
int
swapalloc()
{
	register int b, first;
	register int pass, lo, hi;

	if (swapdev == 0 || swapnpages <= 0)
		return (-1);
	first = -1;
	for (pass = 0; pass < 2 && first < 0; pass++) {
		if (pass == 0) {
			lo = swpnext;
			if (lo < 0 || lo >= swpmapend)
				lo = 0;
			hi = swpmapend;
		} else {
			lo = 0;
			hi = swpnext;
			if (hi > swpmapend)
				hi = swpmapend;
		}
		lo &= ~(SWBLKPERPAGE - 1);
		for (b = lo; b + SWBLKPERPAGE <= hi; b += SWBLKPERPAGE) {
			if (swap_bitmap[b >> 3] != 0xff)
				continue;
			first = b;
			break;
		}
	}
	if (first < 0)
		return (-1);
	for (b = first; b < first + SWBLKPERPAGE; b++)
		SWCLR(b);
	swpnext = first + SWBLKPERPAGE;
	if (swpnext >= swpmapend)
		swpnext = 0;
	swapnpages--;
	return (first);
}

/*
 * swapfree -- give a page's blocks back.
 */
swapfree(blkno)
	int blkno;
{
	register int b;

	if (swapdev == 0 || blkno < 0)
		return;
	for (b = blkno; b < blkno + SWBLKPERPAGE; b++) {
		if (SWFREE(b)) {
			printf("swapfree: block %d already free\n", b);
			return;
		}
		SWSET(b);
	}
	/*
	 *	The page is nobody's now, so the in-flight and failed marks go
	 *	with it.  Leaving them would poison the slot for whoever gets it
	 *	next: a live page whose bit was still set would make the next
	 *	fault on it sleep for an I/O that is never coming.
	 */
	SWPCLRBUSY(blkno);
	SWPCLRBAD(blkno);
	swapnpages++;
}

/*
 * swap -- move one page to or from the swap area.
 *
 *	`addr' is a PHYSICAL address, because the caller has a page frame and
 *	not a virtual address: the page being evicted is reached through
 *	ctob(), and the page faulted back is the one just allocated.
 *
 *	NOT bwrite(), in either direction.  bwrite() clears B_READ from the
 *	buffer's flags before calling the driver, so a read sent through it
 *	arrives as a WRITE: the page is written out and nothing is read back.
 *	That fails silently -- the caller sees success, the page keeps
 *	whatever pmap_alloc() left in it, and the restored page has the wrong
 *	contents.  The idiom is bread()'s: set B_READ, call the strategy
 *	routine, then biowait().
 *
 *	B_ERROR is reported.  Always returning 0, as the first version of
 *	this did, means a failed transfer looks like a successful one and the
 *	page is thrown away.
 *
 *	Returns 0 on success, an error number otherwise.
 */
int
swap(dblkno, addr, rdflg)
	int dblkno;
	unsigned addr;
	int rdflg;
{
	register struct buf *bp;
	register int err;
	dev_t dev;
	int blk;

	if (swapdev == 0)
		return (ENXIO);
	if (swapmapblock(dblkno, &dev, &blk) < 0)
		return (EIO);
	bp = geteblk(NBPG);
	if (bp == 0)
		return (ENOMEM);
	bp->b_dev = dev;
	bp->b_blkno = (daddr_t)blk;
	bp->b_bcount = NBPG;
	bp->b_error = 0;
	/*
	 *	The page travels THROUGH the buffer's own data area, and
	 *	b_un.b_addr is left alone.
	 *
	 *	The first version pointed b_un.b_addr at the caller's frame and
	 *	let the driver read and write there directly.  That poisoning
	 *	lasts: allocbuf() never re-points b_un.b_addr -- its "size does
	 *	not change" case returns immediately -- so brelse() puts the
	 *	buffer back on the free list still naming a PROCESS PAGE, and
	 *	when the caller frees that page somebody else gets it and the
	 *	buffer cache writes into their memory.
	 *
	 *	That is the free-list corruption that panicked in getnewbuf
	 *	with a garbage cr2: not swap I/O at the wrong address, but a
	 *	buffer left pointing at an address the allocator was about to
	 *	reuse.  One bcopy each way is the whole cost of not doing it.
	 */
	if (rdflg == 0)
		bcopy((caddr_t)addr, bp->b_un.b_addr, NBPG);
	bp->b_flags = B_BUSY | (rdflg ? B_READ : 0);
	(*bdevsw[major(dev)].d_strategy)(bp);
	biowait(bp);
	err = 0;
	if (bp->b_flags & B_ERROR) {
		err = bp->b_error ? bp->b_error : EIO;
		bp->b_flags &= ~B_ERROR;
	} else if (rdflg)
		bcopy(bp->b_un.b_addr, (caddr_t)addr, NBPG);
	brelse(bp);
	return (err);
}

static swapdone();
extern int sleep();
extern int wakeup();

/*
 * swapasync -- start writing a page to swap, and return without waiting.
 *
 *	THE POINT OF THIS FUNCTION.  swap() above ends in biowait(), so
 *	whoever reclaims -- the clock, the blind evictor, a faulting process
 *	that needs a frame -- eats the whole disk latency.  On an emulated
 *	386 a page write is milliseconds and a machine under pressure does
 *	thousands of them, so the machine spends its time waiting for a disk
 *	that is doing exactly what it was told.
 *
 *	The page's contents are copied into the buffer BEFORE anything is
 *	changed, so the frame can be released the moment the transfer has
 *	started.  After that:
 *
 *	  - a fault on that page finds PM_SWP in its pte, sees the slot is in
 *	    flight, and WAITS (swapquiesce), so it can never read a page that
 *	    is half written;
 *	  - the interrupt clears the bit and wakes the waiters;
 *	  - a failed write marks the slot bad, so the later read fails
 *	    cleanly instead of handing back whatever the drive left there.
 *
 *	Returns 0 when the transfer has started, or a UNIX error.  NOT "the
 *	write succeeded" -- that is not known yet, and pretending otherwise
 *	is how a failure would go unnoticed.
 */
swapasync(dblkno, addr)
	int dblkno;
	unsigned addr;
{
	register struct buf *bp;
	dev_t dev;
	int blk;

	if (swapdev == 0)
		return (ENXIO);
	if (swapmapblock(dblkno, &dev, &blk) < 0)
		return (EIO);
	bp = geteblk(NBPG);
	if (bp == 0)
		return (ENOMEM);
	/*
	 *	Copy first.  Once the transfer starts the frame belongs to the
	 *	pager again, so this is the last moment the contents can be
	 *	taken; doing it after the strategy call would be a race with
	 *	the very reuse this function exists to allow.
	 */
	bcopy((caddr_t)addr, bp->b_un.b_addr, NBPG);
	bp->b_dev = dev;
	bp->b_blkno = (daddr_t)blk;
	bp->b_bcount = NBPG;
	bp->b_error = 0;
	bp->b_resid = 0;
	bp->b_flags = B_BUSY;
	bp->b_iodone = swapdone;
	bp->b_flags |= B_CALL;		/* biodone calls swapdone, not wakeup */
	SWPSETBUSY(dblkno);
	swpinflight++;
	swpasyncwrites++;
	(*bdevsw[major(dev)].d_strategy)(bp);
	return (0);
}

/*
 * swapdone -- the interrupt's half of an asynchronous swap write.
 *
 *	Runs from biodone() in interrupt context, which is why it does the
 *	smallest possible amount of work: clear the in-flight bit, remember a
 *	failure, release the buffer, wake anybody waiting.
 *
 *	biodone() returns immediately after calling b_iodone (B_CALL), so
 *	this function owns the brelse.
 */
static
swapdone(bp)
	struct buf *bp;
{
	register int err, slot;

	/*
	 *	The busy and bad bits are indexed by the VIRTUAL slot the pte
	 *	holds.  The buffer carries the device and the local block the
	 *	driver was given, so the slot is recovered from those two; the
	 *	driver does not change either (wd.c adds the partition offset
	 *	to a local variable).
	 */
	slot = swapunmapblock(bp->b_dev, (int)bp->b_blkno);
	err = 0;
	if (bp->b_flags & B_ERROR) {
		err = bp->b_error ? bp->b_error : EIO;
		printf("swap: write of block %d failed (%d)\n", slot, err);
	}
	if (slot >= 0) {
		if (err)
			SWPSETBAD(slot);
		SWPCLRBUSY(slot);
	}
	brelse(bp);
	if (swpinflight > 0)
		swpinflight--;
	/*
	 *	Wake the channel unconditionally.  A waiter rechecks its own
	 *	slot bit, so waking when the sleeper was waiting for a
	 *	DIFFERENT page costs one loop and no correctness; not waking
	 *	it would cost a hang.  The count is kept only so a debugger
	 *	can see whether anything is in flight.
	 */
	wakeup((caddr_t)&swpchan);
}

/*
 * swapquiesce -- wait until any I/O on this swap page has finished.
 *
 *	The fault path calls this before reading a slot, because the slot may
 *	have been handed out by the clock microseconds ago and the drive may
 *	still be writing the page it is about to read.  The sleep is bounded
 *	by the I/O itself: the interrupt always arrives, or the drive is
 *	dead and the slot is marked bad.
 *
 *	Returns 0 when the page is settled, or EIO if its write failed.
 */
swapquiesce(dblkno)
	int dblkno;
{
	register int spins;

	if (swapdev == 0)
		return (0);
	spins = 0;
	while (SWPBUSY(dblkno) && spins < 30000) {
		swpwaits++;
		(void) sleep((caddr_t)&swpchan, PRIBIO);
		spins++;
	}
	if (SWPBUSY(dblkno))
		return (EIO);		/* never came back: treat as broken */
	if (SWPBAD(dblkno))
		return (EIO);
	return (0);
}

/*
 * swkill -- the system is out of swap and must kill a process to recover.
 *
 *	4.3BSD's version prints a message naming the process and sends it
 *	SIGKILL.  With a swap device the condition can arise, so this does
 *	what it says.
 */
swkill(p, rout)
	struct proc *p;
	char *rout;
{

	psignal(p, SIGKILL);
	printf("%s: pid %d killed: out of swap\n", rout, p->p_pid);
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_swp.c	7.4 (Berkeley) 5/6/88
 */

#include "../machine/pte.h"

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "buf.h"
#include "conf.h"
#include "proc.h"
#include "seg.h"
#include "vm.h"
#include "trace.h"
#include "map.h"
#include "uio.h"

/*
 * Swap IO headers -
 * They contain the necessary information for the swap I/O.
 * At any given time, a swap header can be in three
 * different lists. When free it is in the free list, 
 * when allocated and the I/O queued, it is on the swap 
 * device list, and finally, if the operation was a dirty 
 * page push, when the I/O completes, it is inserted 
 * in a list of cleaned pages to be processed by the pageout daemon.
 */
struct	buf *swbuf;

/*
 * swap I/O -
 *
 * If the flag indicates a dirty page push initiated
 * by the pageout daemon, we map the page into the i th
 * virtual page of process 2 (the daemon itself) where i is
 * the index of the swap header that has been allocated.
 * We simply initialize the header and queue the I/O but
 * do not wait for completion. When the I/O completes,
 * biodone() will link the header to a list of cleaned
 * pages to be processed by the pageout daemon.
 */
swap(p, dblkno, addr, nbytes, rdflg, flag, dev, pfcent)
	struct proc *p;
	swblk_t dblkno;
	caddr_t addr;
	int nbytes, rdflg, flag;
	dev_t dev;
	u_int pfcent;
{
	register struct buf *bp;
	register struct pte *dpte, *vpte;
	register u_int c;
	int p2dp, s, error = 0;
	struct buf *getswbuf();
	int swdone();

	bp = getswbuf(PSWP+1);
	bp->b_flags = B_BUSY | B_PHYS | rdflg | flag;
	if ((bp->b_flags & (B_DIRTY|B_PGIN)) == 0)
		if (rdflg == B_READ)
			sum.v_pswpin += btoc(nbytes);
		else
			sum.v_pswpout += btoc(nbytes);
	bp->b_proc = p;
	if (flag & B_DIRTY) {
		p2dp = ((bp - swbuf) * CLSIZE) * KLMAX;
		dpte = dptopte(&proc[2], p2dp);
		vpte = vtopte(p, btop(addr));
		for (c = 0; c < nbytes; c += NBPG) {
			if (vpte->pg_pfnum == 0 || vpte->pg_fod)
				panic("swap bad pte");
			*dpte++ = *vpte++;
		}
		bp->b_un.b_addr = (caddr_t)ctob(dptov(&proc[2], p2dp));
		bp->b_flags |= B_CALL;
		bp->b_iodone = swdone;
		bp->b_pfcent = pfcent;
	} else
		bp->b_un.b_addr = addr;
	while (nbytes > 0) {
		bp->b_bcount = nbytes;
		minphys(bp);
		c = bp->b_bcount;
		bp->b_blkno = dblkno;
		bp->b_dev = dev;
#ifdef TRACE
		trace(TR_SWAPIO, dev, bp->b_blkno);
#endif
		(*bdevsw[major(dev)].d_strategy)(bp);
		/* pageout daemon doesn't wait for pushed pages */
		if (flag & B_DIRTY) {
			if (c < nbytes)
				panic("big push");
			return (0);
		} else {
			s = splbio();
			while ((bp->b_flags & B_DONE) == 0)
				sleep((caddr_t)bp, PSWP);
			splx(s);
		}
		bp->b_un.b_addr += c;
		bp->b_flags &= ~B_DONE;
		if (bp->b_flags & B_ERROR) {
			if ((flag & (B_UAREA|B_PAGET)) || rdflg == B_WRITE)
				panic("hard IO err in swap");
			swkill(p, "swap: read error from swap device");
			error = EIO;
		}
		nbytes -= c;
		dblkno += btodb(c);
	}
	bp->b_flags &= ~(B_BUSY|B_WANTED|B_PHYS|B_PAGET|B_UAREA|B_DIRTY);
	freeswbuf(bp);
	return (error);
}

/*
 * Put a buffer on the clean list after I/O is done.
 * Called from biodone.
 */
swdone(bp)
	register struct buf *bp;
{
	register int s;

	if (bp->b_flags & B_ERROR)
		panic("IO err in push");
	s = splbio();
	bp->av_forw = bclnlist;
	cnt.v_pgout++;
	cnt.v_pgpgout += bp->b_bcount / NBPG;
	bclnlist = bp;
	if (bswlist.b_flags & B_WANTED)
		wakeup((caddr_t)&proc[2]);
	splx(s);
}

/*
 * If rout == 0 then killed on swap error, else
 * rout is the name of the routine where we ran out of
 * swap space.
 */
swkill(p, rout)
	struct proc *p;
	char *rout;
{

	printf("pid %d: %s\n", p->p_pid, rout);
	uprintf("sorry, pid %d was killed in %s\n", p->p_pid, rout);
	/*
	 * To be sure no looping (e.g. in vmsched trying to
	 * swap out) mark process locked in core (as though
	 * done by user) after killing it so noone will try
	 * to swap it out.
	 */
	psignal(p, SIGKILL);
	p->p_flag |= SULOCK;
}

/*
 * Raw I/O. The arguments are
 *	The strategy routine for the device
 *	A buffer, which will either be a special buffer header owned
 *	    exclusively by the device for this purpose, or NULL,
 *	    indicating that we should use a swap buffer
 *	The device number
 *	Read/write flag
 * Essentially all the work is computing physical addresses and
 * validating them.
 * If the user has the proper access privilidges, the process is
 * marked 'delayed unlock' and the pages involved in the I/O are
 * faulted and locked. After the completion of the I/O, the above pages
 * are unlocked.
 */
physio(strat, bp, dev, rw, mincnt, uio)
	int (*strat)(); 
	register struct buf *bp;
	dev_t dev;
	int rw;
	u_int (*mincnt)();
	struct uio *uio;
{
	register struct iovec *iov;
	register int c;
	char *a;
	int s, allocbuf = 0, error = 0;
	struct buf *getswbuf();

	if (bp == NULL) {
		allocbuf = 1;
		bp = getswbuf(PRIBIO+1);
	}
	for (; uio->uio_iovcnt; uio->uio_iov++, uio->uio_iovcnt--) {
		iov = uio->uio_iov;
		if (!useracc(iov->iov_base, (u_int)iov->iov_len,
		    rw == B_READ ? B_WRITE : B_READ)) {
			error = EFAULT;
			break;
		}
		if (!allocbuf) {	/* only if sharing caller's buffer */
			s = splbio();
			while (bp->b_flags&B_BUSY) {
				bp->b_flags |= B_WANTED;
				sleep((caddr_t)bp, PRIBIO+1);
			}
			splx(s);
		}
		bp->b_error = 0;
		bp->b_proc = u.u_procp;
		bp->b_un.b_addr = iov->iov_base;
		while (iov->iov_len > 0) {
			bp->b_flags = B_BUSY | B_PHYS | B_RAW | rw;
			bp->b_dev = dev;
			bp->b_blkno = btodb(uio->uio_offset);
			bp->b_bcount = iov->iov_len;
			(*mincnt)(bp);
			c = bp->b_bcount;
			u.u_procp->p_flag |= SPHYSIO;
			vslock(a = bp->b_un.b_addr, c);
			(*strat)(bp);
			s = splbio();
			while ((bp->b_flags & B_DONE) == 0)
				sleep((caddr_t)bp, PRIBIO);
			vsunlock(a, c, rw);
			u.u_procp->p_flag &= ~SPHYSIO;
			if (bp->b_flags&B_WANTED)	/* rare */
				wakeup((caddr_t)bp);
			splx(s);
			c -= bp->b_resid;
			bp->b_un.b_addr += c;
			iov->iov_len -= c;
			uio->uio_resid -= c;
			uio->uio_offset += c;
			/* temp kludge for tape drives */
			if (bp->b_resid || (bp->b_flags&B_ERROR))
				break;
		}
		bp->b_flags &= ~(B_BUSY | B_WANTED | B_PHYS | B_RAW);
		error = geterror(bp);
		/* temp kludge for tape drives */
		if (bp->b_resid || error)
			break;
	}
	if (allocbuf)
		freeswbuf(bp);
	return (error);
}

u_int
minphys(bp)
	struct buf *bp;
{
	if (bp->b_bcount > MAXPHYS)
		bp->b_bcount = MAXPHYS;
}

static
struct buf *
getswbuf(prio)
	int prio;
{
	int s;
	struct buf *bp;

	s = splbio();
	while (bswlist.av_forw == NULL) {
		bswlist.b_flags |= B_WANTED;
		sleep((caddr_t)&bswlist, prio);
	}
	bp = bswlist.av_forw;
	bswlist.av_forw = bp->av_forw;
	splx(s);
	return (bp);
}

static
freeswbuf(bp)
	struct buf *bp;
{
	int s;

	s = splbio();
	bp->av_forw = bswlist.av_forw;
	bswlist.av_forw = bp;
	if (bswlist.b_flags & B_WANTED) {
		bswlist.b_flags &= ~B_WANTED;
		wakeup((caddr_t)&bswlist);
		wakeup((caddr_t)&proc[2]);
	}
	splx(s);
}

rawread(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	return (physio(cdevsw[major(dev)].d_strategy, (struct buf *)NULL,
	    dev, B_READ, minphys, uio));
}

rawwrite(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	return (physio(cdevsw[major(dev)].d_strategy, (struct buf *)NULL,
	    dev, B_WRITE, minphys, uio));
}

#endif /* i386 */
