/*
 * vm_sched.c -- 4.3BSD's text, and this machine's.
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
 *	@(#)vm_sched.c	7.3 (Berkeley) 5/9/91
 */

/*
 * The swapper's half of the scheduler, after 4.3BSD's sys/vm_sched.c.
 *
 *	4.3BSD runs its swapper as process 0: sched() is an endless loop that
 *	picks a runnable process, and when there is none it sleeps on `runout'
 *	and swaps processes in and out in the meantime.  This port has the same
 *	process 0 loop (kern_synch.c), so the same place is available -- the
 *	top of the loop, where whichqs is empty.  Nothing else can run, so
 *	nothing is delayed by the swap I/O, and process 0's own context can
 *	sleep in biowait().  That last part is what makes this work at all:
 *	the swap path here WAITS for the transfer, and a clock-interrupt
 *	context can not.
 *
 *	The policy is upstream's, and the constants are upstream's numbers:
 *
 *	  lotsfree	512K -- above this, nothing is pushed out.
 *	  desfree	200K -- below this for a while, processes get swapped.
 *	  minfree	 64K -- below this, the paging rate is no longer the
 *			only thing that matters; something has to go.
 *	  maxslp	20 s -- a process asleep longer than this is deadwood.
 *
 *	The two actions:
 *
 *	  out	 swap out the longest-sleeping swappable process, when memory
 *		 is short or the paging rate says the machine is thrashing.
 *	  in	 swap back the process that has waited longest among those
 *		 that are runnable but not resident, and put it on the run
 *		 queue once its memory is back.
 *
 *	What is deliberately absent is the page-stealing scanner (vm_page.c's
 *	pageout, with its clock hand and active/inactive lists).  This port
 *	pages on demand instead: a fault takes a frame, and if there is none
 *	pmap_evictsome() finds one.  Both designs end up with the same
 *	invariant -- a process's resident pages are a working set, not all of
 *	it -- and the daemon above is what keeps the free pool from reaching
 *	the point where demand eviction is the only recourse.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "vm.h"			/* includes vmmeter.h, which has no guard
				   and must be included exactly once */

/*
 * The paging tunables live in vmsystm.h as tentative definitions, so the
 * objects that include it define them.  Declared extern here for the same
 * reason kern_synch.c's setpri() can read desfree: one definition, many
 * readers, which is what a tunable is.
 */
extern int	freemem, avefree, avefree30;
extern int	maxpgio, maxslp, lotsfree, minfree, desfree;
extern int	fastscan, slowscan, desscan;
extern int	lbolt;		/* awoken once a second by schedcpu() */
extern int	splhigh(), splx();	/* the dequeue below is one step */

/*
 *	Upstream's deficit: memory promised to a process that has just been
 *	swapped in, which must not be promised again on the next pass or
 *	swap-out and swap-in become a ping-pong at a thousand pages a bounce.
 *	vmmeter() drains it, as upstream's does -- see the note there.
 */
static int	deficit;

/*
 *	Whether the pageout daemon exists.  OFF, and the reason is a
 *	measurement rather than taste.
 *
 *	The daemon is written and correct in shape: it sleeps on lbolt and runs
 *	the clock every second when the pool is below lotsfree, which is what
 *	4.3BSD's proc[2] does and what this kernel lacked -- reclaim had one
 *	trigger, an idle scheduler.
 *
 *	Turning it on made things WORSE, and not marginally.  mempress -- the
 *	existing, passing pressure test -- went from 23 seconds to over 90 and
 *	failed with the whole 4064-page swap area full, while the deficit test
 *	it was meant to fix did not improve at all.  The machine was already
 *	churning at its reclaim ceiling; giving the clock another caller did
 *	not reduce the churn, it added a second hand on the same lever.
 *
 *	IT NO LONGER PANICS, AND IT IS STILL OFF -- and that is now a
 *	measurement across four configurations, not a hunch.
 *
 *	The panic was in the RUN QUEUES, not the paging code, and fixing it
 *	was worth the chase:
 *
 *	  - schedtest() called rqinit() after init and this daemon were
 *	    queued; it orphans them while whichqs still claims the queues are
 *	    occupied.  Measured: "rqinit: DISCARD q 12 head 320720
 *	    (whichqs 1000)".
 *	  - rqinit() cleared the sentinels without clearing whichqs.
 *	  - remrq() took its queue index from p_rlink, a sentinel only for
 *	    the head, while schedcpu() requeues non-heads.
 *
 *	With those in, whole-process swapout works: a process can be
 *	dequeued, slept on in synchronous swap I/O, and requeued.
 *
 *	AND IT STILL COSTS THE PRESSURE TESTS THEIR MARGIN, in every
 *	configuration tried:
 *
 *	  clock only, lotsfree, 32 pages/sec	swap fills, children killed
 *	  clock only, desfree, 8 pages/sec	swap fills, children killed
 *	  + peek (never clears PM_A)		swap fills, children killed
 *	  + swapper(), damped deadwood test	mempress and mempress2 both
 *						stop finishing
 *	  + swapper(), "free < minfree"		same
 *
 *	The reason is now measured rather than argued.  mempress2's census at
 *	capacity:
 *
 *		usable 13520   uniq 13483   free 0   gap 37   window 2048
 *
 *	The usable pool is 13520 frames (the other 2048 are the addressing
 *	window, 32-40MB, which the identity map needs for a slot's page
 *	table), the workload's demand fits inside it plus swap, and 92% of
 *	resident pages have PM_A set.  A reclaim hand that prefers cold pages
 *	has nothing to take; a driver that forces the issue churns hot pages
 *	and its I/O is what fills swap.
 *
 *	So the policy is correct and cannot be shown to help here -- and the
 *	REASON is a property of this port's swap, not of the policy.
 *
 *	swap() in vm_swp.c ends in biowait(bp).  Every swap write blocks its
 *	caller until the disk is done.  In 4.3BSD the daemon pays because a
 *	pageout SCHEDULES the write and returns, so the machine keeps running
 *	while the I/O drains, and the frame frees when it completes.  Here
 *	there is no "while": whoever runs the clock eats the whole wait.
 *
 *	A pre-emptive reclaim hand therefore cannot overlap with anything, and
 *	any page it takes that is still wanted is a loss twice over -- a
 *	synchronous write and a fault to read it back.  The port's own
 *	vminit() comment says the same thing about the scan rate: the deficit
 *	integral "needs a page rate this port's synchronous swap does not
 *	produce".
 *
 *	AND THE ALTERNATIVE -- a "deadwood" workload, processes that allocate
 *	and then sleep past maxslp, so that swapping them out frees frames
 *	nobody is about to touch -- DOES NOT RESCUE IT EITHER, and that is
 *	worth writing down because it was the last thing tried on paper.
 *
 *	swapout() calls pmap_swapoutslot(), which loops the process's entries
 *	and calls swap() for each one -- and swap() ends in biowait().  So
 *	moving a 1000-page process out is a thousand SEQUENTIAL SYNCHRONOUS
 *	writes in a single kernel context.  The machine is stalled for the
 *	whole of it, and it is stalled whether or not those pages were about
 *	to be used.  Demand eviction pays only for the pages actually needed;
 *	whole-process swapout pays for every page the process happens to have.
 *
 *	So there is no workload for which this daemon wins on this port: the
 *	cost is proportional to the resident set, unconditionally, and the
 *	benefit is zero unless the I/O can overlap with execution.
 *
 *	Making this pay is asynchronous swap writeback -- a pageout that
 *	queues buffers and completes them from the disk interrupt.
 *
 *	THAT NOW EXISTS (VMWRAPPLAN.md M5).  swapasync() copies the page and
 *	starts the transfer; the frame comes back to the pool at once and the
 *	drive finishes in its own time.  swapquiesce() makes a fault on an
 *	in-flight page wait for it.  So both halves of the old argument are
 *	gone: the per-page cost is now "copy 4KB and start a transfer" rather
 *	than "wait for a disk", and the whole-process path in
 *	pmap_swapoutslot() stopped stalling for its resident set.
 *
 *	The daemon is ON, and the two measurements above still shape it:
 *	desfree rather than lotsfree, and an 8-page budget -- a valve, not a
 *	pump -- because a proactive hand that laps faster than the workload
 *	churns is a sweeper with extra steps.  Those were measured with
 *	synchronous swap; with swaps now overlapping, the budget is a
 *	starting point to be re-measured rather than a settled number.
 *
 *	What it must NOT do is reclaim on a machine whose swap is full: the
 *	guard below holds off there, because at that point the machine is
 *	short of memory and the honest outcome is the OOM message.
 */
