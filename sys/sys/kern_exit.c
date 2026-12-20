/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_exit.c	7.4 (Berkeley) 8/7/87
 */

/*
 * kern_exit.c -- exit, wait, and the process table's lifetime rules.
 *
 * 4.3BSD's file, at the part this kernel can reach.  What is here is the
 * process-table half: a process becomes a zombie, its parent is woken, its
 * children are reparented, and wait() reaps it and frees the slot.
 *
 * What is not here, and each for a stated reason:
 *
 *   - vrelvm(), the file descriptor teardown, ilock/iput of the current
 *     directory, accounting, and the rusage accumulation.  They need VM, a
 *     file table and an inode cache, and this kernel has none of the three.
 *   - signals, so there is no SIGCHLD to post when a child dies.
 *
 * The part that is here is the part with the subtle rules: which list a
 * process is on when it dies, who is told, and what happens to its
 * children.  Getting those wrong is how a kernel leaks process slots, and
 * it is invisible until the table fills.
 */

/*
 * The VAX half of wait() below needs R0, R1 and PS from machine/reg.h, and
 * PSL_ALLCC from machine/psl.h -- exactly the two includes 4.3BSD's own
 * kern_exit.c opens with.  This machine reads the same test off the trap
 * frame in u.u_pcb, so it needs neither, and the includes were dropped; they
 * come back for the machines whose half uses them.
 */
#if defined(vax) || defined(tahoe)
#include <machine/reg.h>
#include <machine/psl.h>
#endif

#include "param.h"
#include "systm.h"
#include "dir.h"		/* NULL */
#include "user.h"
#include "errno.h"		/* ECHILD */
#include "signal.h"		/* SIGCHLD, SIGHUP, SIGCONT */
#include "text.h"
#include "quota.h"
/*
 * multprog, which the VAX half of exit() decrements.  It lives in
 * h/vmsystm.h, and 4.3BSD reaches it through vm.h -- which is the include
 * this port's kern_exit.c did not need, because its own half never touched
 * the multiprogramming degree.
 */
#include "vm.h"
/*
 * kernel.h declares realitexpire(), which the VAX half of exit() cancels
 * with untimeout() when the process had a real-time timer running.  It is
 * one of 4.3BSD's own includes; this port's half never cancels a timer, so
 * the include went with the code.
 */
#include "kernel.h"


#include "malloc.h"		/* MALLOC, for the zombie rusage */
#include "inode.h"		/* i_count, for the cdir release */
#include "file.h"		/* struct file, for the descriptor close */
#include "proc.h"
#include "wait.h"		/* WSTOPPED, WNOHANG, WUNTRACED */
#include "../machine/psl.h"	/* PSL_ALLCC, the wait3 sentinel */

extern	psignal();		/* SIGCHLD to the parent, hangup to orphans */
extern	spgrp();		/* take an orphan out of the tty's group */

/*
 * rexit -- the exit system call.
 *
 * 4.3BSD's, verbatim.  The interesting part is the status encoding: exit(2)
 * passes a value in the low byte only, and it is shifted up by eight so that
 * the byte lands where wait(2) reports it -- the same place the shell reads
 * it.  Truncating to 0377 first is not decoration: a program that calls
 * exit(256) exits with status 0, and one that calls exit(-1) exits 255.
 */
rexit()
{
	register struct a {
		int	rval;
	} *uap;

	uap = (struct a *)u.u_ap;
	exit((uap->rval & 0377) << 8);
}

/*
 * exit -- terminate the current process.
 *
 * The order matters and is 4.3BSD's: become a zombie, then deal with the
 * children, then the parent, then give up the processor.  A process that
 * reparented its children *after* switching away would still be running
 * them for a moment, and a process that woke its parent after becoming a
 * zombie but before fixing its children would let the parent see an
 * inconsistent tree.
 */
/*
 * exit -- BOTH HALVES.
 *
 *	exit() tears a process down.  On a VAX swtch() gets the next process from
 *	u.u_procp and the dead one is swapped out; this port switches explicitly
 *	with swtchto(&proc[0]) and hands the slot back, because there is one u
 *	area and no per-process mapping.  The rest -- closing files, freeing the
 *	text, reparenting children, the zombie state -- is shared.
 */
#if defined(i386)

