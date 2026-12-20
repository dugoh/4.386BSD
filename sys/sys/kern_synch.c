/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_synch.c	7.6 (Berkeley) 12/11/87
 */

/*
 * kern_synch.c -- sleep, wakeup, the run queues and the scheduler.
 *
 * This is 4.3BSD's file.  sleep(), unsleep(), wakeup(), setrun(), rqinit()
 * and the sleep-queue hashing are its code, kept as close to the original
 * as this machine allows.  What is written fresh here is setrq(), remrq(),
 * setrunnable() and scheduler(): the shipped 4.3BSD tree keeps those with
 * its VM code and they are not in the copy of it this port grew from, so
 * they are written out from the algorithm rather than copied.
 *
 * Four things differ from 4.3BSD, and each is marked where it happens:
 *
 *   - There are no signals yet, so sleep() has no ISSIG() path.  A process
 *     that sleeps wakes for one reason: somebody called wakeup(chan).
 *   - There is no swapping, so a process is always resident (SLOAD) and the
 *     wantin/runout half of setrun() is not here.
 *   - swtch() takes two pcbs instead of working through u.u_procp, so that
 *     a switch can be tested with stacks that belong to no process.
 *   - There is one u area.  swtchto() copies it out to the outgoing
 *     process and in from the incoming one, which is what a machine with no
 *     per-process u-area mapping has to do.  Per-process u areas arrive
 *     with paging; see MISCTODO, "Rules that are easy to break".
 */

/*
 * 4.3BSD's proc.h needs these before it: it embeds a struct itimerval and
 * points at structs resource, text and quota.  The order is machdep.c's,
 * which is the order 4.3BSD's own files use.
 */
/*
 * The VAX's aston() is a macro in machine/pcb.h, and its body is
 * mtpr(ASTLVL, ASTLVL_USER) -- so a VAX build needs ASTLVL, which lives in
 * machine/mtpr.h.  4.3BSD's kern_synch.c includes that header directly; this
 * one has no use for it on i386, where aston() is a function in machdep.c,
 * so the include is kept for the machines whose macro needs it.  Without it
 * setpri() fails with "ASTLVL undefined" and the VAX kernel does not build.
 */
#if defined(vax) || defined(tahoe)
#include <machine/mtpr.h>
#endif

#include "param.h"
#include "time.h"		/* struct timeval, for kernel.h */
#include "kernel.h"		/* hz: schedcpu() and roundrobin() re-arm on it */
#include "buf.h"		/* bclnlist, for schedcpu()'s name-cache wakeup */
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "map.h"
#include "callout.h"
#include "text.h"
#include "quota.h"
#include "vmsystm.h"		/* freemem, desfree -- setpri() reads them */
#include "proc.h"
#include "fs.h"
#include "inode.h"
#include "uio.h"

/*
 * Sleep queues, hashed on the address being slept on.  4.3BSD's sizes and
 * hash, unchanged: 256 queues, and the address shifted because kernel
 * channel addresses are nearly all word-aligned and close together.
 */
#define	SQSIZE	0100			/* must be a power of 2 */
#define	HASH(x)	((((int)(x)) >> 5) & (SQSIZE-1))

struct slpque {
	struct proc	*sq_head;
	struct proc	**sq_tailp;
} slpque[SQSIZE];

/*
 * PPQ is how many priorities share a run queue: 128 priority levels over
 * 32 queues, so four.
 */
#define	PPQ	(128/NQS)

/*
 * curpri is defined in systm.h, as 4.3BSD defines it.  Defining it again
 * here as an int contradicts that header's char and is exactly the kind of
 * quiet divergence a hand-written header set invites.
 */
int	runrun;			/* scheduling hint, per 4.3BSD */

/*
 * The context areas.  pcbtab is where a process's kernel stack pointer is
 * saved by swtch(); usave is where its u area lives while it is not
 * running.  Both are indexed by p_ndx.
 *
 * The pcb is deliberately NOT in the u area, as 4.3BSD has it.  swtch()
 * needs two pcbs to be distinct objects at the moment of the switch, and a
 * u area that is being copied from one process to another cannot hold both
 * ends of that copy.
 */
/*
 * One saved pcb and one saved u area per process slot.
 *
 * These are this port's own furniture: 4.3BSD's scheduler switches between
 * real contexts, while the boot-time scheduler test here runs several
 * processes through one u area, saving and restoring it per switch (see
 * swtchto()).
 *
 * The size is the same formula sys/conf/param.c uses for nproc, written out
 * because a static array needs a constant and nproc is a variable:
 *
 *	#define NPROC (20 + 8 * MAXUSERS)		[sys/conf/param.c]
 *
 * If they ever disagree the arrays would be too small for the process table,
 * so the kernel checks that nproc fits.
 */
#define	NPCB	(20 + 8 * MAXUSERS)
struct pcb	pcbtab[NPCB];
struct user	usave[NPCB];

int	kstack[NPCB][KSTACKSZ];	/* one kernel stack per process; see KSTACKSZ */

static int sigunwind();		/* is there a signal to abandon a sleep for,
				   and a label to abandon it to? */
static int sigwantsintr();	/* does the pending signal mean EINTR, or a
				   restart after the handler runs? */
extern int sigignored();	/* 4.3BSD's default-ignored set (kern_sig.c) */

struct proc	*currentp;	/* the process now running */

/*
 * What setrq() has been asked to queue, for the boot check in machdep.c.
 * Kept rather than probed: the bound is an invariant, and an invariant that
 * is measured once has to be measured again after every scheduler change.
 */
int	pri_lo, pri_hi, pri_n, pri_clamp;

/*
 * setrq -- put a runnable process on its run queue.
 *
 * whichqs is a bit per non-empty queue, so the scheduler can find the
 * highest priority one without scanning all 32.  A queue that was empty
 * gets its bit set, and the head and tail of an empty queue both point at
 * the queue itself, which is 4.3BSD's trick for avoiding a null check on
 * every insert.
 */

setrq(p)
	register struct proc *p;
{

	register struct prochd *q;
	register struct proc *oldhead;
	register int s;
	register int qix;

	s = splhigh();
	if (p->p_stat != SRUN)
		panic("setrq");
	/*
	 * The queue index is computed once, as an integer, and used for both
	 * the pointer and the mask bit.  Deriving it twice -- once as a
	 * pointer difference and once as an index -- is how the two came to
	 * disagree in an earlier version of this file, with the queue going
	 * on one queue and its bit on another.
	 */
	{
		if (pri_n == 0 || p->p_pri < pri_lo)
			pri_lo = p->p_pri;
		if (pri_n == 0 || p->p_pri > pri_hi)
			pri_hi = p->p_pri;
		pri_n++;
	}
	qix = p->p_pri / PPQ;
	/*
	 * A priority outside the table would index past qs[] and corrupt
	 * whatever is there -- quietly, since it is still writable memory.
	 * 4.3BSD trusts the value; this does not, yet.
	 */
	if (qix < 0 || qix >= NQS) {
		pri_clamp++;
		printf("setrq: pri %d out of range, clamped\n", p->p_pri);
		/*
		 * Clamp toward the end the value ran off, not always to the
		 * bottom.  A priority below zero is a *higher* priority than
		 * any the table holds, so it belongs on queue 0; sending it
		 * to the last queue would make the most urgent process the
		 * least likely to run.  Neither happens with the priorities
		 * this kernel defines -- all of param.h's are positive --
		 * but a clamp that inverts its input is worse than no clamp,
		 * because it turns a wrong number into a wrong decision.
		 */
		qix = (qix < 0) ? 0 : NQS - 1;
	}
	/*
	 * Append to the *tail* of the queue, which is what the sentinel
	 * arrangement is for: q->ph_link is the first entry and q->ph_rlink
	 * the last, so "p->p_link = q" marks p as the new last and
	 * "q->ph_rlink->p_link = p" links it after the old one.
	 *
	 * This used to insert at the head.  Under head insertion a queue is
	 * a stack, and userret() -- which does setrq(self) immediately before
	 * swtch() -- would always pick itself back up, so no waiting process
	 * ever ran.  That is exactly how the shell starved its own child
	 * after fork: the child sat on the queue and was never chosen.
	 *
	 * 4.3BSD's queues are FIFO for this reason.
	 */
	/*
	 * A running process is never on a queue, and a sleeping one is on
	 * none either: only a wakeup puts it back.  So p_rlink must be zero
	 * on entry.  If it is not, the process is already linked, and
	 * linking it a second time splices one list into another -- the
	 * symptom is a process appearing on two queues and the scheduler
	 * picking the same process it is already running.
	 *
	 * Reported rather than silently fixed, because a double queue means
	 * something upstream of here broke the invariant and that is worth
	 * knowing about.
	 */
	if (p->p_rlink) {
		static int dqn;

		if (dqn < 4) {
			dqn++;
			printf("setrq: %d already queued (pri %d)\n",
			    p->p_pid, p->p_pri);
		}
		splx(s);
		return;
	}
	q = &qs[qix];
	oldhead = q->ph_link;
	p->p_link = (struct proc *)q;
	p->p_rlink = q->ph_rlink;
	q->ph_rlink->p_link = p;
	q->ph_rlink = p;
	if (oldhead == (struct proc *)q)
		whichqs = whichqs | (1 << qix);
	splx(s);
}