int	pageoutdaemon = 1;

/*
 *	pageoutticks -- how many times the daemon decided the machine was
 *	short enough to act.
 *
 *	A counter rather than an assumption: "the daemon is enabled" and "the
 *	daemon ran" are different claims, and this session has produced four
 *	boot logs that conflated them.  The boot check prints it.
 */
int	pageoutticks;
extern int	physmem;

/*
 *	avenrun and time come from kernel.h rather than from an `extern'
 *	written here.  The reason is not tidiness: an `extern double
 *	avenrun[3];' in one file and `double avenrun[3];' in another is the
 *	K&R common-symbol model, and under pcc it is invisible whether they
 *	are one object.  Measured while writing loadavtest(): reading
 *	another file's `extern double cexp[3]' returned zeros, which made a
 *	correct kernel fail its own check.  One declaration source for the
 *	load average means loadav() writes the object its readers read.
 */
#include "kernel.h"

extern int	pmap_freecount(), pmap_evictsome(), pmap_swappedcount();
extern		loadav();	/* defined below; vmmeter() calls it */

/*
 * The thresholds, in bytes as upstream writes them.  vminit() converts to
 * pages and applies the "no larger than a fraction of memory" cap, which
 * exists so that a small machine is not permanently below its own
 * high-water marks.
 */
#define	LOTSFREE_B	(512 * 1024)
#define	LOTSFREEFRACT	4
#define	DESFREE_B	(200 * 1024)
#define	DESFREEFRACT	8
#define	MINFREE_B	(64 * 1024)
#define	MINFREEFRACT	2
#define	DISKRPM		60
#define	MAXSLP_D	20

/*
 * vminit -- turn the byte thresholds into page counts for this machine.
 *
 *	4.3BSD's, from vm_page.c, minus the drum and u-area limits that do not
 *	exist here.  LOOPPAGES is the page pool: physmem less the pages the
 *	kernel image itself occupies, which pmap_freecount() reports.
 */
vminit()
{
	register int loop;

	loop = pmap_freecount();
	if (loop <= 0)
		loop = physmem;

	if (lotsfree == 0) {
		lotsfree = LOTSFREE_B / NBPG;
		if (lotsfree > loop / LOTSFREEFRACT)
			lotsfree = loop / LOTSFREEFRACT;
	}
	if (desfree == 0) {
		desfree = DESFREE_B / NBPG;
		if (desfree > loop / DESFREEFRACT)
			desfree = loop / DESFREEFRACT;
	}
	if (minfree == 0) {
		minfree = MINFREE_B / NBPG;
		if (minfree > desfree / MINFREEFRACT)
			minfree = desfree / MINFREEFRACT;
	}
	if (maxpgio == 0)
		maxpgio = (DISKRPM * 2) / 3;
	if (maxslp == 0)
		maxslp = MAXSLP_D;
	/*
	 *	How many pages the clock is allowed to examine per second.
	 *	4.3BSD derives this in vmsched() from how far memory has
	 *	sunk; the shape of that is worth keeping -- scan harder the
	 *	more desperate the machine -- without the deficit integral
	 *	that needs a page rate this port's synchronous swap does not
	 *	produce.
	 */
	/*
	 *	THE SCAN RATE, and a change that was made here and taken out
	 *	again, recorded so it is not re-made.
	 *
	 *	This used to be a flat fastscan = 200, slowscan its half.  I
	 *	raised it to upstream's shape (loop/5 = 1352 here) on the
	 *	theory that a hundred pages a second could not keep up with a
	 *	fault storm behind a large deficit.  TWO measurements say no:
	 *
	 *	  - mempress2, the deficit workload, changed not at all
	 *	    (72025 allocations before, 72180 after).  The budget was
	 *	    not the constraint.
	 *	  - mempress, the EXISTING passing test, went from 23 seconds
	 *	    to over 90 and died: "free 0 swapped 4064 bitmap 4064".
	 *	    At 1352 pages a second the clock can invalidate and evict
	 *	    faster than the workload faults, so it filled the entire
	 *	    swap area with pages that were about to be used again.
	 *
	 *	The original comment said this rate exists because the
	 *	"deficit integral" needs a page rate this port's synchronous
	 *	swap does not produce.  That is correct and it was right the
	 *	first time.
	 */
	if (fastscan == 0)
		fastscan = 200;
	if (fastscan > loop / 5)
		fastscan = loop / 5;
	if (slowscan == 0)
		slowscan = fastscan / 2;
	desscan = slowscan;
}

/*
 * swapper -- one pass of the swapper, or nothing if there is nothing to do.
 *
 *	Called from sched() where 4.3BSD sleeps on runout: nothing is runnable.
 *	Returns 1 if it changed something, so the caller can look at the run
 *	queues again rather than idling immediately.
 */