exit(rv)
	int rv;
{
	register struct proc *p, *q, *nq;
	register int i;

	p = u.u_procp;
	p->p_flag |= SWEXIT;
	p->p_xstat = rv;

	/*
	 * A real-time interval timer must be cancelled before the process goes
	 * away, and 4.3BSD does exactly this here (kern_exit.c:67,
	 * `untimeout(realitexpire, (caddr_t)p)').
	 *
	 * Without it the timer outlives the process.  When it expires,
	 * realitexpire() runs with a pointer to a proc slot that has been
	 * freed and may already belong to somebody else, and calls
	 * psignal((struct proc *)that, SIGALRM) -- so an unrelated process
	 * gets a signal it never asked for, or worse, gets one written into
	 * fields it is using.
	 *
	 * Found by ping(8), which is the first program here to leave an alarm
	 * pending at exit: catcher() re-arms with alarm(waittime) just before
	 * finish() runs, so every successful ping exits with a timer in
	 * flight.  Measured before this line existed --
	 *
	 *	# ping 10.0.2.2 56 1
	 *	PING 10.0.2.2: 56 data bytes
	 *	64 bytes from 10.0.2.2: icmp_seq=0. time=30. ms
	 *	1 packets transmitted, 1 packets received, 0% packet loss
	 *	# echo T2
	 *	page fault at pc 2001bf4
	 *	address a02d56c, pid 29 (sh) killed
	 *
	 * -- the ping itself worked perfectly and the *shell* died a second
	 * later, which is the timer firing on the wrong process.
	 *
	 * The signal state is reset as upstream resets it, in the same place
	 * and for the same reason: a slot that is reused must not inherit
	 * pending signals or handlers from the process that last held it.
	 */
	{
		/*
		 * Both declared here rather than by including kernel.h: that
		 * header carries the boot-time globals as *definitions*, not
		 * just declarations, so including it from a second file would
		 * give the kernel two of each.  These two are all this needs.
		 */
		extern untimeout();
		extern realitexpire();

		untimeout(realitexpire, (caddr_t)p);
		p->p_sigignore = ~0;
		for (i = 0; i < NSIG; i++)
			u.u_signal[i] = SIG_IGN;
	}

	/*
	 * The rusage has to be saved *now*, while this process's u area is
	 * still current: swtchto() below replaces it with another's, and
	 * after that u.u_ru belongs to whoever runs next.  4.3BSD mallocs the
	 * block here and wait1() frees it, which is where the parent reads
	 * it.  This is upstream's statement, unchanged.
	 */
	MALLOC(p->p_ru, struct rusage *, sizeof (struct rusage),
		M_ZOMBIE, M_WAITOK);

	/*
	 * A vfork child is holding its parent's address space, and the
	 * parent is asleep waiting for it.  4.3BSD's handshake, and the
	 * order matters in both directions:
	 *
	 *	child:	clear SVFORK, wake the parent, then wait for SVFDONE
	 *	parent: see SVFORK clear, take the address space back, set
	 *		SVFDONE, wake the child
	 *
	 * The child must not finish dying before the parent has reclaimed
	 * the address space, which is what the second wait is for; the
	 * parent must not reclaim it before the child has stopped using it,
	 * which is what the first wakeup orders.
	 */
	if (p->p_flag & SVFORK) {
		p->p_flag &= ~SVFORK;
		wakeup((caddr_t)p);
		while ((p->p_flag & SVFDONE) == 0)
			sleep((caddr_t)p, PZERO - 1);
		p->p_flag &= ~SVFDONE;
	}

	/*
	 * RELEASE THE ADDRESS SPACE NOW, as upstream's exit1() does
	 * (kern_exit.c:74: "Release virtual memory.  If we resulted from a
	 * vfork(), instead give the resources back to the parent.").
	 *
	 *	This port used to leave it to the reaper: vrelvm() ran in
	 *	wait1(), on the theory that "the slot keeps its window until
	 *	it is about to be reused".  That is wrong in a way that
	 *	matters exactly when memory is short.  A dead process holds
	 *	its frames AND its swap slots until its parent calls wait(),
	 *	and a parent may be a long time -- or, under pressure, may
	 *	never get there because it is itself being killed.
	 *
	 *	Measured on mempress2: the machine reached "swap 4064 of
	 *	4064" and then killed children one after another, and each
	 *	killed child pinned its 1000 pages of swap until the parent
	 *	reaped it after the fill phase.  Six children died that way
	 *	and none of them gave a single slot back in time.  Upstream
	 *	does not have this problem because a zombie in 4.3BSD has no
	 *	address space at all.
	 *
	 *	p, not u.u_procp: they are the same here, but vrelvm's whole
	 *	contract is that the process being released is passed
	 *	explicitly (see its header -- the earlier version that
	 *	defaulted freed the wrong process's window).
	 *
	 *	The reaper's call is guarded rather than removed, so that a
	 *	path which still reaches wait1() with a live window -- the
	 *	boot self-test's, say -- keeps working.
	 */
	{
		extern vrelvm();

		vrelvm(p);
	}

	/*
	 * The cumulative figures are added at the very end, after the
	 * children have been reparented, because 4.3BSD accumulates
	 * u.u_cru (this process's *children's* usage) into its own rusage
	 * as part of dying.
	 */

	/*
	 * Children go to init, as 4.3BSD does (kern_exit.c:146).
	 *
	 *	The full handoff: link them into init's child list, retarget
	 *	p_pptr/p_ppid, kill a traced child (its tracer is gone, so its
	 *	existence means someone is screwing up), hang up and continue a
	 *	stopped one, and take it out of the terminal's process group
	 *	with spgrp() so a tty signal for the old session cannot reach
	 *	it.  Without the last of those a background job left in the
	 *	foreground group takes SIGINT for a console it no longer uses.
	 *
	 *	This was tried once before and reverted, and the reason it
	 *	failed is worth keeping: the machine then ran SINGLE-USER init
	 *	as its console shell, and while single() does reap whatever
	 *	wait() returns, the check that caught it was the boot self-test
	 *	-- where /etc/init is a test program that never calls wait() at
	 *	all, so an orphan reparented to it stayed a zombie for ever
	 *	and its slot never came back.  Now init is proper 4.3BSD init:
	 *	ttys says `on', so it runs multiple(), which sits in wait()
	 *	and reaps every child it is given, including orphans.  The
	 *	login is gated, so that is a measured claim rather than a
	 *	hopeful one.
	 */
	if (p->p_cptr)		/* only need this if any child is S_ZOMB */
		wakeup((caddr_t)&proc[1]);
	for (q = p->p_cptr; q != 0; q = nq) {
		nq = q->p_osptr;
		if (nq != 0)
			nq->p_ysptr = 0;
		if (proc[1].p_cptr != 0)
			proc[1].p_cptr->p_ysptr = q;
		q->p_osptr = proc[1].p_cptr;
		q->p_ysptr = 0;
		proc[1].p_cptr = q;

		q->p_pptr = &proc[1];
		q->p_ppid = proc[1].p_pid;

		/*
		 * Traced processes are killed since their existence means
		 * someone is screwing up.  Stopped processes are sent a
		 * hangup and a continue.  This is designed to be ``safe''
		 * for setuid processes since they must be willing to
		 * tolerate hangups anyways.
		 */
		if (q->p_flag & STRC) {
			q->p_flag &= ~STRC;
			psignal(q, SIGKILL);
		} else if (q->p_stat == SSTOP) {
			psignal(q, SIGHUP);
			psignal(q, SIGCONT);
		}
		/*
		 * Protect this process from future tty signals, clear
		 * TSTP/TTIN/TTOU if pending.
		 */
		(void) spgrp(q);
	}
	p->p_cptr = 0;

	/*
	 * Close the process's open files.
	 *
	 * 4.3BSD does this in this exact place -- after the parent has been
	 * told, before the current directory is released -- and the port had
	 * left it out.  Every process that exited therefore leaked one
	 * reference for every file it had open, and a *file* reference means
	 * an inode with i_count raised, which nothing ever lowered.
	 *
	 * That is invisible until a file system is unmounted.  iflush()
	 * returns EBUSY if any inode on the device is still held, so
	 * "umount: Device busy" appeared the moment anything ran a script
	 * from the new disk: sh holds the script open while it reads it, the
	 * shell exits, and the script's inode keeps a reference forever.  The
	 * probe named it -- ino 961, mode 0100755, cnt=1 -- and ino 961 was
	 * the MAKEDEV script itself.
	 *
	 * The loop is the release's, verbatim, including u_pofile.
	 */
	for (i = 0; i <= u.u_lastfile; i++) {
		struct file *f;

		f = u.u_ofile[i];
		if (f) {
			u.u_ofile[i] = NULL;
			u.u_pofile[i] = 0;
			closef(f);
		}
	}

	/*
	 * Release the current directory.  The count was raised when this
	 * process was forked, so this is the matching decrement -- see the
	 * note in kernfork().  Order matters: the inode is still needed by
	 * the parent, so it must not be released before the process is off
	 * the lists that name it.
	 */
	ilock(u.u_cdir);
	iput(u.u_cdir);
	if (u.u_rdir) {
		ilock(u.u_rdir);
		iput(u.u_rdir);
	}

	/*
	 * And become a zombie: off allproc, onto zombproc.  4.3BSD does
	 * both, and both are load-bearing.  Off allproc because the process
	 * has no address space and nothing should visit it as a live
	 * process; onto zombproc because wait() and newproc()'s pid scan
	 * look for dead processes there rather than walking the table.
	 */
	if (*p->p_prev = p->p_nxt)		/* off allproc */
		p->p_nxt->p_prev = p->p_prev;
	if (p->p_nxt = zombproc)		/* onto zombproc */
		p->p_nxt->p_prev = &p->p_nxt;
	p->p_prev = &zombproc;
	zombproc = p;

	/*
	 * Out of the pid hash, as 4.3BSD does here rather than at reap: the
	 * pid is free the moment the process is dead, and a zombie is found
	 * through its parent's p_cptr, not through pfind().  Leaving it in
	 * would let a stale hash entry shadow a later process that took the
	 * same pid.
	 */
	{
		register int hn, hx;

		hn = PIDHASH(p->p_pid);
		hx = p - proc;
		if (pidhash[hn] == hx)
			pidhash[hn] = p->p_idhash;
		else {
			for (hn = pidhash[hn]; hn != 0;
			    hn = proc[hn].p_idhash)
				if (proc[hn].p_idhash == hx) {
					proc[hn].p_idhash = p->p_idhash;
					goto unhooked;
				}
			panic("exit: not in pidhash");
		}
	}
unhooked:
	p->p_stat = SZOMB;
	p->p_flag &= ~SLOAD;
	p->p_wchan = 0;
	p->p_sig = 0;

	/*
	 * Tell the parent -- by signal, and by wakeup.
	 *
	 *	SIGCHLD is what 4.3BSD sends here (kern_exit.c:180), and it is
	 *	the whole point of the signal: `wait' does not have to be
	 *	sitting in a sleep to learn that a child died.  A program that
	 *	installs a SIGCHLD handler and goes on with its work is the
	 *	normal shape for a server, and with no signal it never hears
	 *	anything until it happens to call wait().
	 *
	 *	The wakeup stays and is not redundant: it releases a parent
	 *	that is *already* in wait1()'s sleep, which the signal cannot
	 *	do until the parent next returns to user mode.
	 *
	 * The channel is the *parent*, because that is what wait() sleeps
	 * on: wait1() sleeps on its own proc with `sleep((caddr_t)u.u_procp,
	 * PWAIT)', and this wakes p->p_pptr.  This used to test "the parent
	 * is asleep on the child", which is a channel nobody ever sleeps on.
	 *
	 * And the wakeup has to come *after* the zombie exists -- after
	 * `p->p_stat = SZOMB' above, not before the files are closed.
	 * wait1() re-scans the parent's children when it wakes and sleeps
	 * again if it finds none dead; a wakeup sent while this process was
	 * still closing its files therefore woke the parent, showed it
	 * nothing, and left it asleep on a state nobody would announce.
	 *
	 * That was invisible for as long as every command finished before
	 * sh called wait().  ^C guarantees the other order: the child is
	 * alive until the interrupt, so the parent is already asleep when
	 * the child dies -- and the shell hung with a prompt on the screen
	 * and no further response, sitting in wait1()'s sleep.
	 */
	q = p->p_pptr;
	if (q != 0) {
		psignal(q, SIGCHLD);
		wakeup((caddr_t)q);
	}

	/*
	 * The resource figures, accumulated the way 4.3BSD accumulates them
	 * in exit1(): this process's own usage plus everything its children
	 * ever used.  Done after reparenting so that u.u_cru is still this
	 * process's, and before switching away because u is about to belong
	 * to somebody else.
	 */
	if (p->p_ru != (struct rusage *)0) {
		*p->p_ru = u.u_ru;
		ruadd(p->p_ru, &u.u_cru);
	}

	/*
	 * There is no parent to switch to: the process is dead and the
	 * scheduler must not pick it again.  Switch to process 0 and let
	 * the scheduler decide.
	 */
	swtchto(&proc[0]);
	panic("exit: a dead process ran again");
}
#else /* vax, tahoe -- 4.3BSD's exit, verbatim */

