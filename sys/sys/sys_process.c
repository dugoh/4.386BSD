/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)sys_process.c	7.5 (Berkeley) 1/4/04
 */

/*
 * sys_process.c -- ptrace(2), and the tracee's half of it.
 *
 * 4.3BSD keeps this in sys/sys/sys_process.c and that is where it is here,
 * for the same reason kern_xxx.c is where it is: someone looking for
 * ptrace() should find it where 4.3BSD puts it.
 *
 * THE HANDOFF, WHICH IS THE WHOLE DESIGN.  A debugger is a process, and the
 * process it wants to look at is stopped somewhere with its registers in
 * its own pcb.  There are two ways to arrange that: let the parent reach
 * into the child's state from outside, or let the child run a little kernel
 * code of its own that reads and writes its own state.  4.3BSD does the
 * second, and this port keeps that, because the second is the one that
 * works here: the child's address space is a page table of its own, and the
 * only context in which its memory can be read and written with the
 * ordinary copyin/copyout primitives -- the ones that know about demand
 * paging and copy-on-write -- is the child's.
 *
 * So ptrace() (in the parent) puts the request in `ipc' and wakes the
 * child; the child, on its way back to user mode, calls procxmt() and
 * executes the request against itself; the parent sleeps until ipc.ip_req
 * is zero again.  The child is the one that touches its own memory.
 *
 * WHAT A DEBUGGER IS STOPPED ON.  A traced process stops for every signal,
 * not just the ones it would otherwise act on -- that is how a breakpoint
 * (int $3, vector 3) and a single-step (#DB, vector 1) become visible to
 * the debugger instead of killing the program.  The stop happens in
 * ptracestop(), called from userret() before sendsig(), so the signal is
 * still pending and unacted-on when the parent is told about it.
 *
 * THE i386 PARTS.  Two things have no VAX counterpart:
 *
 *	u.u_ar0		points at u_pcb.pcb_reg, this machine's trap frame
 *			(machine/reg.h), instead of into a VAX hardware save
 *			block.  PT_READ_U and PT_WRITE_U address the u area
 *			by offset exactly as upstream does, so `u_ar0[PC]' and
 *			the offset a debugger computes name the same word.
 *
 *	PSL_T		is EFLAGS.TF, bit 8, and it means what it means on the
 *			VAX: execute one instruction and trap.  The trap is
 *			vector 1 (#DB), which trap() turns into SIGTRAP -- and
 *			a traced process stops for SIGTRAP, so single-stepping
 *			is a stop per instruction with no further machinery.
 */

#define	IPCREG
#include "../machine/reg.h"
#include "../machine/psl.h"

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
/*
 * The VAX half of procxmt() below touches a text structure's x_flag and
 * x_iptr->i_mode -- 4.3BSD's PT_WRITE_I, which clears the text's shared
 * copy-on-write state.  That needs inode.h before text.h (x_iptr points at
 * a struct inode, and ISVTX comes from inode.h), which is the order
 * 4.3BSD's own sys_process.c uses.  This machine's half reaches none of it,
 * so the includes were dropped with the code that used them.
 */
#if defined(vax) || defined(tahoe)
#include "inode.h"
#include "text.h"
#include "seg.h"		/* RO, RW, for the pte the half passes */
#include <machine/pte.h>	/* PG_URKR and the other pte bits */
#endif


/*
 * The VAX half of procxmt() below tests a compatibility-mode bit against
 * cpu_has_compat_mode, which vax/cpu.h declares.  4.3BSD's sys_process.c
 * includes it under `#ifdef vax' with the comment "need cpu_has_compat_mode";
 * the port dropped it because its own half never asks.
 *
 *	It goes HERE, after the type headers, and not at the top: vax/cpu.h
 *	opens with `union cpusid { int cpusid; struct cpuany { u_int :24,
 *	...' and u_int comes from types.h, which param.h pulls in.  Including
 *	it first fails with "cannot recover from earlier errors" at the
 *	union -- measured.  4.3BSD includes it last, after twelve headers,
 *	for the same reason.
 */
#if defined(vax) || defined(tahoe)
#include <machine/cpu.h>
#endif
#include "buf.h"		/* B_READ, B_WRITE */
#include "signal.h"		/* NSIG */
#include "errno.h"		/* ESRCH, EIO */
#include "ptrace.h"
/*
 * PHYSOFF -- u-area offset to a physical address, for the VAX half of
 * procxmt().  4.3BSD defines it here; this machine's half addresses through
 * u.u_pcb instead, so it was dropped with the code that used it.
 */
