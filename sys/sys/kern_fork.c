/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_fork.c	7.2 (Berkeley) 11/3/86
 */

#include "../machine/reg.h"
#include "../machine/pte.h"
#include "../machine/psl.h"

#include "param.h"
#include "systm.h"
#include "map.h"
#include "dir.h"
#include "user.h"
#include "kernel.h"
#include "proc.h"
#include "inode.h"
#include "seg.h"
#include "vm.h"
#include "text.h"
#include "file.h"
#include "acct.h"
#include "quota.h"
#include <machine/vmparam.h>	/* USER_SZ */
extern int pmap_canalloc();

/*
 * fork system call.
 */
fork()
{

	u.u_cdmap = zdmap;
	u.u_csmap = zdmap;
	/*
	 *	NO ROOM TO SWAP THIS PROCESS OUT = NO ROOM TO FORK IT.
	 *
	 *	This branch used to set r_val2 to 0 and return SUCCESS.  It did
	 *	not set u.u_error, so a fork that could not reserve swap would
	 *	have been reported to the caller as a successful one, with
	 *	whatever r_val1 happened to hold as the child's pid.  It was
	 *	unreachable only because swpexpand() always returned 1; the
	 *	moment that became a real check, this became the failure path --
	 *	which is why the two changes belong in the same commit.
	 *
	 *	EAGAIN is upstream's answer for a fork that fails for want of a
	 *	resource, and it is the one a caller can retry.
	 */
	if (swpexpand(u.u_dsize, u.u_ssize, &u.u_cdmap, &u.u_csmap) == 0) {
		u.u_error = EAGAIN;
		return;
	}
	fork1(0);
}

vfork()
{

	fork1(1);
}

/*
 * fork1 -- BOTH HALVES.
 *
 *	4.3BSD copies the parent u area into the child (copyu) and relies on the
 *	VAXs per-process u mapping; this port has one u area, so a child is set up
 *	by a kernel call (kernfork/kpsetup) and its window must be proven
 *	allocatable first.  Same contract, different machinery.
 */
#if defined(i386)

fork1(isvfork)
	int isvfork;
{
	register struct proc *p1, *p2;
	register a;

	a = 0;
	if (u.u_uid != 0) {
		for (p1 = allproc; p1; p1 = p1->p_nxt)
			if (p1->p_uid == u.u_uid)
				a++;
		for (p1 = zombproc; p1; p1 = p1->p_nxt)
			if (p1->p_uid == u.u_uid)
				a++;
	}
	/*
	 * Disallow if
	 *  No processes at all;
	 *  not su and too many procs owned; or
	 *  not su and would take last slot.
	 */
	p2 = freeproc;
	if (p2==NULL)
		tablefull("proc");

	/*
	 * And a user window.
	 *
	 * A fork allocates one, and on this machine the *page pool* bounds the
	 * number of processes rather than the process table: a slot's window
	 * is the whole of USER_SZ, so 61 windows against a table of 84.
	 *
	 *	This used to add "because there is no demand paging", which
	 *	stopped being true when PM_FOD/PM_DFOD arrived: a page is read
	 *	from its file or zero-filled on first touch.  What a window
	 *	costs is its PAGE TABLES -- two 4MB chunks per slot, resident
	 *	whether the pages under them are or not -- and that is what
	 *	bounds the count, not the absence of demand paging.
	 *
	 * Refusing here is 4.3BSD's idiom for a full table -- EAGAIN from
	 * fork, which every program already handles -- and it is what stops
	 * a child being created that has nowhere to run.  Left unchecked, the
	 * child would be scheduled with whatever window was loaded before
	 * it, which is another process's memory.
	 *
	 * A vfork child shares its parent's, so it needs no window and is not
	 * subject to this.
	 */
	if (!isvfork && !pmap_canalloc()) {
		u.u_error = EAGAIN;
		goto out;
	}

	if (p2==NULL || (u.u_uid!=0 && (p2->p_nxt == NULL || a>MAXUPRC))) {
		u.u_error = EAGAIN;
		if (!isvfork) {
			(void) vsexpand((size_t)0, &u.u_cdmap, 1);
			(void) vsexpand((size_t)0, &u.u_csmap, 1);
		}
		goto out;
	}
	p1 = u.u_procp;
	if (newproc(isvfork)) {
		u.u_r.r_val1 = p1->p_pid;
		u.u_r.r_val2 = 1;  /* child */
		u.u_start = time;
		u.u_acflag = AFORK;
		return;
	}
	/*
	 * The parent's result is the pid of the child that was actually
	 * created -- the head of the children list newproc() just linked --
	 * and not p2->p_pid.
	 *
	 * 4.3BSD writes p2->p_pid here, and that is the same thing only
	 * while p2, the slot captured from freeproc before the call, is the
	 * slot newproc() takes.  In this port it is not always: freeproc can
	 * move between the two reads, and then p2 is some other free slot
	 * whose p_pid is stale.  fork() then hands back a pid that belongs
	 * to no child, and every caller that waits for a *particular* pid --
	 * init's single() and runcom() both do `while (wait() != pid)` --
	 * spins: wait returns the real child, which never equals the pid it
	 * was told to expect.
	 *
	 * Reading the list is not a guess: newproc() sets rip->p_cptr = rpp
	 * and fork1 has already returned to the child if a child was made.
	 */
	if (u.u_procp->p_cptr != NULL)
		u.u_r.r_val1 = u.u_procp->p_cptr->p_pid;
	else
		u.u_r.r_val1 = p2->p_pid;

out:
	u.u_r.r_val2 = 0;
}
#else /* vax, tahoe -- 4.3BSD's fork1, verbatim */