exit(rv)
	int rv;
{
	register int i;
	register struct proc *p, *q, *nq;
	register int x;

#ifdef PGINPROF
	vmsizmon();
#endif
	p = u.u_procp;
	MALLOC(p->p_ru, struct rusage *, sizeof(struct rusage),
		M_ZOMBIE, M_WAITOK);
	p->p_flag &= ~(STRC|SULOCK);
	p->p_flag |= SWEXIT;
	p->p_sigignore = ~0;
	p->p_cpticks = 0;
	p->p_pctcpu = 0;
	for (i = 0; i < NSIG; i++)
		u.u_signal[i] = SIG_IGN;
	untimeout(realitexpire, (caddr_t)p);
	/*
	 * Release virtual memory.  If we resulted from
	 * a vfork(), instead give the resources back to
	 * the parent.
	 */
	if ((p->p_flag & SVFORK) == 0)
		vrelvm();
	else {
		p->p_flag &= ~SVFORK;
		wakeup((caddr_t)p);
		while ((p->p_flag & SVFDONE) == 0)
			sleep((caddr_t)p, PZERO - 1);
		p->p_flag &= ~SVFDONE;
	}
	for (i = 0; i <= u.u_lastfile; i++) {
		struct file *f;

		f = u.u_ofile[i];
		if (f) {
			u.u_ofile[i] = NULL;
			u.u_pofile[i] = 0;
			closef(f);
		}
	}
	ilock(u.u_cdir);
	iput(u.u_cdir);
	if (u.u_rdir) {
		ilock(u.u_rdir);
		iput(u.u_rdir);
	}
	u.u_rlimit[RLIMIT_FSIZE].rlim_cur = RLIM_INFINITY;
	acct();
#ifdef QUOTA
	qclean();
#endif
	/*
	 * Freeing the user structure and kernel stack
	 * for the current process: have to run a bit longer
	 * using the pages which are about to be freed...
	 * vrelu will block memory allocation by raising ipl.
	 */
	vrelu(u.u_procp, 0);
	vrelpt(u.u_procp);
	if (*p->p_prev = p->p_nxt)		/* off allproc queue */
		p->p_nxt->p_prev = p->p_prev;
	if (p->p_nxt = zombproc)		/* onto zombproc */
		p->p_nxt->p_prev = &p->p_nxt;
	p->p_prev = &zombproc;
	zombproc = p;
	multprog--;
	p->p_stat = SZOMB;
	noproc = 1;
	i = PIDHASH(p->p_pid);
	x = p - proc;
	if (pidhash[i] == x)
		pidhash[i] = p->p_idhash;
	else {
		for (i = pidhash[i]; i != 0; i = proc[i].p_idhash)
			if (proc[i].p_idhash == x) {
				proc[i].p_idhash = p->p_idhash;
				goto done;
			}
		panic("exit");
	}
	if (p->p_pid == 1) {
		if (p->p_dsize == 0) {
			printf("Can't exec /etc/init (errno %d)\n", rv >> 8);
			for (;;)
				;
		} else
			panic("init died");
	}
done:
	p->p_xstat = rv;
	*p->p_ru = u.u_ru;
	ruadd(p->p_ru, &u.u_cru);
	if (p->p_cptr)		/* only need this if any child is S_ZOMB */
		wakeup((caddr_t)&proc[1]);
	for (q = p->p_cptr; q != NULL; q = nq) {
		nq = q->p_osptr;
		if (nq != NULL)
			nq->p_ysptr = NULL;
		if (proc[1].p_cptr)
			proc[1].p_cptr->p_ysptr = q;
		q->p_osptr = proc[1].p_cptr;
		q->p_ysptr = NULL;
		proc[1].p_cptr = q;

		q->p_pptr = &proc[1];
		q->p_ppid = 1;
		/*
		 * Traced processes are killed
		 * since their existence means someone is screwing up.
		 * Stopped processes are sent a hangup and a continue.
		 * This is designed to be ``safe'' for setuid
		 * processes since they must be willing to tolerate
		 * hangups anyways.
		 */
		if (q->p_flag&STRC) {
			q->p_flag &= ~STRC;
			psignal(q, SIGKILL);
		} else if (q->p_stat == SSTOP) {
			psignal(q, SIGHUP);
			psignal(q, SIGCONT);
		}
		/*
		 * Protect this process from future
		 * tty signals, clear TSTP/TTIN/TTOU if pending.
		 */
		(void) spgrp(q);
	}
	p->p_cptr = NULL;
	psignal(p->p_pptr, SIGCHLD);
	wakeup((caddr_t)p->p_pptr);
#if defined(tahoe)
	dkeyrelease(p->p_dkey), p->p_dkey = 0;
	ckeyrelease(p->p_ckey), p->p_ckey = 0;
	u.u_pcb.pcb_savacc.faddr = (float *)NULL;
#endif
	swtch();
}
#endif /* i386 */


