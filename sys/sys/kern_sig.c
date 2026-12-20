/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_sig.c	7.3 (Berkeley) 12/14/86
 */

/*
 * kern_sig.c -- signals.
 *
 * A scoped implementation of 4.3BSD's signal subsystem, not a miniature and
 * not the whole of upstream either.  What it does:
 *
 *	psignal(p, sig)		mark a signal pending on a process
 *	sendsig()		act on it on the way back to user mode
 *	kill()			send to a process or a process group
 *	sigvec()		install a handler, ignore, or default
 *	sigblock(), sigsetmask()  the mask
 *
 *	Handlers are called.  sendsig() builds a frame on the user stack and
 *	points the interrupted context at the handler; the frame's return
 *	address is a copy of a two-instruction trampoline that calls
 *	sigreturn(), which restores the interrupted context.
 *
 * **The trampoline.**  On a VAX the kernel pushes a copy of `sigcode' from
 * libc and the handler returns into that copy; here the same thing happens
 * with an i386 stub, and the copy is why the kernel needs no address inside
 * the user program:
 *
 *	movl	$103,%eax	; sigreturn
 *	int	$0x80
 *
 * Seven bytes, held in pcb_sigc[5] -- the field 4.3BSD keeps for exactly
 * this -- and copied onto the user stack with the rest of the frame.
 *
 * **The frame.**  Laid out so sigreturn can find it from the user stack
 * pointer alone, which is all a syscall entry gives the kernel:
 *
 *	  base-4   return address: the trampoline
 *	  base+0   signo		the handler's argument
 *	  base+4   edi   base+8   esi   base+12  ebp   base+16  ebx
 *	  base+20  edx   base+24  ecx   base+28  eax
 *	  base+32  eip   base+36  eflags   base+40  esp
 *	  base+44  trampoline word 0     base+48  word 1
 *
 * The handler is entered with esp = base-4, so on return esp = base and the
 * trampoline runs; sigreturn then reads the frame from base upwards.
 *
 * Default actions are 4.3BSD's for the signals a single-user machine meets:
 * terminate for the fatal ones, ignore for the ones whose default is to be
 * ignored, and ignore the stop/continue family because there is no job
 * control to stop for.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "signal.h"
#include "errno.h"
#include "kernel.h"
#include "inode.h"		/* struct inode, for core() */
#include "namei.h"		/* struct nameidata, for core() */
#include "text.h"		/* struct text, p_textp->x_iptr */
#include "acct.h"		/* ACORE */
/*
 * The VAX half of core() below walks the process's page tables with
 * dptov() and sptov(), which h/vmmac.h defines and h/vm.h includes --
 * the include 4.3BSD's kern_sig.c has.  This machine's half goes through
 * coredump() and needs neither.
 */
#if defined(vax) || defined(tahoe)
#include "vm.h"
#endif
#include "../machine/vmparam.h"	/* USER_VA, USRSTACK */
#if defined(i386)
#include <machine/i386.h>	/* NBPG, ctob */
#endif

/*
 * stop() is defined in sys_process.c, next to the ptrace code that also
 * uses it.  4.3BSD keeps it in kern_sig.c; a second definition would be
 * worse than a declaration.
 */
extern	stop();

/*
 * coredump -- write `len' bytes of user memory to a file, a page at a time.
 *
 *	A bounce page in the kernel, filled by copyin() and written by
 *	rdwri().  The point is that copyin() is the only primitive here that
 *	can make a user page present without risking a kernel-mode fault --
 *	see the note in core().
 *
 *	A short write stops the dump and reports the error; the caller turns
 *	that into "no core", which is honest, rather than into a core file
 *	with a hole in the middle that adb would misread.
 */
static
coredump(ip, base, len, off)
	struct inode *ip;
	caddr_t base;
	register int len;
	off_t off;
{
	static char	bounce[NBPG];
	register int n;
	int error;

	while (len > 0) {
		n = len > NBPG ? NBPG : len;
		error = copyin(base, bounce, (u_int)n);
		if (error)
			return (error);
		error = rdwri(UIO_WRITE, ip, bounce, n, off,
		    UIO_SYSSPACE, (int *)0);
		if (error)
			return (error);
		base += n;
		off += n;
		len -= n;
	}
	return (0);
}

/*
 * core -- write a core file, in a.out form, and say whether it worked.
 *
 *	4.3BSD's, and the reason it exists is that a crash is only useful if
 *	there is something to look at afterwards.  adb's postmortem half is
 *	`adb program core', and what it reads is this file.
 *
 *	The layout is upstream's, so an unmodified 4.3BSD adb can read it:
 *
 *		offset 0		struct user, including the register block
 *		offset sizeof(u)	the data segment
 *		...			the stack
 *
 *	`struct user' FIRST is the part that matters.  adb finds the process's
 *	registers, its signal state and its command name by reading the u area
 *	from offset zero, and this port's u area now carries the trap frame in
 *	pcb_reg[] -- which is why the (sig, code, scp) work had to come first:
 *	a core whose register block was a fiction would be a core adb could
 *	open and not read.
 *
 *	Two refusals are 4.3BSD's and both matter:
 *
 *	A set-user-id program does not dump.  The core would contain whatever
 *	the program was trusted with, written into a file its own user owns.
 *
 *	A dump larger than RLIMIT_CORE does not happen at all -- not truncated,
 *	because a truncated core is a core that lies about what the program
 *	was doing.  RLIMIT_CORE is 0 for a process that did not ask, and
 *	upstream's check is `>=', so a limit of exactly the dump size refuses
 *	it.  That is kept as written rather than tidied.
 */
/*
 * core -- write the process image to ./core.
 *
 *	This is a REWRITE, not 4.3BSD's core(), and it has no VAX half: it
 *	dumps through coredump() above, which walks this machine's own page
 *	tables, and it addresses the image at USER_VA, which is the i386
 *	window.  4.3BSD's core() writes through vread()/vwrite() against the
 *	VAX's pte array.  Giving this function a VAX branch is real work, not
 *	a guard, so for now it is guarded and the gap is named: a VAX kernel
 *	built from this tree dumps no core.
 */
/*
 * core -- write the process image to ./core.  BOTH HALVES.
 *
 *	This is a REWRITE, not 4.3BSD's core(): it dumps through coredump()
 *	above, which walks this machine's page tables, and it addresses the
 *	image at USER_VA, which is the i386 window.  4.3BSD writes through
 *	vread()/vwrite() against the VAX's pte array.
 *
 *	It was guarded i386-only for one round, and that was wrong: the
 *	release's psig(), restored verbatim above, calls core(), so guarding
 *	it broke the VAX build with `U _core` from kern_sig.o.  A function
 *	whose 4.3BSD caller is in the tree needs its 4.3BSD body, not a
 *	guard.
 */
#if defined(i386)