fork1(isvfork)
	int isvfork;
{
	register struct proc *p1, *p2;
	register a;

	a = 0;
	if (u.u_uid != 0) {
		for (p1 = allproc; p1; p1 = p1->p_nxt)
			if (p1->p_uid == u.u_uid)
				a++;
		for (p1 = zombproc; p1; p1 = p1->p_nxt)
			if (p1->p_uid == u.u_uid)
				a++;
	}
	/*
	 * Disallow if
	 *  No processes at all;
	 *  not su and too many procs owned; or
	 *  not su and would take last slot.
	 */
	p2 = freeproc;
	if (p2==NULL)
		tablefull("proc");
	if (p2==NULL || (u.u_uid!=0 && (p2->p_nxt == NULL || a>MAXUPRC))) {
		u.u_error = EAGAIN;
		if (!isvfork) {
			(void) vsexpand((size_t)0, &u.u_cdmap, 1);
			(void) vsexpand((size_t)0, &u.u_csmap, 1);
		}
		goto out;
	}
	p1 = u.u_procp;
	if (newproc(isvfork)) {
		u.u_r.r_val1 = p1->p_pid;
		u.u_r.r_val2 = 1;  /* child */
		u.u_start = time;
		u.u_acflag = AFORK;
		return;
	}
	u.u_r.r_val1 = p2->p_pid;

out:
	u.u_r.r_val2 = 0;
}
#endif /* i386 */


/*
 * Create a new process-- the internal version of
 * sys fork.
 * It returns 1 in the new process, 0 in the old.
 */