/*
 * wait1 -- reap a child, or report one that stopped.
 *
 * `options' is 4.3BSD's second argument, and it used to be dropped here
 * because nothing could ask for either flag.  Both can now:
 *
 *	WNOHANG		do not sleep if nothing is ready.  This is what a
 *			daemon's `while (wait3(&st, WNOHANG, &ru) > 0)' means,
 *			and without it that loop blocks on its second
 *			iteration and the daemon serves exactly one request.
 *
 *	WUNTRACED	report a stopped child that is not being traced.
 *			A traced child is reported whatever the options say,
 *			because its stop IS the ptrace protocol.
 *
 * The two are tested in that order on purpose: WNOHANG has to be answered
 * after the scan finds nothing, and a stopped child that matches WUNTRACED
 * is something the scan found.
 */
wait1(options, ru0)
	register int options;
	struct rusage *ru0;
{
	register struct proc *p, *q;
	register int f;

	f = 0;
loop:
	q = u.u_procp;
	for (p = q->p_cptr; p != 0; p = p->p_osptr) {
		f++;
		/*
		 * A child that has STOPPED is a reportable event, not a
		 * death, and 4.3BSD's wait1() has the arm for it: the status
		 * is (signal << 8) | WSTOPPED, which is what WIFSTOPPED()
		 * tests, and SWTED makes it reported exactly once -- ptrace()
		 * clears SWTED when the debugger asks for something, so the
		 * NEXT stop is reported.
		 *
		 * Two callers reach it.  A TRACED child is reported whatever
		 * the options say, because its stop IS the ptrace protocol.
		 * An untraced one is reported only when the caller passed
		 * WUNTRACED, which is upstream's rule and the reason the flag
		 * exists: a shell that is watching for stopped jobs asks for
		 * them, and a shell that is not would otherwise be handed
		 * `stopped' as though the child had died.
		 */
		if (p->p_stat == SSTOP && (p->p_flag & SWTED) == 0 &&
		    ((p->p_flag & STRC) || (options & WUNTRACED))) {
			p->p_flag |= SWTED;
			u.u_r.r_val1 = p->p_pid;
			u.u_r.r_val2 = (p->p_cursig << 8) | WSTOPPED;
			return (0);
		}
		if (p->p_stat != SZOMB)
			continue;

		u.u_r.r_val1 = p->p_pid;
		u.u_r.r_val2 = p->p_xstat;
		p->p_xstat = 0;

		/*
		 * The dead child's resource usage.  It was saved in exit()
		 * and is freed here, which is the other half of that malloc:
		 * a rusage block that wait() never frees is a slow leak of
		 * one small block per process the system ever runs.
		 */
		if (p->p_ru != (struct rusage *)0) {
			if (ru0 != (struct rusage *)0)
				*ru0 = *p->p_ru;
			ruadd(&u.u_cru, p->p_ru);
			FREE(p->p_ru, M_ZOMBIE);
			p->p_ru = (struct rusage *)0;
		}

		/*
		 * Off the children list of the parent, and out of the
		 * sibling chain.
		 */
		if (q->p_cptr == p)
			q->p_cptr = p->p_osptr;
		if ((q = p->p_ysptr) != 0)
			q->p_osptr = p->p_osptr;
		if ((q = p->p_osptr) != 0)
			q->p_ysptr = p->p_ysptr;

		/*
		 * And the slot back on the free list, empty.
		 */
		p->p_pptr = 0;
		p->p_cptr = 0;
		p->p_osptr = 0;
		p->p_ysptr = 0;
		p->p_pid = 0;
		p->p_ppid = 0;
		p->p_stat = 0;
		p->p_flag = 0;
		p->p_wchan = 0;
		p->p_sig = 0;

		/*
		 * Off zombproc.  exit() put it there and nothing else removes
		 * it, so a reap that skipped this would leave a dead process
		 * on the zombie list for ever -- and newproc()'s pid scan
		 * would keep walking freed slots, reading whatever the next
		 * process to take the slot had put in them.
		 */
		if (*p->p_prev = p->p_nxt)
			p->p_nxt->p_prev = p->p_prev;
		p->p_prev = 0;
		p->p_nxt = 0;

		/*
		 * And its user window back, before the slot is reused.
		 *
		 * A slot on freeproc still had uwired[] set, and
		 * pmap_useralloc() returns early for a slot that is already
		 * wired -- deliberately, so a process can call it twice.  The
		 * two together meant a NEW process in a REUSED slot silently
		 * inherited the previous occupant's pages.  That is invisible
		 * for a process that allocates again, and fatal for one that
		 * does not: a vfork child shares its parent's memory, so it
		 * must not be given a window at all -- and instead got
		 * whatever the last process to hold that slot had left there.
		 *
		 * The symptom was a page fault in the vfork child at its
		 * first stack push, with the parent's stack not present in the
		 * window that had been loaded for it.
		 */
		{
			extern vrelvm();

			/*
			 *	vrelvm() is where the address space belongs:
			 *	freeing the window, dropping the text
			 *	references, giving the swap slots back and
			 *	zeroing the size fields are one operation, and
			 *	the reaper should not have to know how many of
			 *	them there are.
			 *
			 *	p, NOT the current process.  This is wait1()
			 *	reaping a zombie: p is the child being
			 *	released and u.u_procp is the parent doing
			 *	the reaping.  Passing nothing and letting
			 *	vrelvm default to u.u_procp freed the
			 *	PARENT's window -- a whole boot's worth of
			 *	userland died at address 0 before that was
			 *	found.
			 */
			/*
			 *	Only if exit() did not already do it.  It
			 *	normally has -- see the note in exit() -- so
			 *	this is the path for a slot that reached here
			 *	still holding a window.
			 */
			if (p->p_tsize != 0 || p->p_dsize != 0 ||
			    p->p_ssize != 0)
				vrelvm(p);
		}

		/*
		 * And back on freeproc, which is where newproc() and
		 * procalloc() both take slots from.  A reaped slot that did
		 * not come back is a process slot lost to the system: the
		 * table is fixed at nproc and there is nothing else to hand
		 * out.
		 */
		p->p_nxt = freeproc;
		freeproc = p;
		return (0);
	}
	if (f == 0)
		return (ECHILD);