/*
 * remrq -- take a process off its run queue.  Doubly linked, so the
 * neighbours are all it touches.
 */
remrq(p)
	register struct proc *p;
{
	register struct prochd *q;
	register int s;
	register int qix;

	s = splhigh();
	if (p->p_stat != SRUN) {
		/*
		 *	Name the process being removed.  panic() prints
		 *	u.u_procp -- whichever process happens to be running --
		 *	which is how "panic: remrq, pid 0 () stat 3" sent a
		 *	whole afternoon after the wrong process.
		 */
		printf("remrq: pid %d stat %d pri %d link %x rlink %x flag %x\n",
		    p->p_pid, p->p_stat, p->p_pri, p->p_link, p->p_rlink,
		    p->p_flag);
		panic("remrq");
	}
	/*
	 *	THE QUEUE IS p_pri / PPQ, the same expression setrq() used to
	 *	put the process there.  Deriving it from p_rlink instead --
	 *	which this did -- is correct only when p is the HEAD of its
	 *	queue, because p_rlink of a head is the sentinel and p_rlink
	 *	of any other element is the PREVIOUS PROCESS.  It worked
	 *	when the only caller removed heads (sched() always does);
	 *	schedcpu() requeues whatever process changed priority class,
	 *	head or not, and for a non-head element qix became a pointer
	 *	difference between a process and the queue table: nonsense,
	 *	and "whichqs & ~(1 << nonsense)" is undefined behaviour.
	 *
	 *	Taking the index from the priority makes the two agree by
	 *	construction, which is the invariant the comment in setrq
	 *	already states.
	 */
	qix = p->p_pri / PPQ;
	if (qix < 0 || qix >= NQS)
		qix = (qix < 0) ? 0 : NQS - 1;
	q = &qs[qix];
	p->p_link->p_rlink = p->p_rlink;
	p->p_rlink->p_link = p->p_link;
	/*
	 * Both neighbour writes above are enough to maintain the sentinel,
	 * which is why 4.3BSD writes only these two: q is a struct prochd
	 * whose ph_link/ph_rlink sit at the same offsets as a process's
	 * p_link/p_rlink, so unlinking the head sets q->ph_link and
	 * unlinking the tail sets q->ph_rlink without being told.
	 *
	 * This used to assign q->ph_link unconditionally, which is right
	 * only when the entry being removed *is* the head -- with a FIFO
	 * queue it is usually not.
	 *
	 * Clearing the bit when the queue empties is what stops the
	 * scheduler walking into the sentinel.
	 */
	if (q->ph_link == (struct proc *)q)
		whichqs = whichqs & ~(1 << qix);
	/*
	 * Clear the links as well, so that "p_rlink == 0" really does mean
	 * "not on a run queue" -- which sleep(), wakeup() and setrq() all
	 * rely on.  4.3BSD leaves them stale here and simply overwrites them
	 * in setrq(), which is why upstream needs no such invariant; this
	 * port checks it, and a stale link made schedcpu()'s
	 *
	 *	remrq(p); p->p_pri = p->p_usrpri; setrq(p);
	 *
	 * look exactly like a process being queued twice.  It is not: remrq
	 * took it off, and setrq put it back on a different queue.
	 */
	p->p_link = 0;
	p->p_rlink = 0;
	splx(s);
}

/*
 * rqinit -- every run queue starts empty and pointing at itself.
 */
rqinit()
{
	register int i;

	for (i = 0; i < NQS; i++)
		qs[i].ph_link = qs[i].ph_rlink = (struct proc *)&qs[i];
	/*
	 *	CLEAR THE BITMAP TOO, because the two are one data structure.
	 *
	 *	whichqs is a bit per non-empty queue, and resetting the
	 *	sentinels makes every queue empty.  Leaving whichqs alone --
	 *	which is what 4.3BSD does, and what this did until it
	 *	panicked -- lets the scheduler take qs[q].ph_link for a queue
	 *	whose bit is set and find the sentinel, which is
	 *	"panic: remrq, pid 0 () stat 3".  Measured on the boot where
	 *	the pageout daemon made a queued process survive into this
	 *	call.
	 *
	 *	Upstream gets away with not clearing it because it calls
	 *	rqinit() exactly once, from main(), before anything is
	 *	queued.  A function that resets half a data structure is a
	 *	trap for the next caller, and this one has had a second
	 *	caller.
	 */
	whichqs = 0;
}

/*
 * setrun -- make a process runnable.  4.3BSD's, without the swapped-out
 * half: every process here is resident.
 */
setrun(p)
	register struct proc *p;
{
	register int s;

	s = splhigh();
	switch (p->p_stat) {

	case 0:
	case SWAIT:
	case SRUN:
	case SZOMB:
	default:
		panic("setrun");

	case SSTOP:
	case SSLEEP:
		unsleep(p);		/* e.g. when sending signals */
		break;

	case SIDL:
		break;
	}
	p->p_stat = SRUN;
	if (p->p_flag & SLOAD)
		setrq(p);
	splx(s);
	if (p->p_pri < curpri)
		runrun++;
}

/*
 * setrunnable -- the name 4.3BSD's wakeup() reaches for.
 */
setrunnable(p)
	register struct proc *p;
{

	p->p_wchan = 0;
	if (p->p_stat == SSLEEP)
		setrun(p);
}

/*
 * unsleep -- take a process out of the sleep queue it is in, without
 * making it runnable.  wakeup() and setrun() both need it.
 */
unsleep(p)
	register struct proc *p;
{
	register struct slpque *qp;
	register struct proc **hp;
	int s;

	s = splhigh();
	if (p->p_wchan) {
		hp = &(qp = &slpque[HASH(p->p_wchan)])->sq_head;
		while (*hp != p)
			hp = &(*hp)->p_link;
		*hp = p->p_link;
		if (qp->sq_tailp == &p->p_link)
			qp->sq_tailp = hp;
		p->p_wchan = 0;
	}
	splx(s);
}

/*
 * Give up the processor till a wakeup occurs on chan, at which time the
 * process enters the scheduling queue at priority pri.
 *
 * 4.3BSD's sleep(), minus the signal path: there are no signals, so
 * pri > PZERO has no second meaning here and every sleep runs to wakeup.
 * The panic conditions are kept because they are cheap and they catch a
 * caller that has already given up the run queue twice -- which is exactly
 * the mistake a new scheduler is likely to make.
 */
static	int	sigpending();
extern	int	ffs();
extern	longjmp();

/*
 * sleep -- BOTH HALVES.
 *
 *	sleep() puts a process on a wait channel and switches away.  This machine
 *	switches explicitly with swtchto(&proc[0]) and restores p_stat itself,
 *	because it has one u area and no per-process mapping; the VAX calls
 *	swtch() and the scheduler picks.  The queueing, the priority, the chan
 *	hashing and the wakeup contract are shared.
 */
#if defined(i386)