newproc(isvfork)
	int isvfork;
{
	register struct proc *rpp, *rip;
	register int n;
	register struct file *fp;
	static int pidchecked = 0;

	/*
	 * First, just locate a slot for a process
	 * and copy the useful info from this process into it.
	 * The panic "cannot happen" because fork has already
	 * checked for the existence of a slot.
	 */
	mpid++;
retry:
	if (mpid >= 30000) {
		mpid = 100;
		pidchecked = 0;
	}
	if (mpid >= pidchecked) {
		int doingzomb = 0;

		pidchecked = 30000;
		/*
		 * Scan the proc table to check whether this pid
		 * is in use.  Remember the lowest pid that's greater
		 * than mpid, so we can avoid checking for a while.
		 */
		rpp = allproc;
again:
		for (; rpp != NULL; rpp = rpp->p_nxt) {
			if (rpp->p_pid == mpid || rpp->p_pgrp == mpid) {
				mpid++;
				if (mpid >= pidchecked)
					goto retry;
			}
			if (rpp->p_pid > mpid && pidchecked > rpp->p_pid)
				pidchecked = rpp->p_pid;
			if (rpp->p_pgrp > mpid && pidchecked > rpp->p_pgrp)
				pidchecked = rpp->p_pgrp;
		}
		if (!doingzomb) {
			doingzomb = 1;
			rpp = zombproc;
			goto again;
		}
	}
	if ((rpp = freeproc) == NULL)
		panic("no procs");

	freeproc = rpp->p_nxt;			/* off freeproc */
	rpp->p_nxt = allproc;			/* onto allproc */
	rpp->p_nxt->p_prev = &rpp->p_nxt;	/*   (allproc is never NULL) */
	rpp->p_prev = &allproc;
	allproc = rpp;

	/*
	 * Make a proc table entry for the new process.
	 */
	rip = u.u_procp;
#ifdef QUOTA
	rpp->p_quota = rip->p_quota;
	rpp->p_quota->q_cnt++;
#endif
#if defined(tahoe)
	rpp->p_ckey = rip->p_ckey;
	rpp->p_dkey = 0;
#endif
	rpp->p_stat = SIDL;
	timerclear(&rpp->p_realtimer.it_value);
	rpp->p_flag = SLOAD | (rip->p_flag & (SPAGI|SOUSIG));
	if (isvfork) {
		rpp->p_flag |= SVFORK;
		/*
		 *	The child gets its OWN p_ndx, not the parent's.
		 *
		 *	p_ndx indexes kstack[], pcbtab[] and usave[].  Taking the
		 *	parent's index meant the vfork child ran its system calls
		 *	on the PARENT'S KERNEL STACK -- and the parent is asleep
		 *	in vfork() with its own frames on that stack.  The child's
		 *	call frames overwrite the parent's, so when the parent is
		 *	woken it returns into the child's leftovers.
		 *
		 *	Measured, and it is the clearest evidence in this whole
		 *	investigation: `cc' runs each stage with vfork(); when cpp
		 *	could not be found the child printed "Can't find
		 *	/lib/cpp" and called _exit(100), and the PARENT then
		 *	faulted at pc 0x64 -- address 100, the child's own exit
		 *	code, sitting where a return address should be.
		 *
		 *	4.3BSD gives the child its own proc and its own stack too;
		 *	what vfork shares is the ADDRESS SPACE (which this port
		 *	does explicitly, with pmap_share), not the kernel stack.
		 */
		rpp->p_ndx = rpp - proc;
	} else
		rpp->p_ndx = rpp - proc;
	rpp->p_uid = rip->p_uid;
	rpp->p_pgrp = rip->p_pgrp;
	rpp->p_nice = rip->p_nice;
	rpp->p_textp = isvfork ? 0 : rip->p_textp;
	rpp->p_pid = mpid;
	rpp->p_ppid = rip->p_pid;
	rpp->p_pptr = rip;
	rpp->p_osptr = rip->p_cptr;
	if (rip->p_cptr)
		rip->p_cptr->p_ysptr = rpp;
	rpp->p_ysptr = NULL;
	rpp->p_cptr = NULL;
	rip->p_cptr = rpp;
	rpp->p_time = 0;
	rpp->p_cpu = 0;
	rpp->p_sigmask = rip->p_sigmask;
	rpp->p_sigcatch = rip->p_sigcatch;
	rpp->p_sigignore = rip->p_sigignore;
	/* take along any pending signals like stops? */
	if (isvfork) {
		rpp->p_tsize = rpp->p_dsize = rpp->p_ssize = 0;
		rpp->p_szpt = clrnd(ctopt(UPAGES));
		forkstat.cntvfork++;
		forkstat.sizvfork += rip->p_dsize + rip->p_ssize;
	} else {
		rpp->p_tsize = rip->p_tsize;
		rpp->p_dsize = rip->p_dsize;
		rpp->p_ssize = rip->p_ssize;
		rpp->p_szpt = rip->p_szpt;
		forkstat.cntfork++;
		forkstat.sizfork += rip->p_dsize + rip->p_ssize;
	}
	rpp->p_rssize = 0;
	rpp->p_maxrss = rip->p_maxrss;
	rpp->p_wchan = 0;
	rpp->p_slptime = 0;
	/*
	 *	p_pctcpu is a float, so the obvious `rpp->p_pctcpu = 0;'
	 *	compiles to fldz/fstps -- the KERNEL using the x87 on this
	 *	child's behalf, in the middle of a fork, with the parent's
	 *	floating point possibly still live in the registers.  Caught by
	 *	fpuhold's companion diagnostic, which printed "kernel used the
	 *	x87 outside a bracket" between two halves of the ring-3 user
	 *	program's output.  0.0f is all-zero bits, so an integer store
	 *	says the same thing and never touches the FPU.
	 */
	*(int *)&rpp->p_pctcpu = 0;
	rpp->p_cpticks = 0;
	n = PIDHASH(rpp->p_pid);
	rpp->p_idhash = pidhash[n];
	pidhash[n] = rpp - proc;
	multprog++;

	/*
	 * Increase reference counts on shared objects.
	 */
	for (n = 0; n <= u.u_lastfile; n++) {
		fp = u.u_ofile[n];
		if (fp == NULL)
			continue;
		fp->f_count++;
	}
	u.u_cdir->i_count++;
	if (u.u_rdir)
		u.u_rdir->i_count++;

	/*
	 * This begins the section where we must prevent the parent
	 * from being swapped.
	 */
	rip->p_flag |= SKEEP;
	{
		register int rv;

		rv = procdup(rpp, isvfork);
		if (rv < 0) {
			/*
			 *	No memory for the child's address space.
			 *
			 *	Give the proc slot back before returning, or the
			 *	table leaks a slot per failed fork -- and the
			 *	failure happens when the machine is short of
			 *	memory, which is the worst time to lose more.
			 */
			extern struct proc *freeproc;

			/*
			 *	Thread it back on the free list the way
			 *	wait1() does -- freeproc is a list head, not a
			 *	function.  pmap_freepages() is not needed
			 *	because pmap_useralloc() already unwound a
			 *	partial allocation itself.
			 */
			rip->p_flag &= ~SKEEP;
			rpp->p_stat = SZOMB;
			rpp->p_nxt = freeproc;
			freeproc = rpp;
			u.u_error = EAGAIN;
			return (0);
		}
		if (rv > 0)
			return (1);
	}

	/*
	 * Make child runnable and add to run queue.
	 */
	(void) splclock();
	rpp->p_stat = SRUN;
	setrq(rpp);
	(void) spl0();

	/*
	 * Cause child to take a non-local goto as soon as it runs.
	 * On older systems this was done with SSWAP bit in proc
	 * table; on VAX we use u.u_pcb.pcb_sswap so don't need
	 * to do rpp->p_flag |= SSWAP.  Actually do nothing here.
	 */
	/* rpp->p_flag |= SSWAP; */

	/*
	 * Now can be swapped.
	 */
	rip->p_flag &= ~SKEEP;

	/*
	 * If vfork make chain from parent process to child
	 * (where virtal memory is temporarily).  Wait for
	 * child to finish, steal virtual memory back,
	 * and wakeup child to let it die.
	 */
	if (isvfork) {
		/*
		 *	p_xlink serves two masters here.  Upstream uses it for
		 *	the vfork chain AND for the shared-text chain, and gets
		 *	away with it because vpassvm() -> xrepl() rebuilds the
		 *	parent's text link on the way out.  This port's vfork
		 *	does not pass virtual memory -- the child gets its own
		 *	window -- so vpassvm() is a no-op and nothing rebuilds
		 *	the link.
		 *
		 *	Without saving it, the parent comes back from vfork
		 *	with p_xlink == 0 and its text segment's chain no
		 *	longer contains it, and the next xunlink() panics
		 *	"lost text".  Measured, on the first shell that ran a
		 *	command through vfork.
		 */
		register struct proc *savexlink;

		savexlink = u.u_procp->p_xlink;
		u.u_procp->p_xlink = rpp;
		u.u_procp->p_flag |= SNOVM;
		while (rpp->p_flag & SVFORK)
			sleep((caddr_t)rpp, PZERO - 1);
		if ((rpp->p_flag & SLOAD) == 0)
			panic("newproc vfork");
		uaccess(rpp, Vfmap, &vfutl);
		u.u_procp->p_xlink = savexlink;
		vpassvm(rpp, u.u_procp, &vfutl, &u, Vfmap);
		u.u_procp->p_flag &= ~SNOVM;
		rpp->p_ndx = rpp - proc;
		rpp->p_flag |= SVFDONE;
		wakeup((caddr_t)rpp);
	}

	/*
	 * 0 return means parent.
	 */
	return (0);
}