	/*
	 * Children, none of them ready, and the caller asked not to wait.
	 *
	 * Upstream answers this with r_val1 = 0 and success, which is what
	 * makes a daemon's `while (wait3(..., WNOHANG, ...) > 0)' terminate
	 * instead of blocking.  Zero is the answer to "no child changed
	 * state", and it is distinguishable from a pid because pids start
	 * at 1; that is the whole of the contract, and libc's wait3 hands
	 * it back unchanged.
	 */
	if (options & WNOHANG) {
		u.u_r.r_val1 = 0;
		return (0);
	}

	/*
	 * Children, but none dead: sleep until one is.  The channel is the
	 * PARENT -- this process's own proc -- because that is what exit()
	 * wakes: `wakeup((caddr_t)p->p_pptr)'.
	 *
	 * It used to sleep on `q', a leftover from the scan above, which is
	 * a *child* proc pointer or even NULL.  exit() never wakes that
	 * channel, so the parent slept for ever whenever it reached wait()
	 * before its child died.  That is usually not the case here -- the
	 * commands this machine runs finish before sh gets to wait() -- but
	 * ^C guarantees it: the child is alive and stays alive until the
	 * interrupt, so the parent is asleep on the wrong channel when the
	 * child finally dies, and the shell hangs with no prompt.
	 *
	 * Measured: `cat', then ^C, then `pwd' -- cat forks and exits
	 * correctly (`FK 24->25', `XT 25 rv 2'), no fork is ever made for
	 * `pwd', and the machine sits in _sleep.  A monitor dump and the
	 * kernel's own symbols put it in wait1()'s sleep: the only user of
	 * PWAIT.
	 */
	/*
	 * Sleep until a child dies, then look again.
	 *
	 *	4.3BSD arms its own label here and consults u_sigintr
	 *	(kern_exit.c:278), so that SV_INTERRUPT turns an interruption
	 *	into EINTR and everything else restarts the call.  That was
	 *	tried and REVERTED: with it in place, an interactive ^C on the
	 *	installed image panicked the machine, and the kernel self-test
	 *	began failing "the user program's slot is empty again" and
	 *	"and it is on no process list" -- two checks about process
	 *	slots, which is not what a wait() change should touch.  So the
	 *	interaction between an inner label here and the delivery path
	 *	is not understood well enough to keep, and a machine that
	 *	reboots on ^C is worse than one that ignores a flag.
	 *
	 *	The port therefore keeps the old shape -- sleep, and let
	 *	syscall_dispatch() make the restart decision from its own
	 *	label -- and u_sigintr is honoured only on the read/write
	 *	paths in rwuio() and sys_inode.c.  HISTORY has the evidence,
	 *	so the next attempt starts from what was measured rather than
	 *	from the same plan.
	 */
	sleep((caddr_t)u.u_procp, PWAIT);
	goto loop;
}