sleep(chan, pri)
	caddr_t chan;
	int pri;
{
	register struct proc *rp;
	register struct slpque *qp;
	register int s;

	rp = u.u_procp;
	s = splhigh();
	/*
	 *	Three conditions, three messages.
	 *
	 *	A single "panic: sleep" says a caller was wrong without saying
	 *	which way, and the three point at different callers: a NULL
	 *	channel is a walk that went nowhere, a process that is not
	 *	SRUN is a sleep from inside a sleep, and a non-zero p_rlink is
	 *	a process still on a run queue -- the shape of the remrq()
	 *	stale-link bug, where a reaped or requeued process kept its
	 *	links.
	 *
	 *	Cheap at run time (three tests on a path that is about to
	 *	block anyway) and worth it: the next panic names its cause.
	 */
	/*
	 *	Three conditions, three messages.
	 *
	 *	A single "panic: sleep" says a caller was wrong without saying
	 *	which way, and the three point at different callers: a NULL
	 *	channel is a walk that went nowhere, a process that is not
	 *	SRUN is a sleep from inside a sleep, and a non-zero p_rlink is
	 *	a process still on a run queue -- the shape of the remrq()
	 *	stale-link bug, where a requeued process kept its links.
	 *
	 *	Cheap, and it earned its keep the first time it fired: the
	 *	message named getblk, which is how the buffer-cache fault now
	 *	recorded in MISCTODO was found.
	 */
	if (chan == 0) {
		printf("sleep: NULL channel, pri %d, pid %d\n",
		    pri, rp->p_pid);
		panic("sleep: NULL channel");
	}
	if (rp->p_stat != SRUN) {
		printf("sleep: p_stat %d, wanted SRUN, pid %d\n",
		    rp->p_stat, rp->p_pid);
		panic("sleep: process not running");
	}
	if (rp->p_rlink) {
		printf("sleep: p_rlink set, pid %d, chan %x\n",
		    rp->p_pid, (int)chan);
		panic("sleep: still on a run queue");
	}
	/*
	 *	A COLD START DOES NOT SLEEP.  4.3BSD's own block, and it is
	 *	here for exactly the reason it is there: main()'s boot work
	 *	runs as process 0, before init exists and before the scheduler
	 *	has anything to run, and it reaches the disk -- sector 0
	 *	through the buffer cache, a page through the swap area.  A
	 *	sleep() at that point has nothing to switch to: swtchto()
	 *	hands the processor to process 0, which is the caller, and
	 *	returns at once, leaving the process marked SSLEEP while it is
	 *	still running here.  The next sleep() then panics "process not
	 *	running", and a wakeup() would requeue a process that was
	 *	never descheduled.
	 *
	 *	4.3BSD returns instead of sleeping and does NOT panic below --
	 *	"in case this is the idle process and already asleep" -- so
	 *	the checks it makes (chan != 0, p_stat == SRUN) are skipped
	 *	while cold.  The caller re-tests its own condition, which
	 *	every boot-path sleeper does: biowait() on B_DONE, getblk() on
	 *	B_WANTED.  Interrupts are enabled because what is being waited
	 *	for is a device interrupt; 4.3BSD uses splnet() here to keep
	 *	the network out of a dying kernel, and this port has no
	 *	network reason to be coy, so it is spl0().
	 *
	 *	This was invisible while the disk was polled: wdstrategy()
	 *	completed the transfer before returning, so biowait() found
	 *	B_DONE already set and never called sleep() at all.  Making
	 *	the disk interrupt-driven is what reached it.
	 */
	if (cold || panicstr) {
		(void) spl0();
		splx(s);
		return;
	}
	rp->p_wchan = chan;
	rp->p_slptime = 0;
	rp->p_pri = pri;
	/*
	 * No remrq() here, and that is not an omission: a process that is
	 * running was taken off its run queue by the scheduler, which is
	 * what p_rlink == 0 above proves.  4.3BSD's sleep() does not touch
	 * the run queues either.
	 */
	rp->p_stat = SSLEEP;

	qp = &slpque[HASH(chan)];
	if (qp->sq_head == 0)
		qp->sq_head = rp;
	else
		*qp->sq_tailp = rp;
	*(qp->sq_tailp = &rp->p_link) = 0;

	/*
	 * An interruptible sleep has to be abandonable, and that is what
	 * 4.3BSD's `if (pri > PZERO)' block does:
	 *
	 *	swtch();
	 *	if (ISSIG(rp))
	 *		goto psig;	... longjmp(&u.u_qsave)
	 *
	 * without which a process blocked in read(2) never notices a signal:
	 * it is woken, finds nothing to read, and sleeps again, so the system
	 * call never returns and the return-to-user path -- which is the only
	 * place a handler is entered -- is never reached.
	 *
	 * Measured, and the reason this exists: ping(8) blocks in recvfrom()
	 * waiting for a reply, having armed alarm(1) for the next packet.  The
	 * alarm fired (a probe in realitexpire() printed `RTX pid 28'), the
	 * process was woken, and the handler never ran -- so ping sent exactly
	 * one packet however many were asked for.  The same shape is why a
	 * blocking tty read cannot be interrupted by ^C.
	 *
	 * `pri > PZERO' is 4.3BSD's own test: a sleep at PZERO or below is
	 * uninterruptible, and the low PRIBIO waits rely on that.
	 *
	 * The signal is *not* consumed here.  issig() in 4.3BSD takes the bit
	 * out of p_sig and leaves the number in p_cursig for psig(); this
	 * port delivers no handler anywhere but sendsig(), which reads p_sig,
	 * so consuming it here would lose the signal entirely.  p_cursig is
	 * set anyway, because rwuio() uses it to decide between EINTR and a
	 * restart, and the bit is left for sendsig() to find.
	 */
	if (pri > PZERO && sigunwind(rp)) {
		/*
		 * Whichever signal woke us, the program decided in advance
		 * what it means: abandon the call, or let the handler run
		 * and restart it.  sigwantsintr() is that decision.
		 */
		if (!sigwantsintr(rp))
			u.u_eosys = RESTARTSYS;
		if (rp->p_wchan)
			unsleep(rp);
		rp->p_stat = SRUN;
		splx(s);
		goto psig;
	}

	/*
	 *	This is a VOLUNTARY context switch, and it is the only one in
	 *	the machine that is: trap.c charges ru_nivcsw where the
	 *	scheduler takes the processor away from a process that did not
	 *	ask for it.  The distinction is the whole point of having two
	 *	fields -- a program that spins for two seconds accrues none of
	 *	this one, however many times it is preempted.
	 *
	 *	4.3BSD increments at each swtch() in sleep(), of which it has
	 *	two (the PZERO loop and the plain case); this port has the one
	 *	switch below, so there is one place to charge.
	 *
	 *	It was never charged here, so getrusage(2) reported 0 for a
	 *	process that had done nothing but sleep.  cpuwait asserts both
	 *	halves now: the parent's count rises across a wait3, and the
	 *	child that only spins still reports 0.
	 */
	u.u_ru.ru_nvcsw++;

	/*
	 *	SPL0 BEFORE SWITCHING, as 4.3BSD's sleep() does -- `spl0();
	 *	swtch();'.  The waiter is inside splbio(), and biowait() holds
	 *	it across its whole loop, so a context that never actually
	 *	switches would test B_DONE over and over with interrupts OFF.
	 *	When the disk completes from IRQ 14 that is a deadlock: the
	 *	interrupt that sets B_DONE can never be delivered, biowait()
	 *	never returns, and the machine stops with no panic.  Measured
	 *	exactly that -- mempress dying in swapper() with interrupts
	 *	disabled and the buffer never completed.
	 *
	 *	The level is restored by splx(s) below, so a caller's splbio()
	 *	is still honoured on return; this only opens the window in
	 *	which the wakeup can arrive.
	 */
	(void) spl0();
	swtchto(&proc[0]);

	/*
	 *	RUNNING AGAIN, SO NOT ASLEEP.
	 *
	 *	This is the invariant sleep() itself checks on entry -- p_stat
	 *	must be SRUN -- and it has to be restored here because the
	 *	switch back does not always set it.  When process 0 is the
	 *	caller (the scheduler, or the boot path before init exists),
	 *	swtchto(&proc[0]) returns at once without switching, so the
	 *	SSLEEP this function just set would stay set while the process
	 *	kept running here; the next sleep() then panics "process not
	 *	running".  Measured: swapper(), documented as the one context
	 *	that may sleep in biowait(), panicked on its SECOND page
	 *	write after the first one had already put it to "sleep".
	 *
	 *	4.3BSD gets the same guarantee from setrun(), which wakeup()
	 *	calls before the sleeper is scheduled, so a process that has
	 *	returned from its switch is SRUN there too.
	 */
	rp->p_stat = SRUN;

	/*
	 * Woken: if by a signal rather than by the thing we waited for,
	 * abandon the system call.  unsleep() is needed because psignal()
	 * wakes a sleeper with setrun() and does not take it off the sleep
	 * queue, so p_wchan is still set and a later wakeup() would find a
	 * process that is not asleep.
	 */
	if (pri > PZERO && sigunwind(rp)) {
		/*
		 * Whichever signal woke us, the program decided in advance
		 * what it means: abandon the call, or let the handler run
		 * and restart it.  sigwantsintr() is that decision.
		 */
		if (!sigwantsintr(rp))
			u.u_eosys = RESTARTSYS;
		if (rp->p_wchan)
			unsleep(rp);
		rp->p_stat = SRUN;
		splx(s);
		goto psig;
	}
	splx(s);
	return;

psig:
	/*
	 * Abandon the system call in progress.  u_qsave is the label the
	 * read/write/select paths set before they sleep (sys_generic.c's
	 * rwuio(), and 4.3BSD's for the same reason), so the jump lands where
	 * the syscall can return EINTR or be restarted.  This is 4.3BSD's own
	 * `longjmp(&u.u_qsave)' at the end of sleep().
	 *
	 * **But only if that label is still ours.**  u_qsave is a single slot
	 * per process, and syscall_dispatch() arms it for the whole system
	 * call while every inner setjmp(&u.u_qsave) -- copen, rwuio, connect,
	 * three in sys_inode.c, the ioctl path -- overwrites it and leaves it
	 * pointing at a frame that no longer exists once that function
	 * returns.  Jumping into such a frame resumes inside a dead C function
	 * with whatever values its stack has since been given: measured here
	 * as `pc f000ff53', `pc 3f', a file slot with f_count 0 and f_data 0
	 * handed to closef(), a NULL inode given to ilock(), and a kernel
	 * panic.
	 *
	 * So the label is checked before it is used.  A label is the process's
	 * own if the stack pointer it saved (val[4]: the kernel's setjmp in
	 * locore.s stores ebx/esi/edi/ebp/esp/pc, which is NOT the order
	 * libc's setjmp.s uses -- that one stores the return address first
	 * and esp in val[2].  Two setjmps with two layouts; u_qsave is armed
	 * by the kernel's, so this reads the kernel's layout) lies inside
	 * this process's kernel
	 * stack, which is kstack[p_ndx] and nothing else -- swtchto() points
	 * the CPU at exactly that stack on every switch in.
	 *
	 * If the label is not ours the sleep simply returns.  That is a
	 * defined outcome rather than a jump into rubble: the system call
	 * carries on as though the sleep ended normally, and the signal is
	 * still pending in p_sig, so sendsig() acts on it at userret() on the
	 * way back to user mode -- which is where a handler is entered anyway.
	 * The alternative, panicking, loses the machine to report a bug in the
	 * kernel's own bookkeeping.
	 */
	{
		register int sp = u.u_qsave.val[4];
		register int lo = (int)&kstack[rp->p_ndx][0];
		register int hi = (int)&kstack[rp->p_ndx][KSTACKSZ];

		if (sp >= lo && sp <= hi) {
			longjmp(&u.u_qsave);
			/*NOTREACHED*/
		}
		/*
		 * Not usable.  Say so only when the label is actually
		 * stale -- a label that was never armed at all is all
		 * zeros, which is the ordinary case for a process that
		 * slept before it ever made a system call, and complaining
		 * about that would put a line on the console at every boot.
		 */
		if (u.u_qsave.val[4] != 0)
			printf("sleep: stale u_qsave, returning (esp %x kstack %x..%x pid %d)\n",
			    sp, lo, hi, rp->p_pid);
	}
	curpri = rp->p_usrpri;
	return;
}
#else /* vax, tahoe -- 4.3BSD's sleep, verbatim */