core()
{
	register struct inode *ip;
	register struct nameidata *ndp = &u.u_nd;
	register int n;
	int stksize;		/* live stack bytes, from esp to USRSTACK */
	int stkbase;		/* where they start */

	if (u.u_uid != u.u_ruid || u.u_gid != u.u_rgid)
		return (0);

	/*
	 *	How much of the stack is live: from the stack pointer's page up
	 *	to USRSTACK.  Computed here because both the u area and the
	 *	stack write have to agree about it.
	 */
	{
		/*
		 *	Where the live stack begins.  4.3BSD takes the whole
		 *	mapped stack (ctob(u.u_ssize)); this machine trims it to
		 *	the page the stack pointer is actually on, which it reads
		 *	from the trap frame in u.u_pcb.  A VAX build has no such
		 *	frame here, so it uses 4.3BSD's expression unchanged.
		 */
#if defined(i386)
		register int sp = u.u_pcb.pcb_reg[ESP] & ~(NBPG - 1);
#else
		register int sp = (int)USRSTACK - ctob(u.u_ssize);
#endif
		register int sstart = (int)USRSTACK - ctob(u.u_ssize);

		if (sp > sstart && sp < (int)USRSTACK)
			sstart = sp;
		stksize = (int)USRSTACK - sstart;
		stkbase = sstart;
	}

	n = sizeof (struct user) + ctob(u.u_dsize) + stksize;
	if (n >= u.u_rlimit[RLIMIT_CORE].rlim_cur)
		return (0);
	if (u.u_procp->p_textp && access(u.u_procp->p_textp->x_iptr, IREAD))
		return (0);

	u.u_error = 0;
	ndp->ni_nameiop = CREATE | FOLLOW;
	ndp->ni_segflg = UIO_SYSSPACE;
	ndp->ni_dirp = "core";
	ip = namei(ndp);
	if (ip == (struct inode *)0) {
		if (u.u_error)
			return (0);
		ip = maknode(0644, ndp);
		if (ip == (struct inode *)0)
			return (0);
	}
	if (access(ip, IWRITE) || (ip->i_mode & IFMT) != IFREG ||
	    ip->i_nlink != 1) {
		u.u_error = EFAULT;
		goto out;
	}
	itrunc(ip, (u_long)0);
	u.u_acflag |= ACORE;


	/*
	 * The u area.  `&u', not a copy: struct user is the thing adb reads
	 * first and it must be the process's own, registers and all.
	 *
	 * One field is adjusted first: u_ssize is set to the stack that is
	 * actually written.  The core has to DESCRIBE ITSELF -- adb computes
	 * its stack map as "the last u_ssize clicks ending at USRSTACK" --
	 * so a u_ssize left at the whole window would make adb read the
	 * stack at an offset the file does not have.
	 */
	/*
	 *	The x87 state, into u.u_fpsave, so the dump contains it.
	 *
	 *	The core is the whole of struct user, so the 108 bytes travel
	 *	with it for free -- but only if they are up to date.  A process
	 *	dumped while its FPU state is still in the registers would
	 *	otherwise write whatever the last switch-out left there, and
	 *	adb (or a person reading the core) would see another process's
	 *	floating point.  fpu_flush() is a no-op for a process that
	 *	never used the FPU.
	 */
	{
		extern void fpu_flush();

		fpu_flush();
	}

	{
		register size_t save = u.u_ssize;

		u.u_ssize = stksize / NBPG;
		if (rdwri(UIO_WRITE, ip, (caddr_t)&u, sizeof (struct user),
		    (off_t)0, UIO_SYSSPACE, (int *)0) != 0) {
			u.u_ssize = save;
			goto out;
		}
		u.u_ssize = save;
	}

	/*
	 * The data segment, then the stack -- through a bounce page, one
	 * page at a time, with copyin().
	 *
	 *	Handing rdwri() a raw user address would work only while every
	 *	page of it happened to be resident.  A page that is not has to
	 *	be faulted in, and a fault taken inside the copy from a kernel
	 *	address is a KERNEL fault: there is no u_copylab recovery out
	 *	there, so the machine hangs rather than the dump failing.
	 *	Measured: the first version wrote the window directly and the
	 *	test's parent blocked for ever in wait(), with the child still
	 *	inside core().
	 *
	 *	copyin() is the primitive that knows how to make a page present
	 *	and how to give up.  Its failure is a short core, which is
	 *	still a core -- adb can say what it has.
	 */
	if (coredump(ip, (caddr_t)USER_VA + ctob(u.u_tsize), ctob(u.u_dsize),
	    (off_t)sizeof (struct user)) != 0)
		goto out;
	/*
	 *	The STACK, from the stack pointer up.
	 *
	 *	4.3BSD dumps the whole stack region, because on the VAX
	 *	p_ssize grows as the stack does and is therefore small.  Here
	 *	the stack is whatever is left of a flat window -- 8MB of
	 *	address space, of which a program typically uses two pages --
	 *	so dumping "the stack region" wrote eight megabytes of
	 *	unused address space to the disk for every crash, and a boot
	 *	with three crashing tests ran past bootcheck's timeout.
	 *
	 *	Below the stack pointer nothing is live, so the dump starts
	 *	at the page holding it.  The core's stack begins at a
	 *	predictable offset (sizeof user + data), and adb's datmap maps
	 *	the region above it -- so the top of the stack is still where
	 *	it always was and a debugger that wants the stack finds it.
	 */
	if (coredump(ip, (caddr_t)stkbase, stksize,
	    (off_t)(sizeof (struct user) + ctob(u.u_dsize))) != 0)
		goto out;
out:
	iput(ip);
	return (u.u_error == 0);
}
#else /* vax, tahoe -- 4.3BSD's core, verbatim */

core()
{
	register struct inode *ip;
	register struct nameidata *ndp = &u.u_nd;

	if (u.u_uid != u.u_ruid || u.u_gid != u.u_rgid)
		return (0);
	if (ctob(UPAGES+u.u_dsize+u.u_ssize) >=
	    u.u_rlimit[RLIMIT_CORE].rlim_cur)
		return (0);
	if (u.u_procp->p_textp && access(u.u_procp->p_textp->x_iptr, IREAD))
		return (0);
	u.u_error = 0;
	ndp->ni_nameiop = CREATE | FOLLOW;
	ndp->ni_segflg = UIO_SYSSPACE;
	ndp->ni_dirp = "core";
	ip = namei(ndp);
	if (ip == NULL) {
		if (u.u_error)
			return (0);
		ip = maknode(0644, ndp);
		if (ip==NULL)
			return (0);
	}
	if (access(ip, IWRITE) ||
	   (ip->i_mode&IFMT) != IFREG ||
	   ip->i_nlink != 1) {
		u.u_error = EFAULT;
		goto out;
	}
#ifdef MMAP
	{ register int fd;
	/* unmasp funky devices in the user's address space */
	for (fd = 0; fd < u.u_lastfile; fd++)
		if (u.u_ofile[fd] && (u.u_pofile[fd] & UF_MAPPED))
			munmapfd(fd);
	}
#endif
	itrunc(ip, (u_long)0);
	u.u_acflag |= ACORE;
	u.u_error = rdwri(UIO_WRITE, ip,
	    (caddr_t)&u,
	    ctob(UPAGES),
	    (off_t)0, 1, (int *)0);
	if (u.u_error == 0)
		u.u_error = rdwri(UIO_WRITE, ip,
		    (caddr_t)ctob(dptov(u.u_procp, 0)),
		    (int)ctob(u.u_dsize),
		    (off_t)ctob(UPAGES), 0, (int *)0);
	if (u.u_error == 0)
		u.u_error = rdwri(UIO_WRITE, ip,
		    (caddr_t)ctob(sptov(u.u_procp, u.u_ssize - 1)),
		    (int)ctob(u.u_ssize),
		    (off_t)ctob(UPAGES)+ctob(u.u_dsize), 0, (int *)0);
out:
	iput(ip);
	return (u.u_error == 0);
}
#endif /* i386 */



/*
 * sigfatal -- does this signal's default action terminate the process?
 *
 * 4.3BSD keeps this in a `sigprop' table in the machine's file.  A function
 * puts the reason for each exception where it can be read, next to the list.
 */
static
sigfatal(sig)
	register int sig;
{

	switch (sig) {

	case SIGCHLD:		/* child status change: ignored */
	case SIGURG:		/* urgent socket data: ignored */
	case SIGWINCH:		/* window change: ignored */
	case SIGIO:		/* async i/o: ignored */
	case SIGCONT:		/* continue: ignored on its own */
	case SIGSTOP:		/* stop signals: no job control */
	case SIGTSTP:
	case SIGTTIN:
	case SIGTTOU:
		return (0);

	default:
		return (1);
	}
}

/*
 * sigignored -- is this signal ignored by default even when not caught?
 *
 *	Not static: sleep()'s interruptible test needs the same answer, so
 *	that a default SIGCHLD does not break the wait() it exists to serve.
 *	Two files asking one question is the reason the predicate lives in
 *	one place.
 */
sigignored(sig)
	register int sig;
{

	return (sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH ||
	    sig == SIGIO || sig == SIGCONT);
}

/*
 * psignal -- mark `sig' pending on process `p'.
 *
 * 4.3BSD's version also deals with stopped processes and with a process
 * sleeping on a catchable channel; here the sleeping case is what matters,
 * because a process asleep in a syscall can only notice the signal if it is
 * made runnable again.
 */