/*
 * wait -- syscall 84, and wait3 as well.
 *
 * 4.3BSD gives wait and wait3 ONE slot and tells them apart by an
 * out-of-band sentinel rather than by an argument count: wait3.s sets all
 * four condition codes before the trap, wait.s does not, and this function
 * asks whether they are all still set when it runs.  If they are, the
 * options and the rusage pointer are read out of the registers the stub
 * loaded.  The three arguments are never on the stack in a form the kernel
 * parses, which is why sysent[] declares zero for this slot -- and why
 * changing that declaration would be wrong rather than merely different.
 *
 * The declaration of zero arguments is also why u_ap cannot be used here and
 * the registers are: there is nothing in the table to say how many words the
 * caller pushed.
 *
 * The pid and status are already in u.u_r by the time wait1() returns, which
 * is where syscall_dispatch() picks them up; only the rusage needs a
 * copyout, and only wait3 asks for one.
 */
/*
 * wait -- the wait/wait3 distinction, reached differently per machine.
 *
 *	4.3BSD answers "which call is this?" with a condition-code sentinel in
 *	u.u_ar0, which on a VAX is a pointer into the trap save block.  This
 *	machine has no such pointer, so the same test reads the trap frame the
 *	port saves in u.u_pcb.  The logic is identical; only the way of reaching
 *	the registers differs, which is exactly the case the tree keeps both
 *	halves for.
 */