sleep(chan, pri)
	caddr_t chan;
	int pri;
{
	register struct proc *rp;
	register struct slpque *qp;
	register s;
	extern int cold;

	rp = u.u_procp;
	s = splhigh();
	if (cold || panicstr) {
		/*
		 * After a panic, or during autoconfiguration,
		 * just give interrupts a chance, then just return;
		 * don't run any other procs or panic below,
		 * in case this is the idle process and already asleep.
		 * The splnet should be spl0 if the network was being used
		 * by the filesystem, but for now avoid network interrupts
		 * that might cause another panic.
		 */
		(void) splnet();
		splx(s);
		return;
	}
	if (chan==0 || rp->p_stat != SRUN || rp->p_rlink)
		panic("sleep");
	rp->p_wchan = chan;
	rp->p_slptime = 0;
	rp->p_pri = pri;
	qp = &slpque[HASH(chan)];
	if (qp->sq_head == 0)
		qp->sq_head = rp;
	else
		*qp->sq_tailp = rp;
	*(qp->sq_tailp = &rp->p_link) = 0;
	if (pri > PZERO) {
		/*
		 * If we stop in issig(), wakeup may already have happened
		 * when we return (rp->p_wchan will then be 0).
		 */
		if (ISSIG(rp)) {
			if (rp->p_wchan)
				unsleep(rp);
			rp->p_stat = SRUN;
			(void) spl0();
			goto psig;
		}
		if (rp->p_wchan == 0)
			goto out;
		rp->p_stat = SSLEEP;
		(void) spl0();
		u.u_ru.ru_nvcsw++;
		swtch();
		if (ISSIG(rp))
			goto psig;
	} else {
		rp->p_stat = SSLEEP;
		(void) spl0();
		u.u_ru.ru_nvcsw++;
		swtch();
	}
	curpri = rp->p_usrpri;
out:
	splx(s);
	return;

	/*
	 * If priority was low (>PZERO) and
	 * there has been a signal, execute non-local goto through
	 * u.u_qsave, aborting the system call in progress (see trap.c)
	 */
psig:
	longjmp(&u.u_qsave);
	/*NOTREACHED*/
}
#endif /* i386 */


/*
 * sigpending -- is there a signal that this process must act on?
 *
 *	The test half of 4.3BSD's issig(), without the parts that need a
 *	traced process (this port has no ptrace) and without the effect of
 *	taking the signal: 4.3BSD's issig() clears the bit and leaves the
 *	number in p_cursig for psig() to act on, but here the handler is
 *	entered from sendsig() on the way back to user mode, and sendsig()
 *	reads p_sig.  So the bit stays, p_cursig is set for rwuio()'s
 *	EINTR-or-restart decision, and the signal is delivered normally.
 *
 *	sigmask is the set blocked *while* a handler runs and p_sigignore the
 *	set discarded; either way those are not ours to act on.
 */
static int
sigpending(rp)
	register struct proc *rp;
{
	register int bits;

	bits = rp->p_sig & ~(rp->p_sigignore | rp->p_sigmask);
	/*
	 * A signal whose action is the default and whose default is to be
	 * ignored does not interrupt a system call.  That is 4.3BSD's rule,
	 * stated in issig() as
	 *
	 *	case SIGCONT: case SIGCHLD: case SIGURG: case SIGIO:
	 *	case SIGWINCH:
	 *		continue;		(meaning: ignore it)
	 *
	 * and it is not a detail.  exit() now sends SIGCHLD to the parent,
	 * and without this the parent's wait() was interrupted by its own
	 * child's exit -- returning EINTR from the one call that exists to
	 * wait for exactly that event.  Measured: the boot check's vfork
	 * test failed at step 18, the wait(), and printed the step number
	 * 0x12 where its verdict belonged.
	 *
	 * sigignored() is the same five signals, and sendsig() already uses
	 * it to decide that a default SIGCHLD is not delivered.
	 */
	while (bits != 0) {
		register int sig = ffs((long)bits);
		register int m = sigmask(sig);

		if ((rp->p_sigcatch & m) == 0 && sigignored(sig)) {
			bits &= ~m;
			continue;
		}
		rp->p_cursig = sig;
		return (1);
	}
	return (0);
}