psignal(p, sig)
	register struct proc *p;
	int sig;
{
	register int s;

	if (sig <= 0 || sig >= NSIG)
		return;
	/*
	 * A signal already pending is not queued twice: 4.3BSD's signals are
	 * a bitmask, not a queue, and a second SIGINT while one is pending
	 * says the same thing as the first.
	 */
	if (p->p_sig & sigmask(sig))
		return;
	/*
	 * THE STATE TRANSITION BELOW IS NOT INTERRUPTIBLE.
	 *
	 *	4.3BSD raises splhigh() at the switch over p->p_stat and
	 *	keeps it there to the end.  This port's rewrite dropped it,
	 *	so an interrupt -- a disk completion, a clock tick -- could
	 *	wake the very process being signalled between the test of
	 *	p->p_stat and the action taken on it (the action would then
	 *	run on a stale reading of p_stat).
	 *
	 *	The recursive psignal(pptr, SIGCHLD) is inside the section
	 *	on purpose: it nests splhigh and restores to high on return.
	 */
	s = splhigh();
	p->p_sig |= sigmask(sig);
	/*
	 * SIGKILL and SIGSTOP cannot be blocked, or a process could make
	 * itself unkillable.  Clearing them from the mask is what makes
	 * kill -9 mean what it says.
	 */
	if (sig == SIGKILL || sig == SIGSTOP)
		p->p_sigmask &= ~sigmask(sig);
	/*
	 * A stop and a continue cancel each other, and which one wins must
	 * not depend on the order they happen to be delivered in:
	 *
	 *	SIGCONT clears the four stop bits, so a SIGTSTP queued while
	 *	the process was already stopping does not stop it again the
	 *	instant SIGCONT resumes it.
	 *
	 *	A stop signal clears SIGCONT, so a continue that is still
	 *	pending does not cancel a stop not yet acted on.
	 */
	switch (sig) {

	case SIGCONT:
		p->p_sig &= ~stopsigmask;
		break;

	case SIGSTOP:
	case SIGTSTP:
	case SIGTTIN:
	case SIGTTOU:
		p->p_sig &= ~sigmask(SIGCONT);
		break;
	}
	if (p->p_stat == SSTOP) {
		/*
		 * A stopped process is woken only by SIGKILL and SIGCONT.
		 *
		 * It used to be woken by ANY signal -- `if (p->p_stat ==
		 * SSLEEP || p->p_stat == SSTOP) setrun(p)' -- and that was
		 * harmless while nothing could stop a process, because
		 * SSTOP was unreachable.  Now that stops work it is not:
		 * a SIGCHLD for some unrelated child would restart a
		 * stopped job, so a stopped job could not stay stopped.
		 *
		 * A traced process is the debugger's business; ptrace
		 * decides when it runs.
		 */
		if (p->p_flag & STRC)
			goto out;
		switch (sig) {

		case SIGKILL:
			break;

		case SIGCONT:
			/*
			 * Resuming a process that was asleep when it
			 * stopped: if nothing wants it awake yet it goes
			 * back to SSLEEP rather than spinning in user
			 * mode for a read that is not ready.
			 */
			if ((p->p_sigcatch & sigmask(SIGCONT)) ||
			    p->p_wchan == 0)
				break;
			p->p_stat = SSLEEP;
			goto out;

		default:
			/*
			 * Everything else waits for the continue.
			 */
			goto out;
		}
	}
	if (p->p_stat == SSLEEP) {
		/*
		 * A SLEEPING process, and the stop signals need handling
		 * here rather than at the return-to-user path.
		 *
		 *	The port's sleep() abandons only when u_sigintr names
		 *	the signal, so a sleeper woken for any other reason
		 *	goes straight back to sleep and never reaches sendsig()
		 *	-- where the stop arm lives.  Measured: a child blocked
		 *	in read(2) could not be stopped at all, while a child
		 *	stopped before it reached the read worked fine.  So a
		 *	default stop signal stops it HERE, which is where
		 *	4.3BSD does it too (issig(), the scan before psig()).
		 */
		switch (sig) {

		case SIGSTOP:
		case SIGTSTP:
		case SIGTTIN:
		case SIGTTOU:
			/*
			 * Caught or ignored is not a default action: wake it
			 * and let sendsig() do what the disposition says.
			 */
			if ((p->p_sigcatch | p->p_sigignore) & sigmask(sig))
				break;
			/*
			 * A traced process stops for its debugger, and
			 * ptracestop() is the only thing that may stop it.
			 */
			if (p->p_flag & STRC)
				break;
			/*
			 * A child of init is not stopped by a keyboard
			 * signal: init has no `fg' to type at, so a frozen
			 * foreground job would never finish.  It dies and
			 * init notices.  SIGSTOP is exempt, as upstream
			 * exempts it.
			 *
			 * NOTE: this port's init is not pid 1 -- the boot
			 * self-test creates processes first, so init gets
			 * whatever pid comes next (6 on the medium).  The
			 * test is upstream's and is kept as written; it
			 * simply does not fire on this machine yet.
			 */
			if (sig != SIGSTOP && p->p_ppid == 1) {
				psignal(p, SIGKILL);
				p->p_sig &= ~sigmask(sig);
				goto out;
			}
			/*
			 * A vfork child shares its parent's address space
			 * and its parent is suspended waiting for it; if it
			 * stopped, neither could continue.
			 */
			if (p->p_flag & SVFORK) {
				p->p_sig &= ~sigmask(sig);
				goto out;
			}
			p->p_sig &= ~sigmask(sig);
			p->p_cursig = sig;
			psignal(p->p_pptr, SIGCHLD);
			stop(p);
			goto out;
		}
	}

	/*
	 * SSLEEP and SSTOP only.  setrun() panics on SRUN, SZOMB, SWAIT and a
	 * free slot, and a running process needs no waking: it will reach
	 * the return-to-user path by itself, at the latest on the next clock
	 * tick.  That is 4.3BSD's `default: ... goto out' as well.
	 */
	if (p->p_stat == SSLEEP || p->p_stat == SSTOP) {
		extern setrun();

		/*
		 *	A woken process runs at its user priority, as upstream
		 *	does: without this it kept the priority the sleep was
		 *	taken at (PZERO, PRIBIO) and could outrank everything
		 *	runnable until userret reset it.
		 */
		if (p->p_pri > PUSER)
			p->p_pri = PUSER;
		setrun(p);
	}
out:
	splx(s);
}

/*
 * The frame's shape, indexed from the word sigreturn() is called with --
 * `base', which is the user's esp after the handler returns through the
 * trampoline.  One word *below* base is the trampoline's own address, which
 * is what the handler's `ret' pops:
 *
 *	base-4	trampoline address
 *	base+0	signo		the handler's argument, at 8(%ebp) in C
 *	base+4	edi	base+8	esi	base+12	ebp	base+16	ebx
 *	base+20	edx	base+24	ecx	base+28	eax
 *	base+32	eip	base+36	eflags	base+40	esp
 *	base+44	trampoline word 0	base+48	word 1
 *
 * SIGF_EDI used to be 1, the same index as SIGF_SIGNO, and every register
 * write went through `SIGF_EDI - SIGF_SIGNO + n' -- an expression that was
 * self-consistent only because both were 1.  The effect was that edi
 * overwrote the signo word, the signo itself was written to frame[0] (which
 * is never copied to the user stack), and so every handler ran with the
 * interrupted edi as its argument instead of the signal number.  sh's
 * fault() indexes trapcom[sig] with that argument, and trapcom is a table
 * of pointers, so `sig' = 0x200920c indexed 33 million words past it:
 * "page fault at pc 2001bf4, address a02d55c, pid 24 (sh) killed".
 *
 * The indices below describe the layout above directly, so the builder and
 * sigreturn() read the same table and a miscount is visible.
 */
/*
 * THE FRAME, AND THE HANDLER'S ARGUMENTS.
 *
 * 4.3BSD calls a handler as handler(sig, code, scp) -- three arguments, the
 * third a pointer to a struct sigcontext it can read to find out what the
 * interrupted program was doing.  This port called it as handler(sig): one
 * argument, no code, and no way for a handler to learn where the fault was.
 * That is the difference between a handler that can report and one that can
 * only count.
 *
 * The first three words of the frame ARE the arguments, because the handler
 * is entered with esp pointing at the frame (its callee-side argument 1 is
 * at 8(%ebp), which is base+0).  The sigcontext follows immediately, and
 * sf_scp points at it, so one copyin in sigreturn() covers the whole thing.
 *
 *	base+0   sf_signum	sig			 handler arg 1
 *	base+4   sf_code	u_code for SIGILL/SIGFPE, else 0   arg 2
 *	base+8   sf_scp		address of the sigcontext	 arg 3
 *	base+12  sc_onstack
 *	base+16  sc_mask
 *	base+20  sc_edi		(sc_esi, sc_ebp, sc_ebx follow)
 *	base+32  sc_edx
 *	base+36  sc_ecx
 *	base+40  sc_eax
 *	base+44  sc_eip
 *	base+48  sc_eflags
 *	base+52  sc_esp
 *	base+56  trampoline word 0
 *	base+60  trampoline word 1
 *	base+64  x87 image present (1 if the 27 words below are valid)
 *	base+68  the 108-byte x87 image, fnsave format
 *
 * The x87 image is the one thing 4.3BSD did NOT put in a signal frame,
 * because the VAX signal frame did not carry FP registers either and the
 * port inherited that.  On this machine it has to be here: the handler
 * runs with the interrupted process's own FPU, and without a saved copy
 * a handler that computes in floating point destroys the interrupted
 * expression.  It sits AFTER the trampoline so that every offset the
 * assembly uses, and every word a handler can already see through the
 * sigcontext, is unchanged.
 *
 * SIGF_SCO is where the sigcontext starts; every other index is expressed
 * from it so the table and struct sigcontext (sys/signal.h) cannot drift.
 * The header's field order is this order, deliberately.
 *
 * A handler declared the old way -- `void h(int sig)' -- still works: it
 * ignores arguments it does not name, and the first one is still the
 * signal number.  What is gained is the two it used to not have.
 */
#define	SIGF_SIGNO	0	/* base+0  signo: handler arg 1 */
#define	SIGF_SCODE	1	/* base+4  code:  handler arg 2 */
#define	SIGF_SCP	2	/* base+8  &sigcontext: arg 3 */
#define	SIGF_SCO	3	/* base+12 the sigcontext itself */
#define	SIGF_ONSTACK	(SIGF_SCO + 0)
#define	SIGF_MASK	(SIGF_SCO + 1)
#define	SIGF_EDI	(SIGF_SCO + 2)	/* edi esi ebp ebx edx ecx eax */
#define	SIGF_REGS	7
#define	SIGF_EIP	(SIGF_SCO + 9)
#define	SIGF_EFL	(SIGF_SCO + 10)
#define	SIGF_ESP	(SIGF_SCO + 11)
#define	SIGF_CODE	(SIGF_SCO + 12)	/* the trampoline, 2 words */
#define	SIGF_FPFLAG	(SIGF_SCO + 14)	/* 1 if SIGF_FPSAVE is valid */
#define	SIGF_FPSAVE	(SIGF_SCO + 15)	/* 27 words: the x87 image */
#define	SIGF_FPN	27		/* words of a fnsave image */
#define	SIGF_WORDS	(SIGF_FPSAVE + SIGF_FPN)
#define	SIGF_BYTES	(SIGF_WORDS * 4)
#define	SIGF_SCCONST	12	/* words in struct sigcontext */
#define	SIGCODE_WORDS	2	/* movl $103,%eax; int $0x80 */

/*
 * The trampoline, as machine code:
 *
 *	B8 67 00 00 00	movl	$103,%eax	; sigreturn is syscall 103
 *	CD 80		int	$0x80
 *
 * Seven bytes, padded to two words.  The bytes matter more than the words
 * and the split does not fall on a word boundary -- the immediate is four
 * bytes after a one-byte opcode, so `int $0x80' starts four bytes into the
 * second word.  Writing this as { 0x67b8, 0x80cd } gives the bytes
 * B8 67 00 00 CD 80 00 00, which is "movl $0xcd000067,%eax": the first
 * version of this was wrong exactly that way, and the machine answered with
 * a page fault at 0xcd000067.
 */