swapper()
{
	extern int swapout(), swapin(), swappable();
	extern void fpu_kenter();
	extern void fpu_kexit();
	register struct proc *p, *best;
	register int did, pri, bestpri, besttime, desperate, wasrun;


	/*
	 *	`avenrun[0] >= 2.0' below is a double comparison, so this
	 *	function uses the x87 on behalf of process 0 while some other
	 *	process's state may be in the registers.  Bracket it: the swap
	 *	write it may perform sleeps, which is why fpu_kenter() counts
	 *	its depth.
	 */
	fpu_kenter();
	did = 0;

	/*
	 *	READ THE LIVE FREE COUNT, not the once-a-second copy.
	 *
	 *	freemem is assigned in vmmeter(), which runs once a second, so
	 *	between two of its runs it is a stale number -- and every
	 *	decision below is made from it.  Measured on mempress2: the
	 *	machine reached 0 free pages while freemem still held the
	 *	value from the previous second, "desperate" stayed 0, and the
	 *	census printed "desp 0" beside "free 0" in the same line.
	 *
	 *	pmap_freecount() is a return of a counter, so asking it here
	 *	costs nothing, and it is the number this function actually
	 *	needs.  The averages in vmmeter still use vmmeter's snapshot,
	 *	which is what averages are for.
	 */
	{
		extern int pmap_freecount();

		freemem = pmap_freecount();
	}

	/*
	 *	THE CLOCK, first.  4.3BSD's pageout() runs whenever freemem is
	 *	below lotsfree, and that is the condition here too.  It runs
	 *	before the swap policy because it is cheaper and gentler: it
	 *	invalidates pages and only takes the ones that stay untouched,
	 *	where swapping a process out moves its whole address space.
	 *
	 *	Budget is desscan, and it is raised when memory is below
	 *	minfree -- the same "scan harder the worse it gets" shape
	 *	upstream's vmsched() produces.
	 */
	if (freemem < lotsfree) {
		extern int pmap_pagescan();
		register int budget;

		budget = desscan;
		if (freemem < minfree && budget < fastscan)
			budget = fastscan;
		if (budget <= 0)
			budget = 32;
		if (pmap_pagescan(budget))
			did = 1;
	}

	/*
	 * Is the machine desperate for memory?  4.3BSD's test: at least two
	 * runnable processes on average, and the free count below the
	 * desired level on both the 5-second and 30-second averages, and
	 * either the paging rate is over the limit or memory is below the
	 * minimum tolerable.  Two averages because one below desfree for a
	 * moment is normal; both below for a while is a shortage.
	 */
	desperate = 0;
	/*
	 *	4.3BSD's test, with its damping.  avenrun[] is recomputed only
	 *	every five seconds (loadav is called when time.tv_sec % 5 == 0)
	 *	and avefree30 has a thirty-second halflife, so this cannot see
	 *	a shortage that arrives and resolves inside a couple of
	 *	seconds -- which is what a pressure TEST does.
	 *
	 *	A second, undamped trigger sits beside it: being below minfree
	 *	is one allocation from death, and no average should be needed
	 *	to call that desperate.  It is gated on having a run-queue-safe
	 *	swapper, which this now has.
	 */
	/*
	 *	AND NOT on `freemem < minfree' alone, which was tried here and
	 *	reverted: that shortcut bypassed the deadwood test
	 *	(`p_slptime >= maxslp'), so it made a process that is ABOUT TO
	 *	RUN a candidate for swapping out.  Measured on both pressure
	 *	tests: mempress and mempress2 each stopped finishing, because
	 *	their children sleep at a barrier and were swapped out and back
	 *	-- thousands of pages of synchronous I/O for no reclamation.
	 *
	 *	Upstream's damping is not timidity.  A process that has been
	 *	asleep longer than maxslp is deadwood: swapping it out costs
	 *	the same I/O and buys time.  A process that will run next
	 *	millisecond is the opposite, and every average in vmmeter()
	 *	exists to tell those apart.
	 */
	if (avenrun[0] >= 2.0 && avefree < desfree && avefree30 < desfree &&
	    (rate.v_pgin + rate.v_pgout > maxpgio || avefree < minfree))
		desperate = 1;
	/*
	 *	AND A DEFICIT THAT ARRIVES FASTER THAN THE AVERAGES DO.
	 *
	 *	Upstream's test, above, is deliberately damped: two averages
	 *	below desfree is a shortage, one below it for a moment is
	 *	normal.  That is right for a machine drifting into pressure
	 *	over seconds, and useless for one that arrives at free
	 *	memory in a fraction of a second -- which is what a fast
	 *	deficit looks like.  Measured on mempress2: the whole
	 *	workload ran in 0.44 guest seconds, loadav() is only called
	 *	when time.tv_sec % 5 == 0 so avenrun stayed 0, and avefree30
	 *	still held the machine's initial free memory.  desperate was
	 *	never set, no live process was ever a victim, and the machine
	 *	churned to death with "victims 0" printed in its census.
	 *
	 *	So: being below the MINIMUM tolerable free count is desperate
	 *	now, whatever the history says.  That is 16 pages here -- one
	 *	allocation from death -- and a machine in that state has no
	 *	use for a five-second average.
	 */
	/*
	 *	A NOTE ON WHY THERE IS NO "free < minfree => desperate" SHORTCUT
	 *	HERE.  There was, for one revision, to catch a deficit that
	 *	arrives faster than the averages.  It made mempress -- the
	 *	existing passing test -- go from 23 seconds to over 90,
	 *	because "desperate" is what lets the swapper take a SLEEPING
	 *	process, and mempress's fourteen children are asleep waiting
	 *	for their parent.  Each one swapped out is 960 pages of
	 *	synchronous I/O, and each one woken is 960 back.  At a
	 *	one-second period that is a ping-pong, and it costs far more
	 *	than the page-level reclaim it was meant to enable.
	 *
	 *	The clock below has its own trigger (free < lotsfree) and does
	 *	not need to be desperate; process swapout keeps upstream's
	 *	damped test.
	 */

	/*
	 * SWAP OUT.
	 *
	 * A sleeping process past maxslp is deadwood and goes first, whether
	 * or not the machine is desperate -- it is not using its memory and
	 * it is not going to.  When desperate, the longest sleeper goes even
	 * if it has not reached maxslp.
	 *
	 * Only one process per pass.  The swap write is synchronous here, so
	 * a second one would double the time process 0 is unavailable, and
	 * process 0 is the only thing that swaps anything back in.
	 */
	/*
	 *	WHO GOES.
	 *
	 *	The first version of this took only sleeping processes, which
	 *	looks harmless and is not: it found ZERO victims on a machine
	 *	that could not hold its workload, because all fourteen
	 *	processes in that workload were RUNNABLE.  Measured --
	 *	"swapcalls 5 victims 0" -- and the machine then died of churn,
	 *	72180 frame allocations for 14800 pages of demand.
	 *
	 *	4.3BSD's hardswap does not make that mistake: when it is
	 *	desperate it takes a process that is SRUN or SSLEEP, ranking
	 *	by RESIDENT SET SIZE and breaking ties on how long the process
	 *	has been in core.  The largest resident set is the most
	 *	memory returned per swap, and among equals the process that
	 *	has been resident longest is the one least likely to be
	 *	needed next.
	 *
	 *	Without `desperate', only deadwood goes: a sleeping process
	 *	past maxslp with nothing resident.  That is upstream's
	 *	non-desperate rule and it is deliberately conservative --
	 *	swapping a live process out costs a thousand pages of
	 *	I/O and a stall, which is not something to do on a hunch.
	 */
	best = NULL;
	bestpri = 0;
	besttime = 0;
	for (p = allproc; p != NULL; p = p->p_nxt) {
		if (p->p_stat != SSLEEP && p->p_stat != SSTOP &&
		    p->p_stat != SRUN)
			continue;
		if (!swappable(p))
			continue;
		if (p->p_stat == SRUN && !desperate)
			continue;	/* a live process goes only if desperate */
		/*
		 *	A process that is runnable but NOT resident is already
		 *	swapped out and waiting to come back; it is on no run
		 *	queue, so taking it off one -- which is what removing a
		 *	victim does -- would panic.  That is the crash the first
		 *	version of this produced: "panic: remrq, pid 0 () stat 3".
		 */
		if (p->p_stat == SRUN && (p->p_flag & SLOAD) == 0)
			continue;
		/*
		 *	And it must be ON a run queue, which this port states
		 *	precisely: remrq() clears p_link and p_rlink, so
		 *	p_rlink == 0 means "not on a run queue" (see the
		 *	comment there).  A process can be SRUN and not on a
		 *	queue -- one woken while swapped out, one the boot
		 *	self-test has just set up -- and removing it panics
		 *	with "remrq" and a null queue pointer.
		 */
		if (p->p_stat == SRUN && p->p_rlink == 0)
			continue;
		if (p->p_stat != SRUN && p->p_slptime < maxslp && !desperate)
			continue;
		/*
		 *	What we want gone: a large resident set (most memory
		 *	back per swap), and among equals, the process that has
		 *	been resident longest.  Upstream's two-stage search --
		 *	biggest, then oldest -- is done here in one comparison
		 *	because there is no bplist to keep.
		 */
		pri = (int)p->p_rssize;
		if (p->p_stat != SRUN)
			pri += 4096;	/* an idle one is always better */
		if (best == NULL || pri > bestpri ||
		    (pri == bestpri && p->p_time > besttime)) {
			best = p;
			bestpri = pri;
			besttime = p->p_time;
		}
	}
	if (best != NULL) {
		/*
		 * An SRUN process would still be on a run queue, and the
		 * queue scan does not test SLOAD -- so a process is only
		 * ever taken off a queue by being taken off deliberately.
		 * A sleeping one is on none, which is why that case is the
		 * common one.
		 */
		/*
		 *	CLEAR SLOAD BEFORE DEQUEUEING, and that order is the
		 *	whole fix for a panic this cost three boots to find.
		 *
		 *	swapper() runs in process context and SLEEPS -- swapout
		 *	waits on the disk.  schedcpu(), on the clock interrupt,
		 *	re-queues every process that is SRUN and SLOAD:
		 *
		 *		if (p->p_stat == SRUN && (p->p_flag & SLOAD))
		 *			remrq(p); ...; setrq(p);
		 *
		 *	So between remrq(best) here and setrq(best) later, a
		 *	clock tick finds `best` still marked SRUN and still
		 *	marked in-core, and calls remrq() on a process that has
		 *	no queue links.  remrq computes its queue from
		 *	`p->p_rlink', which is zero, so it unlinks through a
		 *	NULL queue pointer and clears a bit from a garbage
		 *	index -- leaving whichqs claiming a queue that is
		 *	empty.  The scheduler then takes `qs[q].ph_link', which
		 *	is the sentinel, and remrq() on it panics with
		 *
		 *		panic: remrq
		 *		  pid 0 () stat 3 pri 0
		 *
		 *	which is a slot with no pid and the sentinel's own state
		 *	-- exactly what was seen, twice, with 21 stages down.
		 *
		 *	Clearing SLOAD first makes schedcpu skip it, which is
		 *	what upstream does: "p->p_flag &= ~SLOAD;" immediately
		 *	before the remrq.  Must be done at splhigh so the two
		 *	are one step rather than two.
		 */
		wasrun = (best->p_stat == SRUN);
		if (wasrun) {
			register int sq = splhigh();

			best->p_flag &= ~SLOAD;
			remrq(best);
			splx(sq);
		}
		if (swapout(best)) {
			cnt.v_swpout++;
			did = 1;
			/*
			 *	Upstream's rule, and the whole reason this is
			 *	not a ping-pong: a process swapped out while
			 *	RUNNABLE gave up its memory so the OTHERS can
			 *	use it.  Charge that memory to the deficit, or
			 *	the very next pass sees free memory above
			 *	lotsfree and swaps the same process straight
			 *	back in -- a thousand pages of I/O each way,
			 *	for ever.
			 */
			if (wasrun)
				deficit += (int)best->p_rssize;
		} else if (wasrun) {
			/*
			 *	Put it back where it was, SLOAD included -- the
			 *	flag was cleared only so schedcpu() would leave
			 *	it alone while it was off the queue, and a
			 *	process that is still in core must still say so
			 *	or the next swap-in pass will think it is out.
			 */
			register int sq = splhigh();

			best->p_flag |= SLOAD;
			setrq(best);
			splx(sq);
		}
	}

	/*
	 * SWAP IN.
	 *
	 * A process that was woken while swapped out is runnable but not
	 * resident: wakeup() sets SRUN and skips setrq() when SLOAD is
	 * clear, so it is sitting in the process table waiting for exactly
	 * this.  The longest sleeper comes back first -- it has been out the
	 * longest -- and only when there is room, which is what lotsfree
	 * means.
	 */
	if (freemem > lotsfree + deficit) {
		best = NULL;
		bestpri = 0;
		for (p = allproc; p != NULL; p = p->p_nxt) {
			if (p->p_stat != SRUN || (p->p_flag & SLOAD))
				continue;
			if (p->p_flag & (SSYS|SLOCK|SWTED|SKEEP))
				continue;
			/*
			 *	And it must really have something on swap.
			 *	4.3BSD skips a process that is already paging
			 *	in (p_poip); the equivalent here is that the
			 *	page table must hold at least one slot.
			 *
			 *	This is not a nicety.  A runnable, resident
			 *	process that is merely not SLOAD would
			 *	otherwise be handed to setrq() while already
			 *	on a run queue, and the queue would be
			 *	corrupted by a duplicate link.
			 */
			if (pmap_swappedcount(p->p_ndx) <= 0)
				continue;
			pri = p->p_slptime;
			if (best == NULL || pri > bestpri) {
				best = p;
				bestpri = pri;
			}
		}
		if (best != NULL && swapin(best)) {
			cnt.v_swpin++;
			setrq(best);
			did = 1;
			/*
			 *	Upstream's deficit: having spent memory to
			 *	bring one process in, do not spend it again on
			 *	the next pass until that has been paid for.
			 *	Without it, swap-out and swap-in become a
			 *	ping-pong at a thousand pages a bounce.
			 */
			deficit += (int)best->p_rssize;
		}
	}
	fpu_kexit();
	return (did);
}