/*
 * sigunwind -- is there a signal to abandon this sleep for, and somewhere
 * to abandon *to*?
 *
 *	A sleep is abandoned by longjmp'ing to u_qsave, the label
 *	syscall_dispatch() set before it called the system call.  That label
 *	is the only route back to userret(), and userret() is the only place
 *	sendsig() runs -- so a sleep abandoned without a usable label unwinds
 *	to its caller instead, and a caller that sleeps in a loop (wait1(),
 *	ttread()) is interrupted by the same signal over and over and never
 *	gets anywhere.
 *
 *	Measured: init sat in exactly that loop after a ^C, thousands of
 *
 *	    PSIG pid 1 ch 0 pri 30 sig 2 mask 0 cursig 2
 *	    PSIG   sp 0 ks 1d46e8..1d56e8 RET
 *
 *	with its label all zeros -- never armed -- and because the kernel is
 *	not preemptible, init spinning there starved every other process,
 *	which is what made the shell stop responding after the interrupt.
 *
 *	So the label is checked here, before the decision to abandon: no
 *	usable label means this sleep is not at a point a system call can be
 *	unwound from, and the signal waits for the next return to user mode.
 *	It is not lost -- it is still in p_sig.
 */
static int
sigunwind(rp)
	register struct proc *rp;
{
	register int sp, lo, hi;

	if (!sigpending(rp))
		return (0);
	sp = u.u_qsave.val[4];
	lo = (int)&kstack[rp->p_ndx][0];
	hi = (int)&kstack[rp->p_ndx][KSTACKSZ];
	return (sp >= lo && sp <= hi);
}

/*
 * sigwantsintr -- does the pending signal mean "abandon this system call"?
 *
 * This is 4.3BSD's `u.u_sigintr & sigmask(p_cursig)' test from sleep()
 * (kern_synch.c:190), and it is the half of SV_INTERRUPT that was missing
 * here.  sigpending() has already chosen the signal and left its number in
 * p_cursig, so the question is only whether the program asked for that
 * signal to interrupt calls or to let them continue.
 *
 * Both answers have to exist, and the difference is what a program sees:
 *
 *	SV_INTERRUPT set	the call returns -1/EINTR, having transferred
 *				nothing, and the handler runs.
 *	SV_INTERRUPT clear	the handler runs and the call is *restarted*,
 *				which is what a program that did not ask to be
 *				interrupted expects.  4.3BSD restarts by going
 *				back to sleep; here the rewind is to the
 *				int $0x80, because the signal is delivered at
 *				userret() and there is no way back into this
 *				frame from there.
 *
 * Without this, every interruption returned EINTR whatever the handler
 * asked for, so a program could not tell a signal it wanted to stop for
 * from one it wanted to ignore.
 */
static
sigwantsintr(rp)
	register struct proc *rp;
{

	if (rp->p_cursig <= 0 || rp->p_cursig >= NSIG)
		return (0);
	return ((u.u_sigintr & sigmask(rp->p_cursig)) != 0);
}

/*
 * wakeup -- wake everyone sleeping on chan.  4.3BSD's, with the inline
 * expansion of setrun() spelled out, and without the runout half.
 */
wakeup(chan)
	register caddr_t chan;
{
	register struct slpque *qp;
	register struct proc *p, **q;
	int s;

	s = splhigh();
	qp = &slpque[HASH(chan)];
restart:
	for (q = &qp->sq_head; p = *q; ) {
		if (p->p_rlink || (p->p_stat != SSLEEP && p->p_stat != SSTOP))
			panic("wakeup");
		if (p->p_wchan == chan) {
			p->p_wchan = 0;
			*q = p->p_link;
			if (qp->sq_tailp == &p->p_link)
				qp->sq_tailp = q;
			if (p->p_stat == SSLEEP) {
				/*
				 * A process that has slept for more than a
				 * second gets its cpu estimate decayed before
				 * it is made runnable again, or a process that
				 * slept for a long time would come back with
				 * the priority it had when it went to sleep.
				 * 4.3BSD's wakeup() calls this in the same
				 * place, and for the same reason.
				 */
				if (p->p_slptime > 1)
					updatepri(p);
				p->p_stat = SRUN;
				if (p->p_flag & SLOAD)
					setrq(p);
				runrun++;
				goto restart;
			}
		} else
			q = &p->p_link;
	}
	splx(s);
}

/*
 * swtchto -- switch to process p, carrying the u area with it.
 *
 * The u area copy is the part 4.3BSD does not have to do: it maps a
 * process's u area at a fixed kernel address, so switching is only a stack
 * switch.  Without that mapping the current u area is one global object,
 * and it has to be swapped out to the outgoing process and in from the
 * incoming one.  Slow, and correct, which is the right order.
 *
 * Note the ordering: the outgoing context is saved into pcbtab[old] by
 * swtch() AFTER u has already been replaced by p's.  That is safe because
 * nothing between the copy and the switch looks at u, and because the
 * stack pointer swtch() saves came from a register, not from u.
 */
/*
 * swtchto -- this machine's.
 *
 *	the context switch, with one u area to copy in and out and the x87
 *	state to carry.  4.3BSD switches in vax/Locore.c assembly because it
 *	has a per-process u area; this port does it in C because it does not.
 *
 *	Guarded, not rewritten: a VAX build compiles none of it,
 *	exactly as subr_xxx.c leaves its own body out under
 *	!vax && !tahoe.
 */
#if defined(i386)
swtchto(p)
	register struct proc *p;
{
	extern pmap_uload();
	extern void sigstate_out(), sigstate_in();
	register struct proc *old;
	register int s;

	/*
	 *	THE SWITCH IS NOT INTERRUPTIBLE.
	 *
	 *	The caller has already taken p off its run queue, and until
	 *	u.u_procp and p->p_stat say p is the running process a clock
	 *	tick's schedcpu() sees a process that is SRUN, SLOAD, on NO
	 *	queue, and not current -- and requeues it: remrq() over zero
	 *	links (which the identity mapping lets "succeed" as writes to
	 *	physical 0) and setrq() onto a run queue.  The process then
	 *	runs while ALSO queued; when a traced process is next stopped
	 *	(ptracestop -> stop) it is SSTOP on a run queue, and ptrace's
	 *	setrun->setrq reports
	 *
	 *		setrq: N already queued (pri P)
	 *
	 *	which is exactly how that warning was observed under truss.
	 *	swtch() and sched() therefore leave interrupts off across the
	 *	call, and swtchto() restores the state it found on entry when
	 *	this process is next resumed in it (the splx below runs on
	 *	the incoming side of the switch, with this context's token).
	 */
	s = splhigh();
	old = u.u_procp;
	if (old == p) {
		splx(s);
		return;
	}

	/*
	 *	The x87 goes first, while u is still the OUTGOING process's.
	 *	fpu_switchout() saves its live state into u.u_fpsave if it used
	 *	the FPU, so that the copy below carries it to usave[] -- and
	 *	fpu_switchin(), after u has been replaced, arms cr0.TS so the
	 *	incoming process's first x87 instruction traps and reloads its
	 *	own state instead of inheriting this one's.
	 */
	fpu_switchout();

	/*
	 *	The signal-delivery scratch, for the same reason and in the
	 *	same place: it is per-process state that locore.s reads as
	 *	globals, so it is copied into the outgoing u before u is
	 *	replaced and back out of the incoming one after.  See
	 *	sigstate_out() in kern_sig.c for what went wrong without it.
	 */
	sigstate_out();

	usave[old->p_ndx] = u;
	u = usave[p->p_ndx];
	sigstate_in();
	u.u_procp = p;
	currentp = p;

	/*
	 *	THE INCOMING PROCESS IS RUNNING.
	 *
	 *	4.3BSD's dispatch does this when it takes a process off a run
	 *	queue (`q->p_stat = SRUN'), and this port needs it for a reason
	 *	upstream does not have: process 0 is never put back on a queue.
	 *	It sits in sched() for the life of the system and is resumed by
	 *	swtchto(&proc[0]) from sleep() or exit(), which leaves p_stat
	 *	at whatever it was when the scheduler last switched away --
	 *	SSLEEP.  A process that is running is not asleep, and running
	 *	it with a stale SSLEEP breaks the one invariant sleep() checks
	 *	(p_stat == SRUN) the moment the scheduler does I/O.
	 *
	 *	Measured: swapper() -- which sched() calls when nothing is
	 *	runnable, and which is documented as "the only context that may
	 *	sleep in biowait()" -- writes a page and panics
	 *	`sleep: p_stat 1, wanted SRUN, pid 0' as soon as the transfer
	 *	is queued instead of completed inline.  With this assignment
	 *	the scheduler is a running process when it sleeps, which is
	 *	what 4.3BSD's swapper always was.
	 */
	p->p_stat = SRUN;

	/*
	 * The ring-0 stack the CPU will use when this process next traps out
	 * of user mode.  It has to be *this* process's, set before the switch,
	 * because a process that is asleep in the kernel has its context on
	 * that stack and another process's syscall would otherwise overwrite
	 * it.
	 *
	 * That is not hypothetical: with one shared trap stack, a parent
	 * sleeping in wait() was resumed with the child's syscall frames on
	 * top of its own, and returned to an address out of those frames --
	 * an invalid-opcode trap at 0x1e.  Every process gets a stack of its
	 * own because every process may be asleep on it.
	 *
	 * Setting it here rather than at the iret means it is already right
	 * for a process that returns to user mode without going through
	 * userret() -- the forked child, whose first kernel instruction is
	 * forkret.
	 */
	tss_set_esp0((unsigned)&kstack[p->p_ndx][KSTACKSZ]);
	pmap_uload(p->p_ndx);
	fpu_switchin();

	pcbswitch(&pcbtab[old->p_ndx], &pcbtab[p->p_ndx]);
	/*
	 *	Reached when THIS process is switched back to: restore the
	 *	interrupt state it entered swtchto() with.
	 */
	splx(s);
}
#endif /* i386 */