#if defined(i386)
wait()
{
	struct rusage ru, *rup;

	/*
	 * WHICH CALL IS THIS?  4.3BSD answers with a condition-code
	 * sentinel, and this is that test moved onto the trap frame.
	 *
	 *	wait3.s sets C, V, Z and N before the trap and puts the
	 *	options in r0 and the rusage pointer in r1; wait.s clears the
	 *	four bits and passes neither.  All four set means wait3.
	 *
	 * u_ar0 does not exist on this machine as a pointer into a save
	 * block -- but u.u_pcb.pcb_eflags IS the user's flags at the trap,
	 * recorded by saveuframe(), and pcb_edx/pcb_ecx are the two
	 * registers, saved by the same call.  So the test is the same test
	 * and the arguments are where their VAX counterparts were; only
	 * the way of reaching them differs, and it is the trap frame
	 * ptrace now needs anyway.
	 *
	 * This is also why saveuframe() had to start saving ecx and edx.
	 * The kernel never used them before -- they are caller-saved and a
	 * system call may destroy them -- but a call that smuggles its
	 * arguments through registers needs the kernel to be able to see
	 * them.
	 */
	if ((u.u_pcb.pcb_eflags & PSL_ALLCC) != PSL_ALLCC) {
		/*
		 * Plain wait.  The return value is the error code, and it
		 * has to be put where the caller looks: this used to be
		 * `return (wait1(...))', discarding it, so ECHILD never
		 * reached u.u_error and a failed wait came back as a success
		 * with whatever r_val1 held.
		 */
		u.u_error = wait1(0, (struct rusage *)0);
		return;
	}
	rup = (struct rusage *)u.u_pcb.pcb_ecx;
	u.u_error = wait1(u.u_pcb.pcb_edx, &ru);
	if (u.u_error)
		return;
	if (rup != (struct rusage *)0)
		u.u_error = copyout((caddr_t)&ru, (caddr_t)rup,
		    sizeof (struct rusage));
}
#else /* vax, tahoe -- 4.3BSD's wait, verbatim */
wait()
{
	struct rusage ru, *rup;

	if ((u.u_ar0[PS] & PSL_ALLCC) != PSL_ALLCC) {
		u.u_error = wait1(0, (struct rusage *)0);
		return;
	}
	rup = (struct rusage *)u.u_ar0[R1];
	u.u_error = wait1(u.u_ar0[R0], &ru);
	if (u.u_error)
		return;
	if (rup != (struct rusage *)0)
		u.u_error = copyout((caddr_t)&ru, (caddr_t)rup,
		    sizeof (struct rusage));
}
#endif


/*
 * procalloc -- a free process slot.
 *
 * This used to scan the table for an entry with p_stat == 0, on the argument
 * that a scan cannot drift out of step with a hand-maintained free list.
 * The argument was wrong in a way that only shows up once two things allocate
 * processes: `pqinit()' threads every slot but proc[0] onto `freeproc', and a
 * slot on that list has p_stat == 0, so the scan and newproc() could hand out
 * the same slot to two processes.  It was latent only because the scan was
 * used at boot and newproc() was not used at all.
 *
 * 4.3BSD has one allocator and one free list.  This is now it.
 *
 * Returns 0 when the table is full, which is a condition the caller has to
 * handle rather than a panic.
 */
struct proc *
procalloc()
{
	register struct proc *p;

	if ((p = freeproc) == NULL)
		return ((struct proc *)0);
	freeproc = p->p_nxt;
	p->p_nxt = 0;
	return (p);
}

/*
 * procinit -- set a free slot up as a runnable child of the caller.
 *
 * This is the half of fork() that does not need an address space: the
 * process table entry, the parent and sibling links, and the id.
 */
/*
 * kernfork -- set a free slot up as a runnable process that starts at
 * entry(arg).
 *
 * This is NOT 4.3BSD's newproc().  That one is in kern_fork.c, takes
 * (isvfork), and starts the child through the return path of a system call
 * -- the caller forks and the child "returns" with value 1.  Starting a
 * process in the middle of a kernel call means its kernel stack has to be a
 * copy of the caller's at the same virtual address, which is what the VAX's
 * per-process u area gives it.  This machine has one global u area and a
 * static kernel stack per slot, so a copy would land somewhere else and
 * every frame pointer in it would point into the parent's stack.
 *
 * So the child is primed with kpsetup() to *begin* at entry(arg) instead of
 * resuming a copied call chain.  That is the whole of the difference, and it
 * is a difference in this routine, not in the caller's expectations: nothing
 * here pretends to have returned.
 *
 * It used to be called demoproc, which was honest while its only caller was
 * the boot-time scheduler test.  Its caller is now main(), making init.
 */
/*
 * It returns the slot it filled, and every caller says so -- init_main.c
 * declares `extern struct proc *kernfork()'.  Without the type here the
 * definition defaulted to int, and the VAX's compiler rejects returning a
 * pointer from an int function: that is what stopped kern_exit.c building
 * a VAX kernel.  The i386 compiler accepted it as a warning, which is why
 * the mismatch survived.
 */