/*
 * pageoutproc -- the pageout daemon, 4.3BSD's proc[2].
 *
 *	WHY IT EXISTS.  Reclaim used to have exactly one trigger: sched(), when
 *	whichqs == 0.  That is upstream's arrangement too, and it works there
 *	for a reason this port lacked -- upstream's clock interrupt also runs
 *	pageout() every second, so a machine under pressure reclaims whether
 *	or not anything is idle.
 *
 *	Here, nothing did.  Measured on mempress2 (fourteen children, 14800
 *	pages of demand against a 13529-page pool): swapper() was called five
 *	times in the whole run, all of them before the machine reached free
 *	memory, and it found zero victims because the only trigger it had was
 *	an idle scheduler.  The machine then churned -- 72180 frame
 *	allocations for 14800 pages -- until the swap area was full and
 *	children were killed.  The kernel already woke &proc[2] in
 *	schedcpu(); no such process had ever been created.
 *
 *	WHY IT IS A PROCESS.  Its work sleeps: swapout() and the clock's swap
 *	write both wait on the disk.  A clock interrupt cannot sleep, and the
 *	fault path must not, so the only context that can do this work is an
 *	ordinary process with its own stack.  kernfork() makes one that begins
 *	in kernel mode -- it is how init is made -- and the scheduler treats
 *	it like any other, which is exactly the point: it gets a turn even
 *	when fourteen other processes are runnable.
 *
 *	WHY lbolt.  It is woken once a second by schedcpu(), which gives this
 *	loop its period without a callout of its own.  One pass a second is
 *	upstream's rate for pageout(), and it is a rate limit as much as a
 *	schedule: a daemon that ran as fast as it could would be the machine
 *	eating its own working set, which is the failure the pageout budget
 *	exists to prevent.
 */