/*
 * usave_new -- a newly primed process has used nothing.
 *
 *	The priming routines below do `usave[ndx] = u', which is a copy of
 *	the PARENT's u area -- and that copy includes u_ru and u_cru.  So a
 *	child inherited its parent's CPU time, its page-fault counts, its
 *	ru_maxrss and the rusage of the parent's own children, and
 *	getrusage(2) reported a child's usage as parent-plus-child.
 *
 *	Upstream clears it in procdup(): bzero(&forkutl.u_ru, sizeof
 *	(struct rusage)).  Measured here: every child of the pressure test
 *	reported ru_maxrss 2048, a whole 8MB window, whether or not it had
 *	ever touched more than 960 pages -- it was reporting the parent's
 *	peak.
 */
void
usave_new(ndx)
	int ndx;
{
	extern bzero();

	bzero((caddr_t)&usave[ndx].u_ru, sizeof (struct rusage));
	bzero((caddr_t)&usave[ndx].u_cru, sizeof (struct rusage));
	/*
	 *	And the resume scratch, for the same reason: a slot the
	 *	scheduler has not used yet holds a previous process's numbers,
	 *	and a copy of some earlier process's pending exec frame would
	 *	be applied to this one's iret.  Nothing can reach it today --
	 *	the flag is set and consumed inside one return path -- but the
	 *	clearing is what makes that a property rather than a hope.
	 */
	usave[ndx].u_execpend = 0;
	usave[ndx].u_execeip = 0;
	usave[ndx].u_execusp = 0;
	usave[ndx].u_execefl = 0;
}

/*
 * psetup -- prime a process's pcb for the boot-time scheduler test.
 *
 *	This machine's, with usave_new() and procsetup(): 4.3BSD primes a child
 *	by copying the parent's call chain, which needs the per-process u area
 *	this port does not have.  Guarded with the rest of the priming code.
 */
#if defined(i386)

psetup(p, entry)
	register struct proc *p;
	int (*entry)();
{
	register int i;

	p->p_ndx = p - proc;
	pcbtab[p->p_ndx] = pcbtab[0];
	usave[p->p_ndx] = u;
	usave[p->p_ndx].u_procp = p;
	usave_new(p->p_ndx);
	/*
	 *	A new process has no handler frame in flight, whatever the
	 *	process it was copied from was doing.  A child forked from
	 *	inside a signal handler would otherwise inherit sig_inflight = 1
	 *	and its first sigreturn would try to restore the parent's
	 *	frame.
	 */
	{
		extern void sigstate_clear();

		sigstate_clear(&usave[p->p_ndx]);
	}

	/*
	 * The primed stack must be fresh, so that a thread that runs off
	 * the end of its entry does not walk into whatever is next in this
	 * array.
	 */
	for (i = 0; i < KSTACKSZ; i++)
		kstack[p->p_ndx][i] = 0;

	procsetup(&pcbtab[p->p_ndx], (int)&kstack[p->p_ndx][KSTACKSZ],
	    entry);
}
#endif /* i386 */


/*
 * kpsetup -- prime a process to start at entry(arg).
 *
 * psetup() primes a stack so that the first switch returns into entry, but
 * an entry point that takes no argument.  With one, the argument has to sit
 * immediately above the return address: after the four saved registers are
 * popped and the ret has taken its address, %esp points at the argument,
 * which is where a function expects its first parameter.
 *
 * So the stack top passed to procsetup() is one word lower than usual and
 * the argument goes in the word above the return slot.
 */
/*
 * kpsetup -- this machine's.
 *
 *	prime a kernel stack to begin at a C function.  4.3BSD has no such
 *	function: its children resume a copied call chain, which needs the
 *	per-process u area this machine does not have.
 *
 *	Guarded, not rewritten: a VAX build compiles none of it,
 *	exactly as subr_xxx.c leaves its own body out under
 *	!vax && !tahoe.
 */
#if defined(i386)
kpsetup(p, entry, arg)
	register struct proc *p;
	int (*entry)();
	int arg;
{
	register int *stop;
	register int i;
	extern pmap_useralloc();

	p->p_ndx = p - proc;
	pcbtab[p->p_ndx] = pcbtab[0];
	usave[p->p_ndx] = u;
	usave[p->p_ndx].u_procp = p;
	usave_new(p->p_ndx);
	/*
	 *	A new process has no handler frame in flight, whatever the
	 *	process it was copied from was doing.  A child forked from
	 *	inside a signal handler would otherwise inherit sig_inflight = 1
	 *	and its first sigreturn would try to restore the parent's
	 *	frame.
	 */
	{
		extern void sigstate_clear();

		sigstate_clear(&usave[p->p_ndx]);
	}

	for (i = 0; i < KSTACKSZ; i++)
		kstack[p->p_ndx][i] = 0;

	pmap_useralloc(p->p_ndx);

	stop = &kstack[p->p_ndx][KSTACKSZ];
	stop[-1] = arg;
	procsetup(&pcbtab[p->p_ndx], (int)(stop - 1), entry);
}
#endif /* i386 */


/*
 * upsetup -- prime a process to *leave the kernel* on its first switch.
 *
 * psetup() and kpsetup() prime a kernel stack to begin at a C function, which
 * is how an internal kernel process (init, the boot test's children) starts.
 * A forked child is different: it has no call chain to begin, because its
 * "call" is the parent's, and returning 1 from a fork() that happened in
 * another process is not something a stack can express here.
 *
 * What a forked child must do is resume the parent's instruction stream with
 * a different return value -- the instruction after the parent's int $0x80,
 * with eax = 0.  That is a user-mode frame, not a kernel call frame, so this
 * primes the pcb for procsetupuser() in locore.s instead.
 *
 * eflags is the parent's with the carry flag cleared: the user side tests
 * carry to tell a failed syscall from a successful one, and the child's fork
 * did not fail.
 */
/*
 * upsetup -- build the u area and pcb for a new user process.
 *
 *	This machine's, and there is no 4.3BSD counterpart with this name: on a
 *	VAX the equivalent work is in vax/machdep.c's own setup, driven from
 *	newproc() and the exec path.  It is guarded rather than rewritten so a
 *	VAX build simply does not compile it, exactly as subr_xxx.c's
 *	`#if !defined(vax) && !defined(tahoe)' leaves its body out.
 */
#if defined(i386)
upsetup(p, eip, eflags, usp)
	register struct proc *p;
	int eip, eflags, usp;
{
	register int i;

	p->p_ndx = p - proc;
	pcbtab[p->p_ndx] = pcbtab[0];
	usave[p->p_ndx] = u;
	usave[p->p_ndx].u_procp = p;
	usave_new(p->p_ndx);
	/*
	 *	A new process has no handler frame in flight, whatever the
	 *	process it was copied from was doing.  A child forked from
	 *	inside a signal handler would otherwise inherit sig_inflight = 1
	 *	and its first sigreturn would try to restore the parent's
	 *	frame.
	 */
	{
		extern void sigstate_clear();

		sigstate_clear(&usave[p->p_ndx]);
	}

	for (i = 0; i < KSTACKSZ; i++)
		kstack[p->p_ndx][i] = 0;

	/*
	 * The parent's callee-saved registers go into the primed stack, in
	 * the slots pcbswitch pops, so the child resumes the parent's code
	 * with the parent's values in them.  eax is zeroed by forkret;
	 * ecx and edx are scratch across a system call by this ABI.
	 */
	procsetupuser(&pcbtab[p->p_ndx], (int)&kstack[p->p_ndx][KSTACKSZ],
	    eip, eflags & ~1, usp,
	    u.u_pcb.pcb_edi, u.u_pcb.pcb_esi, u.u_pcb.pcb_ebx,
	    u.u_pcb.pcb_ebp);
}
#endif /* i386 */