int	sigcode[SIGCODE_WORDS] = { 0x000067b8, 0x0080cd00 };

/*
 * sigstate_out / sigstate_in -- carry the delivery scratch across a switch.
 *
 *	THE GLOBALS BELOW ARE ONE PROCESS'S AT A TIME, NOT THE MACHINE'S.
 *	locore.s's sigdispatch reads _sig_eip, _sig_esp, _sig_received and
 *	_sig_returning directly, so they cannot simply become fields of u --
 *	the assembly would have to compute struct offsets.  Instead they stay
 *	globals and are swapped, exactly as `u' itself is: the outgoing
 *	process's values go into u.u_sig* before u is replaced, and the
 *	incoming process's come back out after.
 *
 *	Negative test, for the record: with these globals left shared, two
 *	processes each with a SIGALRM handler in flight meant the second
 *	sigreturn() saw sig_inflight == 0, took the "no signal in flight"
 *	early return, and restored only the mask -- so its process resumed at
 *	the trampoline with the interrupted pc and esp lost.  The parent woke
 *	from sleep(1) and the child never did.
 */
extern int sig_eip, sig_esp, sig_eflags;
extern int ptrace_pending, ptrace_eip, ptrace_usp, ptrace_eflags;
extern int sig_received, sig_returning, sig_inflight;
extern int sigret_frame[7];

void
sigstate_out()
{

	u.u_sigeip = sig_eip;
	u.u_sigesp = sig_esp;
	u.u_sigefl = sig_eflags;
	u.u_sigrecd = sig_received;
	u.u_sigret = sig_returning;
	u.u_siginf = sig_inflight;
	u.u_sigrf[0] = sigret_frame[0];
	u.u_sigrf[1] = sigret_frame[1];
	u.u_sigrf[2] = sigret_frame[2];
	u.u_sigrf[3] = sigret_frame[3];
	u.u_sigrf[4] = sigret_frame[4];
	u.u_sigrf[5] = sigret_frame[5];
	u.u_sigrf[6] = sigret_frame[6];
	/*
	 *	And the ptrace scratch, for exactly the reason above it.  This
	 *	function is the one place a process's switch-scratch is saved,
	 *	and the ptrace frame the assembly applies at the iret is a
	 *	global of the same kind.
	 */
	u.u_ptracepend = ptrace_pending;
	u.u_ptraceeip = ptrace_eip;
	u.u_ptraceusp = ptrace_usp;
	u.u_ptraceefl = ptrace_eflags;
	/*
	 *	And the exec scratch, which is the same kind of global and was
	 *	the one still missing.  See h/user.h: it was safe by ordering,
	 *	not by construction.
	 */
	{
		extern int exec_pending, exec_eip, exec_usp, exec_eflags;

		u.u_execpend = exec_pending;
		u.u_execeip = exec_eip;
		u.u_execusp = exec_usp;
		u.u_execefl = exec_eflags;
	}
}

void
sigstate_in()
{

	ptrace_pending = u.u_ptracepend;
	ptrace_eip = u.u_ptraceeip;
	ptrace_usp = u.u_ptraceusp;
	ptrace_eflags = u.u_ptraceefl;
	{
		extern int exec_pending, exec_eip, exec_usp, exec_eflags;

		exec_pending = u.u_execpend;
		exec_eip = u.u_execeip;
		exec_usp = u.u_execusp;
		exec_eflags = u.u_execefl;
	}
	sig_eip = u.u_sigeip;
	sig_esp = u.u_sigesp;
	sig_eflags = u.u_sigefl;
	sig_received = u.u_sigrecd;
	sig_returning = u.u_sigret;
	sig_inflight = u.u_siginf;
	sigret_frame[0] = u.u_sigrf[0];
	sigret_frame[1] = u.u_sigrf[1];
	sigret_frame[2] = u.u_sigrf[2];
	sigret_frame[3] = u.u_sigrf[3];
	sigret_frame[4] = u.u_sigrf[4];
	sigret_frame[5] = u.u_sigrf[5];
	sigret_frame[6] = u.u_sigrf[6];
}

/*
 * sigstate_clear -- a process that cannot have a handler in flight.
 *
 *	A forked child, a freshly primed kernel process and an exec'd image
 *	all start with no frame built and none expected.  Without this a
 *	child forked from inside a handler would inherit a non-zero
 *	sig_inflight and its first sigreturn would try to restore a frame
 *	that belongs to the parent's handler.
 */
void
sigstate_clear(up)
	register struct user *up;
{

	up->u_sigeip = 0;
	up->u_sigesp = 0;
	up->u_sigefl = 0;
	up->u_sigrecd = 0;
	up->u_sigret = 0;
	up->u_siginf = 0;
	up->u_sigrf[0] = 0;
	up->u_sigrf[1] = 0;
	up->u_sigrf[2] = 0;
	up->u_sigrf[3] = 0;
	up->u_sigrf[4] = 0;
	up->u_sigrf[5] = 0;
	up->u_sigrf[6] = 0;
	/*
	 *	A new process has no frame to apply.  Without this, a child
	 *	forked while its parent was stopped for a debugger could begin
	 *	life with u_ptracepend = 1 and have its first return to user
	 *	mode jump to the parent's resume address.
	 */
	up->u_ptracepend = 0;
	up->u_ptraceeip = 0;
	up->u_ptraceusp = 0;
	up->u_ptraceefl = 0;
}

/*
 * Where to resume the interrupted process, for the assembly return path --
 * the same arrangement exec uses, so the iret's operands are written in one
 * place (locore.s) rather than from C.
 */
int	sig_eip;
int	sig_esp;

/*
 * A handler is in flight: sigreturn() is expected, and the mask is to be
 * restored when it arrives.  Set by sendsig(), cleared by sigreturn().
 */
int	sig_received;
int	sig_returning;

/*
 * sig_inflight -- how many handlers are running, so how many sigreturns are
 * owed.
 *
 * Separate from sig_received on purpose.  sig_received means "a handler frame
 * has been built and not yet entered"; _sigdispatch clears it the moment it
 * applies the frame, because applying it twice is the bug that corrupted an
 * idle shell: 4.3BSD's update(8) installs sync() -- a blocking syscall -- as
 * its SIGALRM handler, so the handler's own syscall produced another return
 * to user mode, which re-applied the frame and jumped back to the handler's
 * entry.  A handler that never makes a syscall never noticed.
 *
 * So sigreturn() asks this instead.  It is a COUNT and not a boolean because
 * handlers nest: increment on delivery, decrement on return, and the guard in
 * sigreturn() is `== 0'.  When it was a boolean the inner return cleared it
 * and the outer return restored only the mask -- see signest.
 */
int	sig_inflight;

/*
 * The context sigreturn() is restoring, in pusha order -- edi esi ebp ebx
 * edx ecx eax.  locore.s copies these into the return frame; doing it here
 * rather than there keeps the offsets in one place.
 */
int	sigret_frame[7];
int	sig_eflags;

/*
 * sendsig -- act on whatever is pending, on the way back to user mode.
 *
 * Called from userret(), the only place it can be done: the process is
 * about to return to its own context, so eip and esp are known and a fatal
 * signal must leave the kernel cleanly rather than half-way through a
 * syscall.
 *
 * Returns 1 if a handler was entered, 0 otherwise.
 */
/*
 * sendsig is this machine's.  It builds the handler frame out of this machine's trap frame in
 *	u.u_pcb, and 4.3BSD's sendsig has no pcb to read -- its frame is the
 *	VAX's, built in vax/machdep.c.  So the function is i386's.
 *
 *	Guarded, not rewritten: under a VAX build it is not compiled, which
 *	is what 4.3BSD does with the equivalent body.
 */