pageoutproc()
{
	extern int pmap_freecount();
	extern swapper();
	extern int pmap_pageout();
	/* swapdev is a dev_t from systm.h, which this file includes. */

	for (;;) {
		/*
		 *	Sleep for a second.  PRIBIO is a positive priority, so
		 *	a signal can wake us; there is nothing to do about one,
		 *	so the loop simply carries on.
		 */
		(void) sleep((caddr_t)&lbolt, PRIBIO);

		/*
		 *	Reclaim only when there is something to reclaim.  Above
		 *	lotsfree the machine is not short and the clock has no
		 *	business walking page tables.
		 */
		/*
		 *	Nothing to do unless there is somewhere to put a page
		 *	AND the tunables have been computed.  The daemon starts
		 *	at the same moment as init, which is before the boot
		 *	self-test enables swap and in some boots before vminit()
		 *	has run; calling the swapper then walks page tables
		 *	that do not exist yet.  Measured: a panic in remrq
		 *	during the scheduler self-test, on a process that had
		 *	never been on a queue.
		 */
		if (swapdev == 0 || lotsfree <= 0)
			continue;
		/*
		 *	DESFREE, not lotsfree, and a small budget -- and that is
		 *	the third measurement rather than a preference.
		 *
		 *	At lotsfree with a 32-page budget the clock ran every
		 *	second through a workload that lasts one and a third:
		 *	it cleared PM_A on its first pass, so its second pass
		 *	saw those pages as cold and invalidated them, and the
		 *	swap area went from a peak of 3271 pages (daemon off)
		 *	to completely full (daemon on) with children killed for
		 *	want of memory.
		 *
		 *	A proactive hand must lap far more slowly than the
		 *	workload churns or it is just a sweeper with extra
		 *	steps.  desfree is where 4.3BSD considers the machine
		 *	short, and 8 pages a second is a valve rather than a
		 *	pump: enough to keep the free list off zero at idle,
		 *	not enough to fight a working set.
		 */
		if (pmap_freecount() >= desfree)
			continue;
		pageoutticks++;
		/*
		 *	AND ONLY IF THERE IS SOMEWHERE TO PUT A PAGE.
		 *
		 *	Reclaiming needs swap space to write into.  On a
		 *	machine whose swap area is already full, running the
		 *	clock does not free anything -- every page it picks
		 *	cannot be swapped out, so it is invalidated and then
		 *	faulted straight back in.  That is pure churn, and it
		 *	was measurable: with the daemon on and swap at
		 *	4064/4064, mempress2 allocated 74228 frames where it
		 *	had needed 72265 without it, and did not finish inside
		 *	its bound.
		 *
		 *	So the daemon holds off when swap is within a page
		 *	table of full.  A machine in that state is not short of
		 *	reclaim policy, it is short of memory, and the honest
		 *	outcome is the one the kernel now reports:
		 *	"pid N: killed -- out of memory".
		 */
		{
			extern int swapused(), nswap;

			/*
			 *	UNITS.  swapused() counts PAGES; nswap counts
			 *	BLOCKS (32512 blocks of the 4064 pages here).
			 *	Comparing them directly -- which the first
			 *	version did -- made this condition never true,
			 *	so the guard was there and did nothing, which
			 *	is the exact class of mistake this goal keeps
			 *	finding: a number that looks like the right
			 *	number.
			 */
			if (swapused() >= nswap / (NBPG / DEV_BSIZE) - 64)
				continue;
		}
		/*
		 *	THE CLOCK, every time -- that is the proactive reclaim
		 *	this daemon exists for, and it is page-level, bounded by
		 *	the pageout budget and therefore cheap.
		 *
		 *	The rest of swapper() -- choosing a whole process to
		 *	move out -- is not cheap: it is a thousand pages of
		 *	synchronous I/O.  It runs only when the machine is
		 *	genuinely desperate, which swapper() decides for itself
		 *	from upstream's damped test.
		 */
		/*
		 *	AND NOTHING ELSE.  swapper() -- choosing a whole
		 *	process to move out -- is deliberately not called
		 *	here, and that is a measurement rather than a
		 *	preference.
		 *
		 *	Every attempt to let this daemon swap a process out
		 *	has ended in "panic: remrq, pid 0 () stat 3": the
		 *	sentinel of an empty run queue taken for a process.
		 *	The victim walk dequeues a process and then sleeps in
		 *	synchronous swap I/O, and this port's run queue has no
		 *	membership predicate that survives that window -- see
		 *	the note on the switch.
		 *
		 *	The clock does not touch run queues at all, needs no
		 *	such predicate, and is the part of the policy this
		 *	goal was actually missing: reclaim every second below
		 *	lotsfree, instead of only when the machine is idle.
		 *	Process swapout keeps its existing path (sched(), when
		 *	nothing is runnable) until the queue can be fixed.
		 */
		if (pmap_pageout(8, 0))	/* peek: do not clear PM_A */
			continue;
		/*
		 *	AND THEN A WHOLE PROCESS, when pages are not enough.
		 *
		 *	The clock above is page-level and cannot help this
		 *	workload: measured on mempress2, "clock 0 blind 4064" --
		 *	92% of resident pages are hot, so a hand that takes only
		 *	cold pages finds nothing, and every frame comes from the
		 *	blind evictor.  Page-level reclaim has no answer for a
		 *	working set that is bigger than the machine.
		 *
		 *	Moving a PROCESS out has: its ~1000 pages free at once
		 *	and it cannot refault them because it is not running.
		 *	That is what 4.3BSD's proc[2] actually drove.
		 *
		 *	The two bugs that made this panic are fixed -- rqinit()
		 *	orphaning queued processes, and remrq() taking its queue
		 *	index from a link that is a sentinel only for the head
		 *	-- and swapper() clears SLOAD before it dequeues, so
		 *	schedcpu() cannot re-queue the process it is moving.
		 */
		(void) swapper();
	}
}