/*
 * idle -- nothing is runnable.
 *
 * hlt stops the processor until an interrupt arrives, and the clock is the
 * interrupt that matters: everything asleep here is asleep on something
 * the clock will eventually wake.  Interrupts must be on, or hlt never
 * returns.
 */
/*
 * idle -- what process 0 does when nothing is runnable.  This machine's.
 *
 *	4.3BSD's swapper is a per-machine sched() in vm_sched.c; this port has
 *	one scheduler and an idle loop beside it, which runs the pageout hand
 *	boundedly and then halts the processor.  Guarded, not rewritten: no VAX
 *	build compiles it, and the VAX's own swapper is Berkeley's.
 */
#if defined(i386)

/*
 * idlehalt -- set while idle() is halted in hlt(), cleared on return.
 *
 *	hardclock() charges a tick with no process to CP_IDLE only when it
 *	can tell that the processor was idle rather than in a system call;
 *	this is how it tells, because noproc on this machine is not set by
 *	the scheduler (there is no VAX swtch() to do it).
 */
int	idlehalt;

idle()
{
	/*
	 *	An idle processor has one useful thing to do besides halt:
	 *	page out.  This is the moment 4.3BSD's proc[2] would have the
	 *	machine to itself, and it is the only context here that is
	 *	GUARANTEED able to sleep -- which the swap write needs, because
	 *	it waits for the transfer.
	 *
	 *	This used to evict eight pages here, taking whatever page it
	 *	found first with no idea whether it was in use; that was
	 *	removed as a stand-in for the pager rather than the pager.
	 *	What replaces it is the real clock hand (pmap_pagescan), which
	 *	invalidates first and only takes pages that stayed untouched.
	 *	pmap_pageout() decides whether to run it at all: nothing
	 *	happens while the pool is above lotsfree.
	 *
	 *	Bounded, because an idle machine may be idle for a long time
	 *	and this should be a share of the processor, not all of it.
	 *	With nothing runnable there is no one to starve.
	 */
	{
		extern int pmap_pageout();

		(void)pmap_pageout(64);
	}
	spl0();
	idlehalt = 1;
	hlt();
	idlehalt = 0;
}
#endif /* i386 */


/*
 * swtch -- give up the processor, and come back when scheduled again.
 *
 * This is the routine 4.3BSD's exit1(), its trap return and its sleep()
 * all call, and its contract is the reason it exists separately from
 * swtchto(): swtch() decides *who runs next*, swtchto() only moves the
 * stack and the u area.  On the VAX swtch() is two dozen instructions in
 * locore.s that pick the best run queue, unlink its head, and switch.
 *
 * The caller must already be on a run queue if it wants to be scheduled
 * again (4.3BSD's exit1() does not -- a dying process is not runnable).
 *
 * When swtch() chooses the calling process itself -- which happens whenever
 * it is the highest-priority runnable one -- swtchto() sees old == p and
 * returns without switching, so no time is lost to a pointless context
 * switch.  That is also what makes "yield" work: setrq(self); swtch() runs
 * whoever is better, and if nobody is, it just returns.
 *
 * runrun is cleared here, as upstream's locore does at the top of swtch:
 * the request that brought us here has been honoured.
 */
/*
 * swtch -- this machine's.
 *
 *	4.3BSD's swtch is vax/Locore.c assembly -- the context switch itself.
 *	This machine has one u area and a C switch, so the work is here.
 *
 *	Guarded, not rewritten: no VAX build compiles it.
 */
#if defined(i386)
swtch()
{
	register struct proc *p;
	register int s;
	register unsigned mask;
	register int q;

	s = splhigh();
	for (;;) {
		if (whichqs == 0) {
			/*
			 * Nothing runnable.  A process calling swtch() with
			 * an empty run queue is either dying or has just
			 * been woken by a race; idle until the clock gives
			 * us something, then look again.
			 */
			splx(s);
			idle();
			s = splhigh();
			continue;
		}
		mask = whichqs;
		q = 0;
		while ((mask & 1) == 0) {
			mask = mask >> 1;
			q++;
		}
		p = qs[q].ph_link;
		remrq(p);
		p->p_link = 0;
		p->p_rlink = 0;
		curpri = p->p_usrpri;
		runrun = 0;
		/*
		 *	Interrupts stay OFF from the remrq to the switch:
		 *	swtchto() must not be entered with a tick able to
		 *	requeue the process already taken off the queue.
		 *	See the note in swtchto().
		 */
		swtchto(p);
		splx(s);
		return;
	}
}
#endif /* i386 */


/*
 * proc0_running -- is process 0 (the scheduler) the current process?
 *
 *	Asked by drivers that must not sleep in process 0's context.  It
 *	lives here rather than in each driver because answering it needs
 *	both `u' and `proc[]' defined, and a driver that includes proc.h
 *	on its own trips over the include-order rule that header's own
 *	comment describes -- measured as "/usr/src/sys/h/namei.h", line 44:
 *	undefined structure, three times, in wd.c.
 */
int
proc0_running()
{

	return (u.u_procp == &proc[0]);
}

/*
 * sched -- 4.3BSD's scheduler.  It does not return.
 *
 * 4.3BSD has this at the foot of main(): process 0 becomes the scheduler and
 * stays here for the life of the system.  There is no "the boot is over,
 * give main() its processor back" path, on the VAX or here -- a kernel with
 * nothing runnable idles, and idling is the correct behaviour, not a failure
 * to return.
 *
 * swtchto() is where each pass ends: it saves this process's context into
 * pcbtab[0] and switches to the one just taken off a run queue.  Process 0
 * is never put back on a queue, so nothing ever switches to it again, and
 * this loop is entered exactly once.
 *
 * spl0() lets interrupts in before a decision is made, so a process woken by
 * the clock during the decision is seen by the next pass.  The lock is taken
 * again only to read and unlink the queue head -- the shortest window that
 * is still correct.
 */
/*
 * sched -- the scheduler loop, on this machine's run queues.
 *
 *	There is a sched() in vm_sched.c too, and that one is 4.3BSD's: it
 *	sleeps on `runout' and runs the swapper.  This machine queues
 *	differently (whichqs and a bitmask, in kern_synch.c), so its loop is
 *	here and 4.3BSD's is compiled instead for a VAX.  Without the guard
 *	both halves define sched() and the link stops with "_sched:
 *	multiply defined" -- measured.
 */
#if defined(i386)
/*
 * sched -- this machine's.
 *
 *	4.3BSD's scheduler is vm_sched.c's sched(), which sleeps on runout and
 *	runs the swapper; that file's second half is in this tree, so the VAX
 *	compiles Berkeley's and not this one.  This machine queues differently
 *	(whichqs and a bitmask) and idles in C.
 *
 *	Guarded, not rewritten: no VAX build compiles it.
 */
#if defined(i386)
sched()
{
	register struct proc *p;
	register int s;
	register unsigned mask;
	register int q;

	extern swapper();
	for (;;) {
		spl0();
		if (whichqs == 0) {
			/*
			 *	Nothing is runnable.  4.3BSD's swapper takes
			 *	this moment -- its sched() sleeps on `runout'
			 *	and swaps in and out while nothing else can
			 *	run.  Same place, same reason: process 0 is
			 *	the only context here that may sleep in
			 *	biowait(), and it is about to idle anyway.
			 *
			 *	If it did something, look at the queues
			 *	again -- a swapped-in process may be
			 *	runnable now.
			 */
			if (swapper())
				continue;
			idle();
			continue;
		}
		s = splhigh();
		if (whichqs == 0) {		/* emptied while we looked */
			splx(s);
			continue;
		}
		mask = whichqs;
		q = 0;
		while ((mask & 1) == 0) {
			mask = mask >> 1;
			q++;
		}
		p = qs[q].ph_link;
		remrq(p);
		/*
		 * Clear the queue links: a running process is on no queue,
		 * and p_rlink == 0 is how sleep() confirms that before it
		 * sleeps.  remrq() cannot do this itself, because the
		 * unlink reads both links.
		 */
		p->p_link = 0;
		p->p_rlink = 0;
		curpri = p->p_usrpri;
		/*
		 *	Interrupts stay off across the switch; see swtchto().
		 *	They are enabled at the top of this loop when process 0
		 *	is resumed here.
		 */
		swtchto(p);
	}
}
#endif /* i386 */