#if defined(i386)
sendsig()
{
	register struct proc *p = u.u_procp;
	register int sig, bit;
	int frame[SIGF_WORDS];
	int sp, tramp, oldmask;

	/*
	 * Masked signals wait.  SIGKILL and SIGSTOP cannot be masked --
	 * psignal() clears them -- so this cannot make a process unkillable.
	 */
	bit = p->p_sig & ~p->p_sigmask;
	if (bit == 0)
		return (0);
	for (sig = 1; sig < NSIG; sig++)
		if (bit & sigmask(sig))
			break;
	if (sig >= NSIG) {
		p->p_sig = 0;
		return (0);
	}
	p->p_sig &= ~sigmask(sig);
	p->p_cursig = sig;

	if (p->p_sigignore & sigmask(sig))
		return (0);
	if ((p->p_sigcatch & sigmask(sig)) == 0 && sigignored(sig))
		return (0);

	/*
	 * A signal with no handler: 4.3BSD's default action, which for the
	 * fatal ones is to die.  exit() does not return.
	 */
	if ((p->p_sigcatch & sigmask(sig)) == 0) {
		/*
		 * Don't take default actions on system processes.
		 *
		 * 4.3BSD's words, and 4.3BSD's rule, from issig()
		 * (sys/kern_sig.c: "if (p->p_ppid == 0) break;"): a
		 * process whose parent is process 0 -- init, and anything
		 * else the kernel starts -- is not killed by a default
		 * action.  It is how init survives a ^C typed at the
		 * console, and without it the first ^C after gsignal()
		 * started working killed init and took the machine with it.
		 *
		 * SIGKILL is exempt: psignal() clears it from the mask and
		 * a process must always be killable, which is the same
		 * exception 4.3BSD makes by clearing the mask rather than by
		 * this test.
		 */
		if (p->p_ppid == 0 && sig != SIGKILL) {
			p->p_sig &= ~sigmask(sig);
			return (0);
		}
		/*
		 * THE STOP SIGNALS.
		 *
		 * Until this existed SIGSTOP and its three relatives were
		 * dropped here: not fatal and not ignored, so they fell
		 * through to `return (0)' and the process carried on.  Every
		 * process on the machine was un-stoppable, and tty.c's
		 * SIGTTIN, SIGTTOU and SIGTSTP signals were decorative -- the
		 * driver sent them and the kernel discarded them.
		 *
		 * 4.3BSD takes the stop in issig(), the scan that runs before
		 * psig().  This kernel has no issig, and sendsig() is the one
		 * place that acts on a pending signal, so the stop lives here.
		 */
		switch (sig) {

		case SIGTSTP:
		case SIGTTIN:
		case SIGTTOU:
			/*
			 * 4.3BSD's rule, and it is not a bug: a child of init
			 * is not stopped by a signal from the keyboard.  If
			 * init's own child froze, the foreground job would
			 * never finish and init has no `fg' to type.  It dies
			 * instead, which init notices.
			 */
			if (p->p_ppid == 1) {
				p->p_sig &= ~sigmask(sig);
				psignal(p, SIGKILL);
				return (0);
			}
			/* fall into ... */

		case SIGSTOP:
			/*
			 * A traced process never reaches here -- ptracestop()
			 * consumed the signal and stopped it first -- but the
			 * test is kept so the trace path stays authoritative
			 * if the order ever changes.
			 */
			if (p->p_flag & STRC)
				break;
			/*
			 * A vfork child shares its parent's address space
			 * and its parent is suspended waiting for it; if it
			 * stopped, neither could continue.
			 */
			if (p->p_flag & SVFORK) {
				p->p_sig &= ~sigmask(sig);
				break;
			}
			psignal(p->p_pptr, SIGCHLD);
			{
				extern swtch();

				stop(p);
				swtch();
			}
			/*
			 * Resumed.  Stopping and continuing are the whole of
			 * it, so there is nothing left to deliver.  A signal
			 * that arrived while stopped (a SIGKILL, or another
			 * stop) is still in p_sig and is acted on at the next
			 * return to user mode.
			 */
			p->p_cursig = 0;
			return (0);

		case SIGCONT:
		case SIGCHLD:
		case SIGURG:
		case SIGIO:
		case SIGWINCH:
			/*
			 * Default action: ignore.  SIGCONT's real work --
			 * clearing the stop bits and resuming a stopped
			 * process -- is psignal()'s, already done.
			 */
			return (0);
		}
		if (sigfatal(sig)) {
			extern exit();
			extern int core();

			/*
			 * A core dump, for the signals whose default action
			 * is to dump one.  4.3BSD adds 0200 to the exit
			 * status to say "and there is a core", which is what
			 * wait() reports through w_coredump.
			 *
			 * core() answers 0 for every reason a dump does not
			 * happen -- a setuid program, a limit of zero, no
			 * room -- and the process dies anyway.  A crash that
			 * cannot be dumped is still a crash.
			 */
			if (sig == SIGQUIT || sig == SIGILL || sig == SIGTRAP
			    || sig == SIGIOT || sig == SIGEMT || sig == SIGFPE
			    || sig == SIGBUS || sig == SIGSEGV || sig == SIGSYS)
				if (core())
					sig += 0200;
			exit(sig);
			/* NOTREACHED */
		}
		return (0);
	}

	/*
	 * A handler.  Build the frame just below the interrupted stack
	 * pointer, leaving four bytes for the return address the handler
	 * will pop.
	 *
	 * The interrupted registers are the ones the syscall entry saved:
	 * the pcb holds eip, eflags, esp and the callee-saved set, and the
	 * caller-saved ones (eax, ecx, edx) are whatever the syscall left,
	 * which is what a C caller expects anyway -- a syscall's results go
	 * back in exactly those.
	 */
	sp = u.u_pcb.pcb_esp - SIGF_BYTES - 4;
	/*
	 * A signal installed with SV_ONSTACK is taken on the alternate stack
	 * the program named with sigstack(2), not on the stack the handler
	 * is meant to survive the loss of.  That is the whole point of
	 * sigstack: catching SIGSEGV to report and exit cannot be done on
	 * the stack that just overflowed.
	 *
	 *	u_onstack is the guard against taking a second such signal on
	 *	the same stack, which would run the handler over its own frame.
	 *	4.3BSD keeps it in the sigcontext and restores it on return
	 *	(machdep.c:355 and :438); here it is a word of the frame.
	 */
	if (!u.u_onstack && (u.u_sigonstack & sigmask(sig)) &&
	    u.u_sigsp != 0)
		sp = (int)u.u_sigsp - SIGF_BYTES - 4;
	tramp = sp + 4 + SIGF_CODE * 4;	/* the trampoline, inside the frame */

	/*
	 * The three arguments, in the words the handler reads them from.
	 * sf_code is upstream's: the trap's "code", which only SIGILL and
	 * SIGFPE carry, and which is consumed by being delivered.
	 */
	frame[SIGF_SIGNO] = sig;
	if (sig == SIGILL || sig == SIGFPE) {
		frame[SIGF_SCODE] = u.u_code;
		u.u_code = 0;
	} else
		frame[SIGF_SCODE] = 0;
	frame[SIGF_SCP] = sp + 4 + SIGF_SCO * 4;

	/*
	 * The sigcontext, in the order struct sigcontext declares it.
	 *
	 * ecx and edx come from the pcb now.  They used to be a zero and
	 * u_r.r_val2 -- approximations written when the pcb did not save
	 * them; saveuframe() saves both since ptrace needed them, so a
	 * handler that inspects its interrupted registers gets the truth.
	 */
	/*
	 *	Which mask the handler's sigreturn restores.
	 *
	 *	Normally the one in force when the signal was taken.  After a
	 *	sigpause(2) it is the mask the process had BEFORE the pause:
	 *	that is the whole reason SOMASK exists.  Without it the frame
	 *	records the *unblocked* mask sigpause installed, sigreturn
	 *	puts that back, and the signal the pause was waiting for stays
	 *	unblocked -- recreating the window sigpause(2) exists to
	 *	close.
	 *
	 *	u_oldmask is written by sigpause() and must NOT be overwritten
	 *	here in that case, which is why the test is on the flag.
	 */
	if (p->p_flag & SOMASK) {
		oldmask = u.u_oldmask;
		p->p_flag &= ~SOMASK;
	} else
		oldmask = p->p_sigmask;
	frame[SIGF_ONSTACK] = u.u_onstack;
	frame[SIGF_MASK] = oldmask;
	frame[SIGF_EDI + 0] = u.u_pcb.pcb_edi;
	frame[SIGF_EDI + 1] = u.u_pcb.pcb_esi;
	frame[SIGF_EDI + 2] = u.u_pcb.pcb_ebp;
	frame[SIGF_EDI + 3] = u.u_pcb.pcb_ebx;
	frame[SIGF_EDI + 4] = u.u_pcb.pcb_edx;
	frame[SIGF_EDI + 5] = u.u_pcb.pcb_ecx;
	frame[SIGF_EDI + 6] = u.u_pcb.pcb_eax;
	frame[SIGF_EIP] = u.u_pcb.pcb_eip;
	frame[SIGF_EFL] = u.u_pcb.pcb_eflags;
	frame[SIGF_ESP] = u.u_pcb.pcb_esp;
	frame[SIGF_CODE + 0] = sigcode[0];
	frame[SIGF_CODE + 1] = sigcode[1];
	if ((u.u_sigonstack & sigmask(sig)) && u.u_sigsp != 0)
		u.u_onstack = 1;

	/*
	 *	The x87 state the handler is about to be given.
	 *
	 *	fpu_flush() puts the live state into u_fpsave and arms TS, so
	 *	after this the handler's first x87 instruction reloads exactly
	 *	what the interrupted code was using -- which is the behaviour
	 *	POSIX describes, and the reason the handler can compute in
	 *	floating point at all.
	 *
	 *	The copy into the frame is what makes it recoverable: whatever
	 *	the handler does to the control word and the register stack,
	 *	sigreturn() puts these 108 bytes back.  Without them a handler
	 *	that did float work silently destroyed the interrupted
	 *	expression, and an expression spanning a signal was garbage.
	 */
	{
		extern void fpu_flush();
		register int i;

		fpu_flush();
		frame[SIGF_FPFLAG] = u.u_fpsaved;
		if (u.u_fpsaved)
			for (i = 0; i < SIGF_FPN; i++)
				frame[SIGF_FPSAVE + i] = u.u_fpsave[i];
	}

	/*
	 *	The frame's pages first, for exec_stack's reason (kern_exec.c)
	 *	and one it did not share until the stack could be limited:
	 *
	 *	  A kernel write to an ABSENT user page is a panic, not a
	 *	  fault.  copyin()/copyout() check the range with useracc(),
	 *	  which answers "inside the window" -- it cannot answer "the
	 *	  frame is present", because nothing is present until it is
	 *	  demanded.
	 *
	 *	Measured: a child that overran RLIMIT_STACK faulted below the
	 *	limit, got SIGSEGV as it should, and the kernel then tried to
	 *	write the signal frame onto the absent page underneath and
	 *	panicked with `trap: page fault, cr2 23efdcc' -- a kernel-mode
	 *	fault on a user address, which this machine treats as fatal.
	 *
	 *	The delivery is the kernel's, not the program's stack growth,
	 *	so it is demanded here and not charged to the limit: a program
	 *	that has used its stack allowance still has to be killable by
	 *	SIGSEGV, and the handler still has to be entered.
	 */
	{
		extern int pmap_demand();
		register int a;

		for (a = sp & ~(NBPG - 1); a < sp + 4 + SIGF_BYTES;
		    a += NBPG)
			if (!pmap_demand(p->p_ndx, (unsigned)a)) {
				extern exit();

				exit(sig);
				return (0);
			}
	}

	/*
	 * The frame goes to user memory, so it goes through copyout and not
	 * a store: an esp the process corrupted would otherwise let it write
	 * into the kernel.
	 */
	if (copyout((caddr_t)&frame[0], (caddr_t)(sp + 4), SIGF_BYTES) ||
	    copyout((caddr_t)&tramp, (caddr_t)sp, sizeof (tramp))) {
		/*
		 * The stack pointer is not usable.  4.3BSD kills the process
		 * here, and it is the only safe answer: the handler cannot
		 * be entered and the signal cannot be dropped.
		 */
		{
			extern exit();

			exit(sig);
		}
		return (0);
	}

	/*
	 * The mask.  4.3BSD blocks the signal being delivered, plus whatever
	 * the handler asked for in sv_mask, so a handler is not re-entered by
	 * the next one before it has finished with this one.
	 */
	/*
	 * The disposition lives in the u area, where 4.3BSD keeps it:
	 * u_signal[] holds the address and u_sigmask[] the mask the handler
	 * asked to have in force while it runs.  The port recorded only the
	 * catch bit, so a signal could be marked caught with nowhere to jump
	 * to.
	 */
	if ((p->p_flag & SOMASK) == 0)
		u.u_oldmask = p->p_sigmask;
	p->p_sigmask |= sigmask(sig);
	p->p_sigmask |= u.u_sigmask[sig];

	sig_eip = (int)u.u_signal[sig];
	sig_esp = sp;
	sig_received = 1;
	/*
	 *	A DEPTH, not a flag.  Handlers nest: a handler that signals
	 *	itself, or is signalled while it runs, gets a second frame
	 *	built below the first.  As a boolean this was cleared by the
	 *	inner return, and the outer return then took the "nothing in
	 *	flight" branch -- restoring only the mask and leaving the
	 *	outer handler's interrupted pc and esp unrestored.  The iret
	 *	went back into the trampoline, whose bytes after `int $0x80'
	 *	are two zeros: `add %al,(%eax)', faulting on address 0.
	 *
	 *	Measured by signest before this changed:
	 *
	 *		page fault at pc 27fff41
	 *		address 0, pid 6 (init) killed
	 *		eax 0
	 */
	sig_inflight++;
	return (1);
}
#endif /* i386 */