/*
 * The load average, and why it matters here.
 *
 *	avenrun[] was read by schedcpu(), updatepri() and swapper() and
 *	WRITTEN BY NOTHING.  filter() is 2l/(2l+1), so filter(avenrun[0])
 *	was 0 for ever, and three separate policy decisions were therefore
 *	dead:
 *
 *	  schedcpu()  computes a = (int)(scale*(p_cpu&0377)) + p_nice, so
 *		      every process's p_cpu was reset to its nice value
 *		      once a second instead of decaying from what it used.
 *	  updatepri() `while (a && --p_slptime) a = (int)(scale*a);' -- a
 *		      process that burned CPU and then slept came back with
 *		      the priority of one that had never run.
 *	  swapper()   `avenrun[0] >= 2.0' can never be true, so `desperate'
 *		      was never set and the swapper only ever evicted
 *		      deadwood past maxslp.
 *
 *	Upstream computes the load in vmtotal(), once per five seconds, and
 *	the cexp constants below are the ones for five-second sampling --
 *	they are not interchangeable with a one-second interval.  The count
 *	is upstream's: runnable and idle processes, plus processes asleep at
 *	pri <= PZERO, which are waiting for something that is not going to
 *	arrive without the disk and so count as load.
 */
double	cexp[3] = {
	0.9200444146293232,	/* exp(-1/12)  */
	0.9834714538216174,	/* exp(-1/60)  */
	0.9944598480048967,	/* exp(-1/180) */
};

loadav(avg, n)
	register double *avg;
	int n;
{
	/*
	 *	THREE STATEMENTS, not a loop with `avg[i]'.
	 *
	 *	A variable subscript on a double array is miscompiled by this
	 *	compiler: with the loop, `loadav(avg, 10)' from zero produced
	 *	0.0, 0.165 and 0.0 where 0.800, 0.165 and 0.055 are right --
	 *	the middle element correct and its neighbours zero, which is
	 *	what a wrong stride looks like (see CCOMPILER.md's family of
	 *	indexing bugs).  Measured in the kernel's own self-test, which
	 *	printed "loadav: 0 165 0 want 799".
	 *
	 *	Constant subscripts are compiled correctly, and upstream's
	 *	arithmetic is unchanged -- this is the same statement three
	 *	times, which is what the loop was.
	 */
	avg[0] = cexp[0] * avg[0] + n * (1.0 - cexp[0]);
	avg[1] = cexp[1] * avg[1] + n * (1.0 - cexp[1]);
	avg[2] = cexp[2] * avg[2] + n * (1.0 - cexp[2]);
}

/*
 * nrun -- how many processes count as runnable load right now.
 *
 *	Upstream's vmtotal() loop, minus the totals: this machine has no
 *	vmstat(8) reading them and adding dead counters to be in step with a
 *	reader that does not exist is how counters come to lie.
 */
static int
nrun()
{
	register struct proc *p;
	register int n = 0;

	for (p = allproc; p != NULL; p = p->p_nxt) {
		if (p->p_flag & SSYS)
			continue;
		switch (p->p_stat) {
		case SRUN:
		case SIDL:
			n++;
			break;
		case SSLEEP:
			if (p->p_pri <= PZERO)
				n++;
			break;
		}
	}
	return (n);
}

/*
 * vmmeter -- fold this second's counters into their rates.
 *
 *	4.3BSD's, and not about paging policy: it is the accounting vmstat(8)
 *	reads, and the swapper above reads the paging rate it produces.
 */