#if defined(vax) || defined(tahoe)
#define	PHYSOFF(p, o) \
	((physadr)(p)+((o)/sizeof(((physadr)0)->r[0])))
#include "vm.h"		/* physadr, and vmmac.h's dptopte/dptov */
#endif

/*
 * Priority for tracing
 */
#define	IPCPRI	PZERO

/*
 * Declared here rather than in systm.h, which declares almost nothing:
 * every kernel file in this tree names what it calls, and the list is short
 * enough to read.  exit() is the one that matters -- PT_KILL ends by calling
 * it, and exit() does not return.
 */
extern	sleep();
extern	wakeup();
extern	setrun();
extern	exit();
extern	int useracc();
extern	int fuword();
extern	int suword();
extern	int pmap_writable();
extern	int pmap_textprivate();

/*
 * Both are defined below ptracestop(), which calls them: stop() is the
 * signal-side operation, procxmt() the answer the parent waits for.
 */
extern	stop();
extern	int procxmt();

/*
 * Tracing variables.
 * Used to pass trace command from
 * parent to child being traced.
 * This data base cannot be
 * shared and is locked
 * per user.
 */
struct {
	int	ip_lock;
	int	ip_req;
	int	*ip_addr;
	int	ip_data;
} ipc;

/*
 * The frame the tracee must resume with, for the assembly return path.
 *
 * procxmt() runs in the child's context but not in a position to reach the
 * iret frame on its kernel stack, so it records what PT_CONTINUE and
 * PT_STEP decided and locore.s writes it into the frame just before the
 * iret -- the same arrangement exec uses, and for the same reason.
 */
int	ptrace_pending;
int	ptrace_eip;
int	ptrace_usp;
int	ptrace_eflags;

/*
 * sys-trace system call.
 */
ptrace()
{
	register struct proc *p;
	register struct a {
		int	req;
		int	pid;
		int	*addr;
		int	data;
	} *uap;

	uap = (struct a *)u.u_ap;
	if (uap->req <= 0) {
		u.u_procp->p_flag |= STRC;
		return;
	}
	p = pfind(uap->pid);
	if (p == 0 || p->p_stat != SSTOP || p->p_ppid != u.u_procp->p_pid ||
	    !(p->p_flag & STRC)) {
		u.u_error = ESRCH;
		return;
	}
	while (ipc.ip_lock)
		sleep((caddr_t)&ipc, IPCPRI);
	ipc.ip_lock = p->p_pid;
	ipc.ip_data = uap->data;
	ipc.ip_addr = uap->addr;
	ipc.ip_req = uap->req;
	p->p_flag &= ~SWTED;
	while (ipc.ip_req > 0) {
		if (p->p_stat == SSTOP)
			setrun(p);
		sleep((caddr_t)&ipc, IPCPRI);
	}
	u.u_r.r_val1 = ipc.ip_data;
	if (ipc.ip_req < 0)
		u.u_error = EIO;
	ipc.ip_lock = 0;
	wakeup((caddr_t)&ipc);
}

/*
 * ptracestop -- stop for the debugger, if this process is being traced.
 *
 * Called from userret() when a signal is pending, before sendsig(), and
 * this is 4.3BSD's trace arm of issig(): a traced process stops for EVERY
 * signal, whether or not it would have acted on it, so a breakpoint or a
 * single-step reaches the debugger instead of the program.
 *
 * The signal is taken out of p_sig here and put back below only if the
 * debugger says to deliver it -- which is how "continue ignoring the
 * signal" (PT_CONTINUE with data 0) works.  p_cursig carries the number to
 * the debugger and back, because PT_CONTINUE writes the signal it wants
 * into it.
 *
 * The loop around stop()/swtch() is upstream's.  procxmt() answers 0 for a
 * request that does not resume the process (a read, a write), so the child
 * goes back to sleep and the parent can ask again; it answers 1 for
 * continue, step and kill, which end the loop.  If the tracer turns STRC
 * off while the child is stopped -- which is what a debugger does to
 * detach -- the signal goes back where it came from and the scan starts
 * over, so p_sig and the dispositions stay consistent.
 */
#if defined(i386)