/*
 * sigreturn -- restore the context a handler interrupted.
 *
 * The frame was built by sendsig(); the user stack pointer at entry points
 * at its signo word, because the handler returned through the trampoline.
 * Everything here is read from user memory with copyin, so a process that
 * scribbled on its own stack gets EFAULT rather than a kernel that trusts it.
 */
/*
 * sigreturn is this machine's.  Same: it restores from this machine's trap frame.  4.3BSD's
 *	sigreturn is vax/machdep.c's.
 *
 *	Guarded, not rewritten: under a VAX build it is not compiled, which
 *	is what 4.3BSD does with the equivalent body.
 */
#if defined(i386)
sigreturn()
{
	register struct proc *p = u.u_procp;
	int frame[SIGF_WORDS];
	int base;

	if (sig_inflight == 0) {
		/*
		 * A sigreturn with no signal in flight is either a bug in a
		 * program's stack or a deliberate probe.  Either way the only
		 * thing to restore is the sigmask, and 4.3BSD does exactly
		 * that much.
		 */
		p->p_sigmask = u.u_oldmask;
		return;
	}
	sig_received = 0;
	/*
	 *	One level of nesting unwound.  The guard above is `== 0',
	 *	so an outer handler still finds its own frame at pcb_esp --
	 *	the *next* frame down is at a higher address, which is what
	 *	the user stack being pushed downward means.
	 */
	sig_inflight--;

	base = u.u_pcb.pcb_esp;
	if (copyin((caddr_t)base, (caddr_t)&frame[0], SIGF_BYTES)) {
		u.u_error = EFAULT;
		return;
	}

	/*
	 * The mask goes back to the one the sigcontext recorded, which is
	 * what makes a handler able to take its own signal again -- and
	 * reading it from the frame rather than from u_oldmask means a
	 * handler that deliberately edited sc_mask is honoured, which is
	 * what having a sigcontext is FOR.  u_oldmask is the same value and
	 * stays set, because sigpause() and the SOMASK path use it.
	 */
	p->p_sigmask = frame[SIGF_MASK];

	/*
	 * Back into the frame register, in pusha order.  All seven general
	 * registers come back, not only the callee-saved ones: the handler
	 * was entered from a syscall boundary, so the caller-saved registers
	 * belong to the code that was interrupted, not to the syscall.
	 */
	sigret_frame[0] = frame[SIGF_EDI + 0];	/* edi */
	sigret_frame[1] = frame[SIGF_EDI + 1];	/* esi */
	sigret_frame[2] = frame[SIGF_EDI + 2];	/* ebp */
	sigret_frame[3] = frame[SIGF_EDI + 3];	/* ebx */
	sigret_frame[4] = frame[SIGF_EDI + 4];	/* edx */
	sigret_frame[5] = frame[SIGF_EDI + 5];	/* ecx */
	sigret_frame[6] = frame[SIGF_EDI + 6];	/* eax */

	sig_eip = frame[SIGF_EIP];
	sig_eflags = frame[SIGF_EFL];
	sig_esp = frame[SIGF_ESP];
	u.u_onstack = frame[SIGF_ONSTACK];

	/*
	 *	The interrupted x87 state, back where the interrupted code will
	 *	find it.  The handler's own floating point is discarded first:
	 *	fpu_live = 0 says "these registers are nobody's", so a later
	 *	flush can never save them over the process's real state.
	 *
	 *	The reload is lazy, like every other FPU boundary in this
	 *	kernel: u_fpsave holds the state and TS is armed, so the next
	 *	x87 instruction of the interrupted code restores it.
	 */
	{
		extern int fpu_live;
		extern int fpu_setts();
		register int i;

		fpu_live = 0;
		if (frame[SIGF_FPFLAG]) {
			for (i = 0; i < SIGF_FPN; i++)
				u.u_fpsave[i] = frame[SIGF_FPSAVE + i];
			u.u_fpsaved = 1;
		} else
			u.u_fpsaved = 0;
		(void)fpu_setts();
	}

	(void) base;
	sig_returning = 1;
}
#endif /* i386 */


/*
 * sigpause -- give up the processor until a signal arrives.
 *
 * sleep(3) is built on this: it blocks SIGALRM, arms the interval timer,
 * and calls sigpause() with a mask that unblocks it.  When the timer fires,
 * the process wakes here, the mask goes back to what it was, and the signal
 * is delivered on the way out to user mode -- which is the handler that
 * sets sleep()'s flag.
 *
 * The loop condition is p_sig rather than a forever-sleep as upstream has
 * it.  Upstream can sleep unconditionally because psig() reaches into the
 * u area from inside sleep(); here signals are delivered in userret(), so
 * this has to return for the delivery to happen at all.
 *
 * The mask is left as sigpause set it, deliberately.  Restoring it here
 * would put back the very block that sigpause was called to lift, and the
 * signal would then be masked when sendsig() looked -- which is exactly what
 * happened: the alarm fired, the process woke, the mask came back, and
 * sleep() spun for ever with SIGALRM pending and undeliverable.  sendsig()
 * saves the mask it finds and sigreturn() restores it after the handler, so
 * the caller's own `sigsetmask(omask)' in sleep() is what finally puts the
 * original mask back.
 */
/*
 * sigpauseable -- is there a pending signal sigpause(2) should return for?
 *
 *	A signal the pause still blocks, or one the process is ignoring, is
 *	not a reason to stop pausing: the process would return to user mode
 *	with nothing to do and no handler to run.
 */
int
sigpauseable(p)
	register struct proc *p;
{

	return ((p->p_sig & ~p->p_sigmask & ~p->p_sigignore) != 0);
}

sigpause()
{
	register struct a {
		int	mask;
	} *uap = (struct a *)u.u_ap;
	register struct proc *p = u.u_procp;

	/*
	 *	4.3BSD's sigpause, and the three things it needs that this
	 *	port did not have.
	 *
	 *	1. SOMASK.  The mask to restore after the handler is the one
	 *	in force NOW, not the one the pause installs.  It is saved in
	 *	u_oldmask and marked with SOMASK; sendsig() then puts it in
	 *	the handler's sigcontext and clears the flag.  Without this
	 *	the handler's sigreturn restored the *unblocked* pause mask
	 *	and the window sigpause exists to close was open again.
	 *
	 *	2. SLEEP UNTIL AN ACTIONABLE SIGNAL, not until any signal is
	 *	pending.  `while (p->p_sig == 0)' returns at once for a
	 *	signal this pause still blocks, or one the process ignores:
	 *	the process does not pause, and a program using sigpause to
	 *	wait for an alarm spins instead.  sigpauseable() is the same
	 *	question psig() asks, asked without consuming anything.
	 *
	 *	3. -1/EINTR.  Upstream never returns -- issig() longjmps out
	 *	of the sleep -- so the value comes from the syscall
	 *	convention.  A pause interrupted by a signal is EINTR, and
	 *	always was; returning 0 makes `while (sigpause(m) == 0)' in
	 *	caller code spin.
	 *
	 *	cantmask: SIGKILL and SIGSTOP cannot be blocked, and neither
	 *	can SIGCONT -- an unblockable resume is the other half of
	 *	saying that a stop cannot be blocked.
	 */
	u.u_oldmask = p->p_sigmask;
	p->p_flag |= SOMASK;
	p->p_sigmask = uap->mask &
	    ~(sigmask(SIGKILL) | sigmask(SIGSTOP) | sigmask(SIGCONT));
	while (!sigpauseable(p))
		sleep((caddr_t)p, PSLEP);
	u.u_error = EINTR;
	u.u_r.r_val1 = -1;
}