/*
 * kernfork -- this machine's.
 *
 *	4.3BSD has no such function: its children resume a copied call chain,
 *	which needs the per-process u area this machine does not have.  This
 *	port primes a kernel stack with kpsetup() instead, so both are i386's
 *	and a VAX build compiles neither.
 */
#if defined(i386)

struct proc *
kernfork(p, entry, arg)
	register struct proc *p;
	int (*entry)();
	int arg;
{
	register struct proc *pp;

	pp = u.u_procp;

	p->p_stat = SRUN;
	p->p_flag = SLOAD | SSYS;
	p->p_pri = PUSER;
	p->p_usrpri = PUSER;
	
	/*
	 *	fixed	p_ndx -- which slot of usave[] and kstack[] this process
	 *		uses.  It was never set here, so init inherited whatever the
	 *		boot checks had left in the slot it was given, and it is the
	 *		one field that must be unique: swtchto() saves the outgoing
	 *		process with `usave[old->p_ndx] = u' and loads the incoming
	 *		with `u = usave[p->p_ndx]', and psetup() hands the CPU
	 *		`&kstack[p->p_ndx][KSTACKSZ]' as its ring-0 stack.
	 *
	 *		two processes sharing an index therefore share one u area and
	 *		one kernel stack, each switch overwriting the other's.  Measured:
	 *		init's u_qsave read as all zeros every time it slept in
	 *		wait1(), so sleep() could not longjmp back into its own system
	 *		call and returned to the caller instead -- which then slept
	 *		again, was interrupted again, and spun with the kernel never
	 *		yielding (it is not preemptible), freezing everything else on
	 *		the machine.
	 *
	 *		The index is the slot's own position in the table, which is
	 *		what newproc() uses for a forked child and what makes it
	 *		distinct from every other live process by construction.
	 */
	p->p_ndx = p - proc;
	p->p_nice = NZERO;
	/*
	 * A pid, from the same counter kern_fork.c's newproc() uses, so the
	 * two ways of making a process cannot hand out the same number.  This
	 * used to leave p_pid as whatever the slot held -- zero -- and three
	 * processes with pid 0 are three processes that cannot be told apart
	 * by anything that identifies processes by pid.
	 */
	p->p_pid = ++mpid;
	/*
	 * And into the pid hash, which is how anything identifies a process:
	 * pfind() is what kill(), wait() and the debugger use, and a process
	 * that is not in the hash cannot be found by its pid at all.
	 *
	 * newproc() does this and psetup() did not, so every process made
	 * this way -- the ring 3 program among them -- was invisible to
	 * kill().  That went unnoticed because the only signals sent so far
	 * were broadcasts, which walk allproc rather than the hash; the
	 * first kill(getpid(), ...), from a program raising a signal on
	 * itself, answered ESRCH for its own pid.
	 */
	{
		register int hn;

		hn = PIDHASH(p->p_pid);
		p->p_idhash = pidhash[hn];
		pidhash[hn] = p - proc;
	}
	p->p_ppid = pp->p_pid;
	p->p_pptr = pp;
	p->p_wchan = 0;
	p->p_sig = 0;
	/*
	 * A process made this way gets 4.3BSD's default dispositions, not
	 * whatever the slot held last.
	 *
	 *	exit() marks the dying process as ignoring every signal, which
	 *	is right while it drains and wrong the moment the slot is handed
	 *	out again.  fork() is safe because it copies the parent's
	 *	dispositions deliberately, but this path does not inherit
	 *	anything, so leaving the bitmaps alone leaves the new process
	 *	ignoring everything.
	 *
	 *	Measured: every process on this machine ignored every signal
	 *	because the kernel's own boot checks had run in a slot that
	 *	init was then created in.  ^C was discarded before it could
	 *	reach anything, on every medium and every boot, and nothing in
	 *	userland could have fixed it -- p_sigignore is not writable
	 *	except through sigvec(SIG_IGN), and userland never asks for
	 *	that.
	 */
	p->p_sigmask = 0;
	p->p_sigignore = 0;
	p->p_sigcatch = 0;
	p->p_xstat = 0;

	/*
	 * Onto the parent's child list, youngest first -- 4.3BSD keeps
	 * p_cptr as the youngest child and chains older ones through
	 * p_osptr, so a new child goes at the head.
	 */
	p->p_ysptr = 0;
	p->p_osptr = pp->p_cptr;
	if (pp->p_cptr != 0)
		pp->p_cptr->p_ysptr = p;
	pp->p_cptr = p;

	/*
	 * Onto allproc, the way newproc() does it.  Every live process is on
	 * that list; exit() takes it off and wait() finishes the job.  This
	 * used to be skipped, which meant allproc only ever held proc[0] and
	 * anything that walked it -- the pid-in-use scan in newproc(), and
	 * pfind() -- was looking at a list that did not contain the
	 * processes it was asking about.
	 */
	p->p_nxt = allproc;
	p->p_nxt->p_prev = &p->p_nxt;
	p->p_prev = &allproc;
	allproc = p;

	/*
	 * The current directory is shared: this process has a *copy* of the
	 * parent's u area (see swtchto()), and the copy holds the same inode
	 * pointer.  exit() will iput() it, so the count has to be raised
	 * here or the child's death would release an inode the parent still
	 * has open -- and the root directory is exactly such an inode.
	 * newproc() does this in the same place, for the same reason.
	 */
	u.u_cdir->i_count++;
	if (u.u_rdir)
		u.u_rdir->i_count++;

	kpsetup(p, entry, arg);
	return (p);
}
#endif /* i386 */