ptracestop()
{
	register struct proc *p = u.u_procp;
	register int sig, sigbits, mask;
	extern swtch();
	extern psignal();

	if ((p->p_flag & STRC) == 0)
		return;
	for (;;) {
		/*
		 * A traced process is not allowed to ignore a signal: the
		 * debugger gets to see it and decide.  That is upstream's
		 * `if ((p->p_flag&STRC) == 0) sigbits &= ~p->p_sigignore;'
		 * -- the masking applies only to an UNtraced process.
		 */
		sigbits = p->p_sig & ~p->p_sigmask;
		if (sigbits == 0)
			return;
		for (sig = 1; sig < NSIG; sig++)
			if (sigbits & sigmask(sig))
				break;
		if (sig >= NSIG) {
			p->p_sig = 0;
			return;
		}
		mask = sigmask(sig);
		p->p_sig &= ~mask;		/* take the signal */
		p->p_cursig = sig;

		/*
		 *	The x87 state must be in u_fpsave before the debugger
		 *	looks: PT_READ_U addresses the u area by offset and
		 *	cannot see the registers.
		 *
		 *	This is belt-and-braces, and measured as such.  swtch()
		 *	below runs fpu_switchout(), which flushes a live state,
		 *	so the stop leaves u_fpsave current WITHOUT this call --
		 *	the gate's fputrace passes with it removed.  It stays
		 *	because it puts the guarantee where the stop is rather
		 *	than two calls away, and because a stop path that did
		 *	not switch would otherwise silently hand a debugger a
		 *	stale image.  It is NOT a fix; the property already
		 *	held when the test was written.
		 */
		{
			extern void fpu_flush();

			fpu_flush();
		}

		psignal(p->p_pptr, SIGCHLD);
		do {
			stop(p);
			swtch();
		} while (!procxmt() && p->p_flag & STRC);

		if ((p->p_flag & STRC) == 0) {
			/*
			 * The tracer detached.  The signal was taken above
			 * and never acted on, so it goes back and the scan
			 * starts again from the top -- upstream's `continue'.
			 */
			p->p_sig |= mask;
			continue;
		}
		/*
		 * The debugger had its look.  If it asked for the signal to
		 * be delivered, put it back and let sendsig() do what it
		 * would have done for an untraced process -- ignore it, take
		 * the default action, or enter a handler.  If it asked for
		 * the signal to be dropped, p_cursig is 0 and the signal
		 * stays consumed.
		 */
		if (p->p_cursig == 0)
			continue;
		p->p_sig |= sigmask(p->p_cursig);
		return;
	}
}
#endif /* i386 */


/*
 * stop -- put a process into the stopped state and tell its parent.
 *
 * 4.3BSD's, from kern_sig.c.  SWTED is cleared so that wait() reports the
 * stop exactly once: the parent is woken, reads the status, and sets SWTED
 * so a second wait() does not report the same stop twice.
 */

/*
 * procxmt -- once the parent has asked, do to ourselves what it asked.
 *
 * Runs in the CHILD's context, with the child's address space loaded, so
 * useracc/copyin/suword all work on the child's memory by addressing it the
 * ordinary way.  That is the point of the handoff and the reason the
 * memory requests need nothing special.
 *
 * Returns 1 when the request was one that resumes the process, 0 when the
 * child should go back to sleep waiting for the next request.
 */
/*
 * procxmt -- do to this process what the debugger asked, while it is
 * stopped.
 *
 *	Both halves.  4.3BSD writes the user's registers through u_ar0, which
 *	on a VAX is a pointer into the hardware trap save block, and tests
 *	PT_WRITE_U against ipcreg[].  This machine has a contiguous register
 *	block in u.u_pcb and tests a range instead, which is the same test
 *	with a different way of reaching the words.  So the port's text is the
 *	i386 half and the release's is the other, verbatim.
 */