/*
 * kill -- send a signal to a process or a group.
 *
 * 4.3BSD's rules: a non-root process may signal only processes of its own
 * uid; pid > 0 is one process, pid == 0 the caller's group, pid < 0 the
 * group -pid, and pid == -1 every process the caller may signal.  Signal 0
 * is the "is it alive" test and grants nothing.
 *
 * The broadcast case is not a loop over allproc here, it is killpg1() --
 * see below for why that distinction matters.
 */
kill()
{
	register struct a {
		int	pid;
		int	signo;
	} *uap = (struct a *)u.u_ap;
	register struct proc *p;

	if (uap->signo < 0 || uap->signo > NSIG) {
		u.u_error = EINVAL;
		return;
	}
	if (uap->pid > 0) {
		/* kill single process */
		p = pfind(uap->pid);
		if (p == 0) {
			u.u_error = ESRCH;
			return;
		}
		if (u.u_uid && u.u_uid != p->p_uid)
			u.u_error = EPERM;
		else if (uap->signo)
			psignal(p, uap->signo);
		return;
	}
	switch (uap->pid) {
	case -1:		/* broadcast signal */
		u.u_error = killpg1(uap->signo, 0, 1);
		break;
	case 0:			/* signal own process group */
		u.u_error = killpg1(uap->signo, 0, 0);
		break;
	default:		/* negative explicit process group */
		u.u_error = killpg1(uap->signo, -uap->pid, 0);
		break;
	}
	return;
}

/*
 * killpg -- send a signal to a named process group, by the group's number.
 *
 *	4.3BSD's (kern_sig.c:230), and a thin wrapper for a reason: kill()
 *	reaches the same code through three different shapes of its pid
 *	argument, and this reaches it through an explicit group number.  The
 *	range check on the signal is killpg()'s own -- killpg1() trusts what
 *	it is given, and kill() checks before calling it.
 *
 *	It is worth having even though nothing on the medium calls it yet:
 *	it is how a process signals its own group without knowing its
 *	number, which is what a shell does when it wants to interrupt the
 *	jobs it started.  With this unwired, the call returned EINVAL from
 *	the syscall dispatcher with nothing to say why.
 */
/*
 * sigstack -- get or set the alternate stack that marked signals are taken
 * on.
 *
 *	4.3BSD's (kern_sig.c:169), unchanged.  The structure lives in the u
 *	area, so this is a copyin/copyout pair and nothing else; what makes
 *	it useful is sendsig(), which places the handler's frame at u_sigsp
 *	when the signal was installed with SV_ONSTACK.
 *
 *	A program wants this for the signals that mean its own stack is
 *	gone -- catching SIGSEGV to report and exit is impossible on the
 *	stack that just overflowed.
 */
sigstack()
{
	register struct a {
		struct sigstack *nss;
		struct sigstack *oss;
	} *uap = (struct a *)u.u_ap;
	struct sigstack ss;

	if (uap->oss) {
		u.u_error = copyout((caddr_t)&u.u_sigstack,
		    (caddr_t)uap->oss, sizeof (struct sigstack));
		if (u.u_error)
			return;
	}
	if (uap->nss) {
		u.u_error = copyin((caddr_t)uap->nss, (caddr_t)&ss,
		    sizeof (ss));
		if (u.u_error == 0)
			u.u_sigstack = ss;
	}
}

killpg()
{
	register struct a {
		int	pgrp;
		int	signo;
	} *uap = (struct a *)u.u_ap;

	if (uap->signo < 0 || uap->signo > NSIG) {
		u.u_error = EINVAL;
		return;
	}
	u.u_error = killpg1(uap->signo, uap->pgrp, 0);
}

/*
 * Send a signal to a process group, or to every process at all.
 *
 * The exclusions in the second clause are 4.3BSD's and each carries weight:
 *
 *	p->p_ppid == 0		process 0 has no parent; it is the kernel's
 *				own process and killing it stops the machine
 *	p->p_flag&SSYS		swapper and pager processes
 *	all && p == u.u_procp	**the sender itself**
 *
 * That last one is not a detail.  init's shutdown() does
 * `kill(-1, SIGTERM)' and later `kill(-1, SIGKILL)'; without the exclusion
 * init signals itself, and the SIGKILL ends the boot with "exit status 9"
 * -- SIGKILL -- the moment it starts.  That is exactly what happened: init
 * loaded, ran its first few syscalls, reached shutdown() and died, so
 * /etc/rc never ran and nothing appeared on the console.  HISTORY has it.
 *
 * This is upstream's function, restored; the port had replaced it with a
 * bare loop over allproc that kept none of the exclusions.
 */
killpg1(signo, pgrp, all)
	int signo, pgrp, all;
{
	register struct proc *p;
	int f, error = 0;

	if (!all && pgrp == 0) {
		/*
		 * Zero process id means send to my process group.
		 */
		pgrp = u.u_procp->p_pgrp;
		if (pgrp == 0)
			return (ESRCH);
	}
	for (f = 0, p = allproc; p != NULL; p = p->p_nxt) {
		if ((p->p_pgrp != pgrp && !all) || p->p_ppid == 0 ||
		    (p->p_flag&SSYS) || (all && p == u.u_procp))
			continue;
		if (u.u_uid != 0 && u.u_uid != p->p_uid &&
		    (signo != SIGCONT || !inferior(p))) {
			if (!all)
				error = EPERM;
			continue;
		}
		f++;
		if (signo)
			psignal(p, signo);
	}
	return (error ? error : (f == 0 ? ESRCH : 0));
}

/*
 * sigvec -- install a handler, or SIG_IGN, or SIG_DFL.
 *
 * The handler is not called yet (see the top of this file), but installing
 * it is not a lie: the mask, the flags and the catch/ignore bit are all
 * recorded, and sendsig() documents what happens when the signal arrives.
 */
sigvec()
{
	register struct a {
		int	signo;
		struct sigvec *nsv;
		struct sigvec *osv;
	} *uap = (struct a *)u.u_ap;
	register struct proc *p = u.u_procp;
	struct sigvec nsv, osv;
	register int sig = uap->signo;

	if (sig <= 0 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) {
		u.u_error = EINVAL;
		return;
	}
	if (uap->osv) {
		if (p->p_sigignore & sigmask(sig))
			osv.sv_handler = SIG_IGN;
		else if (p->p_sigcatch & sigmask(sig))
			osv.sv_handler = u.u_signal[sig];
		else
			osv.sv_handler = SIG_DFL;
		osv.sv_mask = u.u_sigmask[sig];
		osv.sv_flags = 0;
		if (u.u_sigintr & sigmask(sig))
			osv.sv_flags |= SV_INTERRUPT;
		if (u.u_sigonstack & sigmask(sig))
			osv.sv_flags |= SV_ONSTACK;
		u.u_error = copyout((caddr_t)&osv, (caddr_t)uap->osv,
		    sizeof (osv));
		if (u.u_error)
			return;
	}
	if (uap->nsv == (struct sigvec *)0)
		return;
	u.u_error = copyin((caddr_t)uap->nsv, (caddr_t)&nsv, sizeof (nsv));
	if (u.u_error)
		return;
	/*
	 * The two flags, recorded for every disposition.
	 *
	 *	4.3BSD sets these before it looks at the handler
	 *	(kern_sig.c:99-105), and they are not decoration:
	 *
	 *	SV_INTERRUPT -> u_sigintr, which rwuio() reads to decide
	 *	between EINTR and RESTARTSYS.  This was never set here, so
	 *	u_sigintr stayed 0 and EVERY caught signal restarted the
	 *	interrupted system call instead of interrupting it -- a
	 *	program that installs a handler meaning to break out of a
	 *	read() could not, which is the whole point of the flag.
	 *
	 *	SV_ONSTACK -> u_sigonstack, honoured by sendsig() below.
	 */
	{
		register int bit = sigmask(sig);

		if (nsv.sv_flags & SV_INTERRUPT)
			u.u_sigintr |= bit;
		else
			u.u_sigintr &= ~bit;
		if (nsv.sv_flags & SV_ONSTACK)
			u.u_sigonstack |= bit;
		else
			u.u_sigonstack &= ~bit;
	}
	if (nsv.sv_handler == SIG_IGN) {
		p->p_sigignore |= sigmask(sig);
		p->p_sigcatch &= ~sigmask(sig);
		u.u_signal[sig] = SIG_IGN;
	} else if (nsv.sv_handler == SIG_DFL) {
		p->p_sigcatch &= ~sigmask(sig);
		p->p_sigignore &= ~sigmask(sig);
		u.u_signal[sig] = SIG_DFL;
	} else {
		p->p_sigcatch |= sigmask(sig);
		p->p_sigignore &= ~sigmask(sig);
		/*
		 * The address, and the mask the handler asked to have in
		 * force while it runs -- u_signal[] and u_sigmask[], which
		 * is where 4.3BSD keeps both.
		 */
		u.u_signal[sig] = nsv.sv_handler;
		u.u_sigmask[sig] = nsv.sv_mask;
	}
	/*
	 * Installing a disposition clears a signal already pending, which is
	 * 4.3BSD's behaviour and the reason "signal(SIGINT, SIG_IGN)" stops
	 * a pending interrupt from arriving afterwards.
	 */
	p->p_sig &= ~sigmask(sig);
}