#endif /* i386 */


/*
 * The load-average filter and the CPU-decay constant, from 4.3BSD.  Both are
 * used by schedcpu() (once a second) and updatepri() (on a long sleeper's
 * wakeup); the derivation of the filter is in upstream's comment above
 * ccpu and is worth reading once.
 */
#define	filter(loadav) ((2 * (loadav)) / (2 * (loadav) + 1))

double	ccpu = 0.95122942450071400909;		/* exp(-1/20) */

roundrobin()
{

	runrun++;
	aston();
	timeout(roundrobin, (caddr_t)0, hz / 10);
}

/*
 * schedcpu -- BOTH HALVES.
 *
 *	The arithmetic is the KERNELs and runs on whatever process is current, so
 *	this machine brackets it with fpu_kenter/fpu_kexit to save and reload the
 *	x87 registers; the VAX has no such layer.  Everything else -- the decay
 *	arithmetic, the load average, the per-process scan -- is shared.
 */
#if defined(i386)

schedcpu()
{
	extern void fpu_kenter();
	extern void fpu_kexit();
	register double ccpu1;
	register struct proc *p;
	register int s, a;
	float scale;

	/*
	 *	The arithmetic below is the KERNEL's, not the current
	 *	process's, and it runs once a second on whatever process
	 *	happens to be current.  Bracket it so that process's x87
	 *	registers are saved first and reloaded afterwards: without the
	 *	bracket every tick silently overwrote the live FPU state of a
	 *	process that happened to be computing in floating point.
	 *	Measured by fpuhold(1), which lost a register every run.
	 */
	fpu_kenter();
	ccpu1 = (1.0 - ccpu) / (double)hz;
	scale = filter(avenrun[0]);

	wakeup((caddr_t)&lbolt);
	for (p = allproc; p != NULL; p = p->p_nxt) {
		if (p->p_time != 127)
			p->p_time++;
		if (p->p_stat==SSLEEP || p->p_stat==SSTOP)
			if (p->p_slptime != 127)
				p->p_slptime++;
		/*
		 * If the process has slept the entire second,
		 * stop recalculating its priority until it wakes up.
		 */
		if (p->p_slptime > 1) {
			p->p_pctcpu *= ccpu;
			continue;
		}
		/*
		 * p_pctcpu is only for ps.
		 */
		p->p_pctcpu = ccpu * p->p_pctcpu + ccpu1 * p->p_cpticks;
		p->p_cpticks = 0;
		a = (int) (scale * (p->p_cpu & 0377)) + p->p_nice;
		if (a < 0)
			a = 0;
		if (a > 255)
			a = 255;
		p->p_cpu = a;
		(void) setpri(p);
		s = splhigh();	/* prevent state changes */
		if (p->p_pri >= PUSER) {
			/* PPQ is defined once, at the top of this file */
			if ((p != u.u_procp || noproc) &&
			    p->p_stat == SRUN &&
			    (p->p_flag & SLOAD) &&
			    (p->p_pri / PPQ) != (p->p_usrpri / PPQ)) {
				remrq(p);
				p->p_pri = p->p_usrpri;
				setrq(p);
			} else
				p->p_pri = p->p_usrpri;
		}
		splx(s);
	}
	vmmeter();
	if (runin!=0) {
		runin = 0;
		wakeup((caddr_t)&runin);
	}
	if (bclnlist != NULL)
		wakeup((caddr_t)&proc[2]);
	timeout(schedcpu, (caddr_t)0, hz);
	fpu_kexit();
}
#else /* vax, tahoe -- 4.3BSD's schedcpu, verbatim */

schedcpu()
{
	register double ccpu1 = (1.0 - ccpu) / (double)hz;
	register struct proc *p;
	register int s, a;
	float scale = filter(avenrun[0]);

	wakeup((caddr_t)&lbolt);
	for (p = allproc; p != NULL; p = p->p_nxt) {
		if (p->p_time != 127)
			p->p_time++;
		if (p->p_stat==SSLEEP || p->p_stat==SSTOP)
			if (p->p_slptime != 127)
				p->p_slptime++;
		/*
		 * If the process has slept the entire second,
		 * stop recalculating its priority until it wakes up.
		 */
		if (p->p_slptime > 1) {
			p->p_pctcpu *= ccpu;
			continue;
		}
		/*
		 * p_pctcpu is only for ps.
		 */
		p->p_pctcpu = ccpu * p->p_pctcpu + ccpu1 * p->p_cpticks;
		p->p_cpticks = 0;
		a = (int) (scale * (p->p_cpu & 0377)) + p->p_nice;
		if (a < 0)
			a = 0;
		if (a > 255)
			a = 255;
		p->p_cpu = a;
		(void) setpri(p);
		s = splhigh();	/* prevent state changes */
		if (p->p_pri >= PUSER) {
#define	PPQ	(128 / NQS)
			if ((p != u.u_procp || noproc) &&
			    p->p_stat == SRUN &&
			    (p->p_flag & SLOAD) &&
			    (p->p_pri / PPQ) != (p->p_usrpri / PPQ)) {
				remrq(p);
				p->p_pri = p->p_usrpri;
				setrq(p);
			} else
				p->p_pri = p->p_usrpri;
		}
		splx(s);
	}
	vmmeter();
	if (runin!=0) {
		runin = 0;
		wakeup((caddr_t)&runin);
	}
	if (bclnlist != NULL)
		wakeup((caddr_t)&proc[2]);
	timeout(schedcpu, (caddr_t)0, hz);
}
#endif /* i386 */


/*
 * updatepri -- BOTH HALVES.
 *
 *	The decay arithmetic is the KERNELs: filter(avenrun[0]) and the loop are
 *	x87 work done on a waking process behalf, so this machine brackets them
 *	with fpu_kenter/fpu_kexit.  Everything else -- the sleep-time decay, the
 *	clamp to 255, the setpri() call -- is shared.
 */
#if defined(i386)

updatepri(p)
	register struct proc *p;
{
	extern void fpu_kenter();
	extern void fpu_kexit();
	register int a;
	float scale;

	/*
	 *	filter(avenrun[0]) and the decay loop are the kernel's own
	 *	x87 work, run on a waking process's behalf -- bracket it, for
	 *	the same reason schedcpu() is bracketed.
	 */
	fpu_kenter();
	a = p->p_cpu & 0377;
	scale = filter(avenrun[0]);

	p->p_slptime--;		/* the first time was done in schedcpu */
	while (a && --p->p_slptime)
		a = (int) (scale * a) /* + p->p_nice */;
	p->p_slptime = 0;
	if (a < 0)
		a = 0;
	if (a > 255)
		a = 255;
	p->p_cpu = a;
	(void) setpri(p);
	fpu_kexit();
}
#else /* vax, tahoe -- 4.3BSD's updatepri, verbatim */

updatepri(p)
	register struct proc *p;
{
	register int a = p->p_cpu & 0377;
	float scale = filter(avenrun[0]);

	p->p_slptime--;		/* the first time was done in schedcpu */
	while (a && --p->p_slptime)
		a = (int) (scale * a) /* + p->p_nice */;
	p->p_slptime = 0;
	if (a < 0)
		a = 0;
	if (a > 255)
		a = 255;
	p->p_cpu = a;
	(void) setpri(p);
}
#endif /* i386 */


/*
 *	setpri -- recompute a process's user priority from its cpu use and
 *	its nice value.
 *
 *	4.3BSD sys/sys/kern_synch.c, setpri(), verbatim.  getrusage() and
 *	setpriority() both call it.
 */
setpri(pp)
	register struct proc *pp;
{
	register int p;

	p = (pp->p_cpu & 0377)/4;
	p += PUSER + 2 * pp->p_nice;
	if (pp->p_rssize > pp->p_maxrss && freemem < desfree)
		p += 2*4;	/* effectively, nice(4) */
	if (p > 127)
		p = 127;
	if (p < curpri) {
		runrun++;
		aston();
	}
	pp->p_usrpri = p;
	return (p);
}