#if defined(i386)
procxmt()
{
	register int i;
	register int *p;
	register int e;

	if (ipc.ip_lock != u.u_procp->p_pid)
		return (0);
	u.u_procp->p_slptime = 0;
	i = ipc.ip_req;
	ipc.ip_req = 0;
	switch (i) {

	case PT_READ_I:
	case PT_READ_D:
		/*
		 * This machine has ONE address space per process: there is
		 * no separate instruction space to read, so I and D name the
		 * same memory and upstream's split is honest only as an
		 * alias.  Said plainly rather than making PT_READ_I fail,
		 * because a debugger that reads text this way is asking a
		 * sensible question and would otherwise get nothing.
		 */
		if (!useracc((caddr_t)ipc.ip_addr, sizeof (int), B_READ))
			goto error;
		ipc.ip_data = fuword((caddr_t)ipc.ip_addr);
		break;

	case PT_READ_U:
		/*
		 * An offset into the u area, as upstream: the debugger
		 * computes it from its own copy of struct user, and it lands
		 * somewhere in this kernel's `u'.  It used to be bounded by
		 * ctob(UPAGES) because the VAX u area was one page; struct
		 * user here is larger, so the bound is its own size.
		 */
		i = (int)ipc.ip_addr;
		if (i < 0 || i > (int)(sizeof (u) - sizeof (int)))
			goto error;
		ipc.ip_data = *(int *)((char *)&u + i);
		break;

	case PT_WRITE_I:
	case PT_WRITE_D:
		/*
		 * Writing needs the page to be this process's own.  A
		 * copy-on-write page is split first, which is what makes a
		 * write to a shared data page private.  A TEXT page -- one
		 * still mapped from the file and shared with every other
		 * process running the same program -- is refused: writing it
		 * would change the program for all of them, which is exactly
		 * the case upstream guards with x_count != 1.
		 *
		 * So a breakpoint set in a program's TEXT is refused here
		 * with EIO.  That is a real difference from the VAX, where
		 * PT_WRITE_I with an exclusive text segment is allowed, and
		 * it comes from this port's text being file-backed and
		 * shared.  Data and the stack take breakpoints fine; text
		 * does not, yet.
		 */
		e = (int)ipc.ip_addr;
		if ((int)pmap_writable(u.u_procp->p_ndx, (unsigned)e) == 0) {
			if ((int)pmap_textprivate(u.u_procp->p_ndx,
			    (unsigned)e) == 0)
				goto error;
			(void) pmap_writable(u.u_procp->p_ndx, (unsigned)e);
		}
		if ((int)pmap_writable(u.u_procp->p_ndx,
		    (unsigned)(e + sizeof (int) - 1)) == 0) {
			if ((int)pmap_textprivate(u.u_procp->p_ndx,
			    (unsigned)(e + sizeof (int) - 1)) == 0)
				goto error;
			(void) pmap_writable(u.u_procp->p_ndx,
			    (unsigned)(e + sizeof (int) - 1));
		}
		if (suword((caddr_t)ipc.ip_addr, ipc.ip_data) < 0)
			goto error;
		break;

	case PT_WRITE_U:
		i = (int)ipc.ip_addr;
		if (i < 0 || i > (int)(sizeof (u) - sizeof (int)))
			goto error;
		p = (int *)((char *)&u + i);
		/*
		 * Only the register block may be written.  Upstream walks
		 * ipcreg[] comparing addresses; the block here is contiguous,
		 * so the test is a range -- but it is the same test, and it
		 * is what stops a debugger from writing p_pid through a
		 * u-area offset.
		 */
		if (p < &u.u_pcb.pcb_reg[0] || p > &u.u_pcb.pcb_reg[NIPCREG - 1])
			goto error;
		if (p == &u.u_pcb.pcb_eflags) {
			/*
			 * The flags word.  Only the bits a user is allowed
			 * to own are taken from the caller; everything else
			 * -- IOPL, NT, VM, and the reserved bit 1 -- keeps
			 * the value it had.  Upstream's PSL_USERSET /
			 * PSL_USERCLR do the same thing, but i386's bit 1
			 * must stay set or the iret that resumes this process
			 * raises a general protection fault, so the old word
			 * is preserved rather than masked to zero.
			 */
			ipc.ip_data = (ipc.ip_data & PSL_USERSET) |
			    (u.u_pcb.pcb_eflags & ~PSL_USERSET) | 0x2;
		}
		*p = ipc.ip_data;
		break;

	case PT_STEP:
	case PT_CONTINUE:
		if ((int)ipc.ip_addr != 1)
			u.u_pcb.pcb_eip = (int)ipc.ip_addr;
		if ((unsigned)ipc.ip_data > NSIG)
			goto error;
		u.u_procp->p_cursig = ipc.ip_data;
		if (i == PT_STEP)
			u.u_pcb.pcb_eflags |= PSL_T;
		/*
		 * Tell the return path what to resume with.  locore.s writes
		 * these into the iret frame; nothing else can reach it.
		 */
		ptrace_eip = u.u_pcb.pcb_eip;
		ptrace_usp = u.u_pcb.pcb_esp;
		ptrace_eflags = u.u_pcb.pcb_eflags;
		ptrace_pending = 1;
		wakeup((caddr_t)&ipc);
		return (1);

	case PT_KILL:
		wakeup((caddr_t)&ipc);
		exit(u.u_procp->p_cursig);

	default:
	error:
		ipc.ip_req = -1;
	}
	wakeup((caddr_t)&ipc);
	return (0);
}
#else /* vax, tahoe -- 4.3BSD's procxmt, verbatim */
procxmt()
{
	register int i;
	register *p;
	register struct text *xp;

	if (ipc.ip_lock != u.u_procp->p_pid)
		return (0);
	u.u_procp->p_slptime = 0;
	i = ipc.ip_req;
	ipc.ip_req = 0;
	switch (i) {

	case PT_READ_I:			/* read the child's text space */
		if (!useracc((caddr_t)ipc.ip_addr, 4, B_READ))
			goto error;
		ipc.ip_data = fuiword((caddr_t)ipc.ip_addr);
		break;

	case PT_READ_D:			/* read the child's data space */
		if (!useracc((caddr_t)ipc.ip_addr, 4, B_READ))
			goto error;
		ipc.ip_data = fuword((caddr_t)ipc.ip_addr);
		break;

	case PT_READ_U:			/* read the child's u. */
		i = (int)ipc.ip_addr;
		if (i<0 || i >= ctob(UPAGES))
			goto error;
		ipc.ip_data = *(int *)PHYSOFF(&u, i);
		break;

	case PT_WRITE_I:		/* write the child's text space */
		/*
		 * If text, must assure exclusive use
		 */
		if (xp = u.u_procp->p_textp) {
			if (xp->x_count!=1 || xp->x_iptr->i_mode&ISVTX)
				goto error;
			xp->x_flag |= XTRC;
		}
		i = -1;
		if ((i = suiword((caddr_t)ipc.ip_addr, ipc.ip_data)) < 0) {
			if (chgprot((caddr_t)ipc.ip_addr, RW) &&
			    chgprot((caddr_t)ipc.ip_addr+(sizeof(int)-1), RW))
				i = suiword((caddr_t)ipc.ip_addr, ipc.ip_data);
			(void) chgprot((caddr_t)ipc.ip_addr, RO);
			(void) chgprot((caddr_t)ipc.ip_addr+(sizeof(int)-1), RO);
		}
		if (i < 0)
			goto error;
#if defined(tahoe)
		/* make sure the old value is not in cache */
		ckeyrelease(u.u_procp->p_ckey);
		u.u_procp->p_ckey = getcodekey();
#endif
		if (xp) {
			xp->x_flag |= XWRIT;
#if defined(tahoe)
			xp->x_ckey = u.u_procp->p_ckey;
#endif
		}
		break;

	case PT_WRITE_D:		/* write the child's data space */
		if (suword((caddr_t)ipc.ip_addr, 0) < 0)
			goto error;
		(void) suword((caddr_t)ipc.ip_addr, ipc.ip_data);
		break;

	case PT_WRITE_U:		/* write the child's u. */
		i = (int)ipc.ip_addr;
		p = (int *)PHYSOFF(&u, i);
		for (i=0; i<NIPCREG; i++)
			if (p == &u.u_ar0[ipcreg[i]])
				goto ok;
		if (p == &u.u_ar0[PS]) {
			ipc.ip_data |= PSL_USERSET;
			ipc.ip_data &=  ~PSL_USERCLR;
#ifdef vax
			if (ipc.ip_data & PSL_CM) {
				if (!cpu_has_compat_mode)
					goto error;
				ipc.ip_data &= ~PSL_CM_CLR;
			}
#endif
			goto ok;
		}
		goto error;

	ok:
		*p = ipc.ip_data;
		break;

	case PT_STEP:			/* single step the child */
	case PT_CONTINUE:		/* continue the child */
		if ((int)ipc.ip_addr != 1)
			u.u_ar0[PC] = (int)ipc.ip_addr;
		if ((unsigned)ipc.ip_data > NSIG)
			goto error;
		u.u_procp->p_cursig = ipc.ip_data;	/* see issig */
		if (i == PT_STEP) 
			u.u_ar0[PS] |= PSL_T;
		wakeup((caddr_t)&ipc);
		return (1);

	case PT_KILL:			/* kill the child process */
		wakeup((caddr_t)&ipc);
		exit(u.u_procp->p_cursig);

	default:
	error:
		ipc.ip_req = -1;
	}
	wakeup((caddr_t)&ipc);
	return (0);
}
#endif /* i386 */