/*
 * sigblock -- add signals to the mask, returning the previous mask.
 */
sigblock()
{
	register struct a {
		int	mask;
	} *uap = (struct a *)u.u_ap;
	register struct proc *p = u.u_procp;
	register int omask = p->p_sigmask;

	p->p_sigmask |= uap->mask & ~(sigmask(SIGKILL) | sigmask(SIGSTOP));
	u.u_r.r_val1 = omask;
}

/*
 * sigsetmask -- replace the mask, returning the previous one.
 */
sigsetmask()
{
	register struct a {
		int	mask;
	} *uap = (struct a *)u.u_ap;
	register struct proc *p = u.u_procp;
	register int omask = p->p_sigmask;

	p->p_sigmask =
	    uap->mask & ~(sigmask(SIGKILL) | sigmask(SIGSTOP));
	u.u_r.r_val1 = omask;
}

/*
 * gsignal -- kill() by process group, for kernel callers (logwakeup).
 */
/*
 * gsignal -- send a signal to every process in a process group.
 *
 *	4.3BSD's, verbatim (kern_sig.c:282).
 *
 *	This was a stub -- `pgid = pgid; sig = sig; return (0);`, the
 *	unused-parameter idiom -- and that single stub is why Ctrl-C did
 *	nothing on this machine.  The tty discipline does its part: ttyinput()
 *	finds `t_intrc`, flushes the queues, echoes the character and calls
 *	gsignal(tp->t_pgrp, SIGINT).  It was the last step that was missing,
 *	so ^C, ^\\ and ^Z were all silently discarded --
 *
 *	and ping loops forever with no packet count, so with no ^C there was
 *	no way to stop it.
 *
 *	The `pgrp == 0' guard is upstream's and is not merely defensive: a
 *	serial line no process has opened yet has no foreground group, and
 *	signalling group 0 would signal everything whose p_pgrp happened to
 *	be 0 -- which is the kernel's own process.
 */
gsignal(pgrp, sig)
	register int pgrp;
{
	register struct proc *p;

	if (pgrp == 0)
		return;
	for (p = allproc; p != NULL; p = p->p_nxt)
		if (p->p_pgrp == pgrp)
			psignal(p, sig);
}

/*
 * 4.3BSD's issig(), VERBATIM and unguarded.
 *
 *	It is machine-independent: nothing in it names a register, a pte
 *	or a page table.  Berkeley kept it in this shared file for both VAX
 *	and Tahoe and neither needed a branch -- the precedent this tree
 *	follows.  The port dropped it because it replaced the machinery
 *	around it (the port checks signals in trap.c), which was this port's choice and not a
 *	property of the machine; but Berkeley's own vax/trap.c and
 *	vax/machdep.c still call these, so they have to be here.
 */
issig()
{
	register struct proc *p;
	register int sig;
	int sigbits, mask;

	p = u.u_procp;
	for (;;) {
		sigbits = p->p_sig &~ p->p_sigmask;
		if ((p->p_flag&STRC) == 0)
			sigbits &= ~p->p_sigignore;
		if (p->p_flag&SVFORK)
			sigbits &= ~stopsigmask;
		if (sigbits == 0)
			break;
		sig = ffs((long)sigbits);
		mask = sigmask(sig);
		p->p_sig &= ~mask;		/* take the signal! */
		p->p_cursig = sig;
		if (p->p_flag&STRC && (p->p_flag&SVFORK) == 0) {
			/*
			 * If traced, always stop, and stay
			 * stopped until released by the parent.
			 */
			psignal(p->p_pptr, SIGCHLD);
			do {
				stop(p);
				swtch();
			} while (!procxmt() && p->p_flag&STRC);

			/*
			 * If the traced bit got turned off,
			 * then put the signal taken above back into p_sig
			 * and go back up to the top to rescan signals.
			 * This ensures that p_sig* and u_signal are consistent.
			 */
			if ((p->p_flag&STRC) == 0) {
				p->p_sig |= mask;
				continue;
			}

			/*
			 * If parent wants us to take the signal,
			 * then it will leave it in p->p_cursig;
			 * otherwise we just look for signals again.
			 */
			sig = p->p_cursig;
			if (sig == 0)
				continue;

			/*
			 * If signal is being masked put it back
			 * into p_sig and look for other signals.
			 */
			mask = sigmask(sig);
			if (p->p_sigmask & mask) {
				p->p_sig |= mask;
				continue;
			}
		}
		switch ((int)u.u_signal[sig]) {

		case SIG_DFL:
			/*
			 * Don't take default actions on system processes.
			 */
			if (p->p_ppid == 0)
				break;
			switch (sig) {

			case SIGTSTP:
			case SIGTTIN:
			case SIGTTOU:
				/*
				 * Children of init aren't allowed to stop
				 * on signals from the keyboard.
				 */
				if (p->p_pptr == &proc[1]) {
					psignal(p, SIGKILL);
					continue;
				}
				/* fall into ... */

			case SIGSTOP:
				if (p->p_flag&STRC)
					continue;
				psignal(p->p_pptr, SIGCHLD);
				stop(p);
				swtch();
				continue;

			case SIGCONT:
			case SIGCHLD:
			case SIGURG:
			case SIGIO:
			case SIGWINCH:
				/*
				 * These signals are normally not
				 * sent if the action is the default.
				 */
				continue;		/* == ignore */

			default:
				goto send;
			}
			/*NOTREACHED*/

		case SIG_HOLD:
		case SIG_IGN:
			/*
			 * Masking above should prevent us
			 * ever trying to take action on a held
			 * or ignored signal, unless process is traced.
			 */
			if ((p->p_flag&STRC) == 0)
				printf("issig\n");
			continue;

		default:
			/*
			 * This signal has an action, let
			 * psig process it.
			 */
			goto send;
		}
		/*NOTREACHED*/
	}
	/*
	 * Didn't find a signal to send.
	 */
	p->p_cursig = 0;
	return (0);

send:
	/*
	 * Let psig process the signal.
	 */
	return (sig);
}

/*
 * 4.3BSD's psig(), VERBATIM and unguarded.
 *
 *	It is machine-independent: nothing in it names a register, a pte
 *	or a page table.  Berkeley kept it in this shared file for both VAX
 *	and Tahoe and neither needed a branch -- the precedent this tree
 *	follows.  The port dropped it because it replaced the machinery
 *	around it (sendsig() does the dispatch), which was this port's choice and not a
 *	property of the machine; but Berkeley's own vax/trap.c and
 *	vax/machdep.c still call these, so they have to be here.
 */
psig()
{
	register struct proc *p = u.u_procp;
	register int sig = p->p_cursig;
	int mask = sigmask(sig), returnmask;
	register int (*action)();

	if (sig == 0)
		panic("psig");
	action = u.u_signal[sig];
	if (action != SIG_DFL) {
		if (action == SIG_IGN || (p->p_sigmask & mask))
			panic("psig action");
		u.u_error = 0;
		/*
		 * Set the new mask value and also defer further
		 * occurences of this signal (unless we're simulating
		 * the old signal facilities). 
		 *
		 * Special case: user has done a sigpause.  Here the
		 * current mask is not of interest, but rather the
		 * mask from before the sigpause is what we want restored
		 * after the signal processing is completed.
		 */
		(void) splhigh();
		if (p->p_flag & SOUSIG) {
			if (sig != SIGILL && sig != SIGTRAP) {
				u.u_signal[sig] = SIG_DFL;
				p->p_sigcatch &= ~mask;
			}
			mask = 0;
		}
		if (p->p_flag & SOMASK) {
			returnmask = u.u_oldmask;
			p->p_flag &= ~SOMASK;
		} else
			returnmask = p->p_sigmask;
		p->p_sigmask |= u.u_sigmask[sig] | mask;
		(void) spl0();
		u.u_ru.ru_nsignals++;
		sendsig(action, sig, returnmask);
		p->p_cursig = 0;
		return;
	}
	u.u_acflag |= AXSIG;
	switch (sig) {

	case SIGILL:
	case SIGIOT:
	case SIGBUS:
	case SIGQUIT:
	case SIGTRAP:
	case SIGEMT:
	case SIGFPE:
	case SIGSEGV:
	case SIGSYS:
		u.u_arg[0] = sig;
		if (core())
			sig += 0200;
	}
	exit(sig);
}

/*
 * stop -- put a traced process into the stopped state.
 *
 *	4.3BSD's, verbatim and unguarded.  It is machine-independent: it sets
 *	p_stat, clears SWTED and wakes the parent, and nothing in it touches a
 *	register or a pte -- which is exactly why Berkeley kept it in this
 *	shared file.  The port had it in sys_process.c beside the ptrace code;
 *	one definition is enough, and this is Berkeley's file for it.
 */

stop(p)
	register struct proc *p;
{

	p->p_stat = SSTOP;
	p->p_flag &= ~SWTED;
	wakeup((caddr_t)p->p_pptr);
}