vmmeter()
{
	register unsigned *cp, *rp, *sp;

	/*
	 *	The free-page count is the pool's own number, not a
	 *	shadow copy: pmap_freecount() is what the allocator would
	 *	actually hand out, so the swapper's thresholds are measured
	 *	against the same quantity a fault is measured against.
	 *
	 *	Two averages of it, 5 seconds and 30, because one bad
	 *	second is not a shortage and thirty are.
	 */
	freemem = pmap_freecount();
	ave(avefree, freemem, 5);
	ave(avefree30, freemem, 30);

	/*
	 *	p_rssize -- how many pages of RAM this process is holding.
	 *
	 *	It was only ever ASSIGNED ZERO (kern_fork.c, vm_proc.c,
	 *	vm_swap.c) and never given a real value, so vm_sched.c's
	 *	"nothing resident, prefer it" victim scan and setpri()'s
	 *	"over its resident limit during a shortage" penalty were both
	 *	dead.
	 *
	 *	The count comes from the pmap, which already keeps it exactly
	 *	(upages[]), rather than being incremented and decremented here
	 *	and there at a dozen fault sites where it can drift.  One
	 *	authoritative number read once a second cannot drift.  It
	 *	INCLUDES shared read-only text, which upstream keeps apart in
	 *	x_rssize -- on this machine a text page is pinned RAM too,
	 *	because nothing swaps text, so the total is the number that
	 *	matters for pressure.
	 */
	{
		extern int pmap_slotpages();
		register struct proc *p;

		for (p = allproc; p != NULL; p = p->p_nxt)
			if (p->p_stat != SZOMB && p->p_stat != SIDL)
				p->p_rssize = pmap_slotpages(p->p_ndx);
	}

	/*
	 *	The load average, on upstream's five-second clock (see cexp
	 *	above: the constants are for five seconds and using them at
	 *	one would make the average five times too fast).
	 */
	if (time.tv_sec % 5 == 0)
		loadav(avenrun, nrun());

	/*
	 *	A fresh second of work for the clock hand.  Its rate is what
	 *	stops a faulting machine from turning into a machine that
	 *	pages out its own working set -- see pmap_newsec().
	 */
	{
		extern void pmap_newsec();

		pmap_newsec();
	}

	/*
	 *	The deficit drains: a tenth of it, or a quarter of a second's
	 *	worth of the paging limit, whichever is larger -- upstream's
	 *	formula, which keeps it from ever being repaid too slowly to
	 *	matter or too fast to bind.
	 */
	{
		register int d = deficit / 10;
		register int floor_ = (maxpgio / 2) / 2;

		if (floor_ < 1)
			floor_ = 1;
		if (d < floor_)
			d = floor_;
		if (d > deficit)
			d = deficit;
		deficit -= d;
	}
	cp = &cnt.v_first; rp = &rate.v_first; sp = &sum.v_first;
	while (cp <= &cnt.v_last) {
		ave(*rp, *cp, 5);
		*sp += *cp;
		*cp = 0;
		rp++, cp++, sp++;
	}
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_sched.c	7.4 (Berkeley) 8/8/87
 */

#include "param.h"
#include "systm.h"
#include "seg.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "vm.h"
#include "cmap.h"
#include "kernel.h"



int	maxslp = MAXSLP;
int	saferss = SAFERSS;

/*
 * The following parameters control operation of the page replacement
 * algorithm.  They are initialized to 0, and then computed at boot time
 * based on the size of the system.  If they are patched non-zero in
 * a loaded vmunix they are left alone and may thus be changed per system
 * using adb on the loaded system.
 */
int	maxpgio = 0;
int	minfree = 0;
int	desfree = 0;
int	lotsfree = 0;
int	slowscan = 0;
int	fastscan = 0;
int	klin = KLIN;
int	klseql = KLSEQL;
int	klsdist = KLSDIST;
int	kltxt = KLTXT;
int	klout = KLOUT;
int	multprog = -1;		/* so we don't count process 2 */

double	avenrun[3];		/* load average, of runnable procs */

/*
 * The main loop of the scheduling (swapping) process.
 *
 * The basic idea is:
 *	see if anyone wants to be swapped in;
 *	swap out processes until there is room;
 *	swap him in;
 *	repeat.
 * If the paging rate is too high, or the average free memory
 * is very low, then we do not consider swapping anyone in,
 * but rather look for someone to swap out.
 *
 * The runout flag is set whenever someone is swapped out.
 * Sched sleeps on it awaiting work.
 *
 * Sched sleeps on runin whenever it cannot find enough
 * core (by swapping out or otherwise) to fit the
 * selected swapped process.  It is awakened when the
 * core situation changes and in any case once per second.
 *
 * sched DOESN'T ACCOUNT FOR PAGE TABLE SIZE IN CALCULATIONS.
 */

#define	swappable(p) \
	(((p)->p_flag&(SSYS|SLOCK|SULOCK|SLOAD|SPAGE|SKEEP|SWEXIT|SPHYSIO))==SLOAD)

/* insure non-zero */
#define	nz(x)	(x != 0 ? x : 1)

#define	NBIG	4
#define	MAXNBIG	10
int	nbig = NBIG;

struct bigp {
	struct	proc *bp_proc;
	int	bp_pri;
	struct	bigp *bp_link;
} bigp[MAXNBIG], bplist;

sched()
{
	register struct proc *rp, *p, *inp;
	int outpri, inpri, rppri;
	int sleeper, desperate, deservin, needs, divisor;
	register struct bigp *bp, *nbp;
	int biggot, gives;

loop:
	wantin = 0;
	deservin = 0;
	sleeper = 0;
	p = 0;
	/*
	 * See if paging system is overloaded; if so swap someone out.
	 * Conditions for hard outswap are:
	 *	if need kernel map (mix it up).
	 * or
	 *	1. if there are at least 2 runnable processes (on the average)
	 * and	2. the paging rate is excessive or memory is now VERY low.
	 * and	3. the short (5-second) and longer (30-second) average
	 *	   memory is less than desirable.
	 */
	if (kmapwnt ||
	    (avenrun[0] >= 2 && imax(avefree, avefree30) < desfree &&
	    (rate.v_pgin + rate.v_pgout > maxpgio || avefree < minfree))) {
		desperate = 1;
		goto hardswap;
	}
	desperate = 0;
	/*
	 * Not desperate for core,
	 * look for someone who deserves to be brought in.
	 */
	outpri = -20000;
	for (rp = allproc; rp != NULL; rp = rp->p_nxt) switch(rp->p_stat) {

	case SRUN:
		if ((rp->p_flag&SLOAD) == 0) {
			rppri = rp->p_time -
			    rp->p_swrss / nz((maxpgio/2) * (klin * CLSIZE)) +
			    rp->p_slptime - (rp->p_nice-NZERO)*8;
			if (rppri > outpri) {
				if (rp->p_poip)
					continue;
				if (rp->p_textp && rp->p_textp->x_poip)
					continue;
				p = rp;
				outpri = rppri;
			}
		}
		continue;

	case SSLEEP:
	case SSTOP:
		if ((freemem < desfree || rp->p_rssize == 0) &&
		    rp->p_slptime > maxslp &&
		    (!rp->p_textp || (rp->p_textp->x_flag&XLOCK)==0) &&
		    swappable(rp)) {
			/*
			 * Kick out deadwood.
			 */
			rp->p_flag &= ~SLOAD;
			(void) swapout(rp, rp->p_dsize, rp->p_ssize);
		}
		continue;
	}

	/*
	 * If something came ready after we checked it,
	 * wantin will be set.  Otherwise,
	 * no one wants in, so nothing to do.
	 */
	if (outpri == -20000) {
		(void) splhigh();
		if (wantin == 0) {
			runout++;
			sleep((caddr_t)&runout, PSWP);
		}
		(void) spl0();
		goto loop;
	}
	/*
	 * Decide how deserving this guy is.  If he is deserving
	 * we will be willing to work harder to bring him in.
	 * Needs is an estimate of how much core he will need.
	 * If he has been out for a while, then we will
	 * bring him in with 1/2 the core he will need, otherwise
	 * we are conservative.
	 */
	deservin = 0;
	divisor = 1;
	if (outpri > maxslp/2) {
		deservin = 1;
		divisor = 2;
	}
	needs = p->p_swrss;
	if (p->p_textp && p->p_textp->x_ccount == 0)
		needs += p->p_textp->x_swrss;
	needs = imin(needs, lotsfree);
	if (freemem - deficit > needs / divisor) {
		deficit += needs;
		if (swapin(p))
			goto loop;
		deficit -= imin(needs, deficit);
	}

hardswap:
	/*
	 * Need resources (kernel map or memory), swap someone out.
	 * Select the nbig largest jobs, then the oldest of these
	 * is ``most likely to get booted.''
	 */
	inp = p;
	sleeper = 0;
	if (nbig > MAXNBIG)
		nbig = MAXNBIG;
	if (nbig < 1)
		nbig = 1;
	biggot = 0;
	bplist.bp_link = 0;
	for (rp = allproc; rp != NULL; rp = rp->p_nxt) {
		if (!swappable(rp))
			continue;
		if (rp == inp)
			continue;
		if (rp->p_textp && rp->p_textp->x_flag&XLOCK)
			continue;
		if (rp->p_slptime > maxslp &&
		    (rp->p_stat==SSLEEP&&rp->p_pri>PZERO||rp->p_stat==SSTOP)) {
			if (sleeper < rp->p_slptime) {
				p = rp;
				sleeper = rp->p_slptime;
			}
		} else if (!sleeper && (rp->p_stat==SRUN||rp->p_stat==SSLEEP)) {
			rppri = rp->p_rssize;
			if (rp->p_textp)
				rppri += rp->p_textp->x_rssize/rp->p_textp->x_ccount;
			if (biggot < nbig)
				nbp = &bigp[biggot++];
			else {
				nbp = bplist.bp_link;
				if (nbp->bp_pri > rppri)
					continue;
				bplist.bp_link = nbp->bp_link;
			}
			for (bp = &bplist; bp->bp_link; bp = bp->bp_link)
				if (rppri < bp->bp_link->bp_pri)
					break;
			nbp->bp_link = bp->bp_link;
			bp->bp_link = nbp;
			nbp->bp_pri = rppri;
			nbp->bp_proc = rp;
		}
	}
	if (!sleeper) {
		p = NULL;
		inpri = -1000;
		for (bp = bplist.bp_link; bp; bp = bp->bp_link) {
			rp = bp->bp_proc;
			rppri = rp->p_time+rp->p_nice-NZERO;
			if (rppri >= inpri) {
				p = rp;
				inpri = rppri;
			}
		}
	}
	/*
	 * If we found a long-time sleeper, or we are desperate and
	 * found anyone to swap out, or if someone deserves to come
	 * in and we didn't find a sleeper, but found someone who
	 * has been in core for a reasonable length of time, then
	 * we kick the poor luser out.
	 */
	if (sleeper || desperate && p || deservin && inpri > maxslp) {
		(void) splhigh();
		p->p_flag &= ~SLOAD;
		if (p->p_stat == SRUN)
			remrq(p);
		(void) spl0();
		if (desperate) {
			/*
			 * Want to give this space to the rest of
			 * the processes in core so give them a chance
			 * by increasing the deficit.
			 */
			gives = p->p_rssize;
			if (p->p_textp)
				gives += p->p_textp->x_rssize / p->p_textp->x_ccount;
			gives = imin(gives, lotsfree);
			deficit += gives;
		} else
			gives = 0;	/* someone else taketh away */
		if (swapout(p, p->p_dsize, p->p_ssize) == 0)
			deficit -= imin(gives, deficit);
		else
			goto loop;
	}
	/*
	 * Want to swap someone in, but can't
	 * so wait on runin.
	 */
	(void) splhigh();
	runin++;
	sleep((caddr_t)&runin, PSWP);
	(void) spl0();
	goto loop;
}

vmmeter()
{
	register unsigned *cp, *rp, *sp;

	deficit -= imin(deficit,
	    imax(deficit / 10, ((klin * CLSIZE) / 2) * maxpgio / 2));
	ave(avefree, freemem, 5);
	ave(avefree30, freemem, 30);
	/* v_pgin is maintained by clock.c */
	cp = &cnt.v_first; rp = &rate.v_first; sp = &sum.v_first;
	while (cp <= &cnt.v_last) {
		ave(*rp, *cp, 5);
		*sp += *cp;
		*cp = 0;
		rp++, cp++, sp++;
	}
	if (time.tv_sec % 5 == 0) {
		vmtotal();
		rate.v_swpin = cnt.v_swpin;
		sum.v_swpin += cnt.v_swpin;
		cnt.v_swpin = 0;
		rate.v_swpout = cnt.v_swpout;
		sum.v_swpout += cnt.v_swpout;
		cnt.v_swpout = 0;
	}
	if (avefree < minfree && runout || proc[0].p_slptime > maxslp/2) {
		runout = 0;
		runin = 0;
		wakeup((caddr_t)&runin);
		wakeup((caddr_t)&runout);
	}
}

/*
 * Schedule rate for paging.
 * Rate is linear interpolation between
 * slowscan with lotsfree and fastscan when out of memory.
 */
schedpaging()
{
	register int vavail;

	nscan = desscan = 0;
	vavail = freemem - deficit;
	if (vavail < 0)
		vavail = 0;
	if (freemem < lotsfree) {
		desscan = (slowscan * vavail + fastscan * (lotsfree - vavail)) /
			nz(lotsfree) / RATETOSCHEDPAGING;
		wakeup((caddr_t)&proc[2]);
	}
	timeout(schedpaging, (caddr_t)0, hz / RATETOSCHEDPAGING);
}

vmtotal()
{
	register struct proc *p;
	register struct text *xp;
	int nrun = 0;

	total.t_vmtxt = 0;
	total.t_avmtxt = 0;
	total.t_rmtxt = 0;
	total.t_armtxt = 0;
	for (xp = text; xp < textNTEXT; xp++)
		if (xp->x_iptr) {
			total.t_vmtxt += xp->x_size;
			total.t_rmtxt += xp->x_rssize;
			for (p = xp->x_caddr; p; p = p->p_xlink)
			switch (p->p_stat) {

			case SSTOP:
			case SSLEEP:
				if (p->p_slptime >= maxslp)
					continue;
				/* fall into... */

			case SRUN:
			case SIDL:
				total.t_avmtxt += xp->x_size;
				total.t_armtxt += xp->x_rssize;
				goto next;
			}
next:
			;
		}
	total.t_vm = 0;
	total.t_avm = 0;
	total.t_rm = 0;
	total.t_arm = 0;
	total.t_rq = 0;
	total.t_dw = 0;
	total.t_pw = 0;
	total.t_sl = 0;
	total.t_sw = 0;
	for (p = allproc; p != NULL; p = p->p_nxt) {
		if (p->p_flag & SSYS)
			continue;
		if (p->p_stat) {
			if (p->p_stat != SZOMB) {
				total.t_vm += p->p_dsize + p->p_ssize;
				total.t_rm += p->p_rssize;
			}
			switch (p->p_stat) {

			case SSLEEP:
			case SSTOP:
				if (p->p_pri <= PZERO && p->p_stat == SSLEEP)
					nrun++;
				if (p->p_flag & SPAGE)
					total.t_pw++;
				else if (p->p_flag & SLOAD) {
					if (p->p_pri <= PZERO)
						total.t_dw++;
					else if (p->p_slptime < maxslp)
						total.t_sl++;
				} else if (p->p_slptime < maxslp)
					total.t_sw++;
				if (p->p_slptime < maxslp)
					goto active;
				break;

			case SRUN:
			case SIDL:
				nrun++;
				if (p->p_flag & SLOAD)
					total.t_rq++;
				else
					total.t_sw++;
active:
				total.t_avm += p->p_dsize + p->p_ssize;
				total.t_arm += p->p_rssize;
				break;
			}
		}
	}
	total.t_vm += total.t_vmtxt;
	total.t_avm += total.t_avmtxt;
	total.t_rm += total.t_rmtxt;
	total.t_arm += total.t_armtxt;
	total.t_free = avefree;
	loadav(avenrun, nrun);
}

/*
 * Constants for averages over 1, 5, and 15 minutes
 * when sampling at 5 second intervals.
 */
double	cexp[3] = {
	0.9200444146293232,	/* exp(-1/12) */
	0.9834714538216174,	/* exp(-1/60) */
	0.9944598480048967,	/* exp(-1/180) */
};

/*
 * Compute a tenex style load average of a quantity on
 * 1, 5 and 15 minute intervals.
 */
loadav(avg, n)
	register double *avg;
	int n;
{
	register int i;

	for (i = 0; i < 3; i++)
		avg[i] = cexp[i] * avg[i] + n * (1.0 - cexp[i]);
}

#endif /* i386 */
