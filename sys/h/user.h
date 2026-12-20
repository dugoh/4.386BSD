/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)user.h	7.1 (Berkeley) 6/4/86
 */

/*
 * 4.3BSD has two forms here, one for the kernel's own tree and one for an
 * installed include tree.  This kernel is built from the tree only, so the
 * bare form is enough; -I/usr/src/sys/h and -I/usr/src/sys resolve them.
 */
#ifdef KERNEL
#include <machine/pcb.h>
#include "dmap.h"
#include "time.h"
#include "resource.h"
#include "namei.h"
#else
#include <machine/pcb.h>
#include <sys/dmap.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/namei.h>
#endif

/*
 * Per process structure containing data that
 * isn't needed in core when the process is swapped out.
 */
 
#define	MAXCOMLEN	16		/* <= MAXNAMLEN, >= sizeof(ac_comm) */
 
struct	user {
	struct	pcb u_pcb;
	struct	proc *u_procp;		/* pointer to proc structure */
	/*
	 * Where the user's registers live, for ptrace().  On the VAX this
	 * points into the hardware's trap save block; here it points at
	 * u_pcb.pcb_reg, which is this machine's trap frame and is a member
	 * of this structure -- so `u_ar0[PC]' and the offset a debugger
	 * computes into the u area name the same word.
	 *
	 * It is set by procxmt() immediately before use rather than at
	 * process setup: u is copied wholesale out of usave[] on every
	 * switch, so a pointer field would be copied from whichever process
	 * last wrote it.  The value is a constant address here -- u is one
	 * global -- but deriving it at the point of use costs nothing and
	 * cannot go stale.
	 */
	int	*u_ar0;			/* user registers: u_pcb.pcb_reg */
	char	u_comm[MAXCOMLEN + 1];

/* syscall parameters, results and catches */
	int	u_arg[8];		/* arguments to current system call */
	int	*u_ap;			/* pointer to arglist */
	label_t	u_qsave;		/* for non-local gotos on interrupts */
	/*
	 * Where a faulted user access resumes, and how many accesses are in
	 * flight.  u_copyfix is non-zero only while a copyin, copyout or one
	 * of the byte and word primitives is inside its access; a kernel-mode
	 * fault in that window is the ordinary way a copy fails, so trap()
	 * longjmps to u_copylab with u_error set to EFAULT instead of dumping
	 * and panicking.  See uenter() in machine/Locore.c.
	 */
	label_t	u_copylab;		/* where a faulted user access resumes */
	int	u_copyfix;		/* user accesses in flight */
	union {				/* syscall return values */
		struct	{
			int	R_val1;
			int	R_val2;
		} u_rv;
#define	r_val1	u_rv.R_val1
#define	r_val2	u_rv.R_val2
		off_t	r_off;
		time_t	r_time;
	} u_r;
	char	u_error;		/* return error code */
	char	u_eosys;		/* special action on end of syscall */

/* 1.1 - processes and protection */
	uid_t	u_uid;			/* effective user id */
	uid_t	u_ruid;			/* real user id */
	gid_t	u_gid;			/* effective group id */
	gid_t	u_rgid;			/* real group id */
	gid_t	u_groups[NGROUPS];	/* groups, 0 terminated */

/* 1.2 - memory management */
	size_t	u_tsize;		/* text size (clicks) */
	size_t	u_dsize;		/* data size (clicks) */
	size_t	u_ssize;		/* stack size (clicks) */

	struct	dmap u_dmap;		/* disk map for data segment */
	struct	dmap u_smap;		/* disk map for stack segment */
	struct	dmap u_cdmap, u_csmap;	/* shadows of u_dmap, u_smap, for
					   use of parent during fork */
	label_t u_ssave;		/* label variable for swapping */
	size_t	u_odsize, u_ossize;	/* for (clumsy) expansion swaps */
	time_t	u_outime;		/* user time at last sample */

/* 1.3 - signal management */
	int	(*u_signal[NSIG])();	/* disposition of signals */
	int	u_sigmask[NSIG];	/* signals to be blocked */
	int	u_sigonstack;		/* signals to take on sigstack */
	int	u_sigintr;		/* signals that interrupt syscalls */
	int	u_oldmask;		/* saved mask from before sigpause */
	int	u_code;			/* ``code'' to trap */
	struct	sigstack u_sigstack;	/* sp & on stack state variable */
#define	u_onstack	u_sigstack.ss_onstack
#define	u_sigsp		u_sigstack.ss_sp

/* 1.4 - descriptor management */
	struct	file *u_ofile[NOFILE];	/* file structures for open files */
	char	u_pofile[NOFILE];	/* per-process flags of open files */
	int	u_lastfile;		/* high-water mark of u_ofile */
#define	UF_EXCLOSE 	0x1		/* auto-close on exec */
#define	UF_MAPPED 	0x2		/* mapped from device */
	struct	inode *u_cdir;		/* current directory */
	struct	inode *u_rdir;		/* root directory of current process */
	struct	tty *u_ttyp;		/* controlling tty pointer */
	dev_t	u_ttyd;			/* controlling tty dev */
	short	u_cmask;		/* mask for file creation */

/* 1.5 - timing and statistics */
	struct	rusage u_ru;		/* stats for this proc */
	struct	rusage u_cru;		/* sum of stats for reaped children */
	struct	itimerval u_timer[3];
	int	u_XXX[3];
	struct	timeval u_start;
	short	u_acflag;

	struct uprof {			/* profile arguments */
		short	*pr_base;	/* buffer base */
		unsigned pr_size;	/* buffer size */
		unsigned pr_off;	/* pc offset */
		unsigned pr_scale;	/* pc scaling */
	} u_prof;

/* 1.6 - resource controls */
	struct	rlimit u_rlimit[RLIM_NLIMITS];
	struct	quota *u_quota;		/* user's quota structure */
	int	u_qflags;		/* per process quota flags */

/* namei & co. */
	struct nameicache {		/* last successful directory search */
		int nc_prevoffset;	/* offset at which last entry found */
		ino_t nc_inumber;	/* inum of cached directory */
		dev_t nc_dev;		/* dev of cached directory */
		time_t nc_time;		/* time stamp for cache entry */
	} u_ncache;
	struct	nameidata u_nd;

/* mmap(2) bookkeeping: where each descriptor's mapping was put. */
	struct	mmap {
		int	um_base;	/* first window page of the mapping */
		int	um_len;		/* its length in pages */
	} u_mmap[NOFILE];

	/*
	 *	THE x87 STATE, per process.
	 *
	 *	108 bytes, exactly the format `fnsave' writes and `frstor'
	 *	reads.  It lives here rather than in the pcb for two reasons:
	 *	`usave[ndx] = u' on every switch carries it to the right
	 *	process for free, and core() writes this whole struct -- so a
	 *	core file CONTAINS the FPU state without core() knowing
	 *	anything about it.
	 *
	 *	u_fpsaved says whether these bytes are worth restoring: 0 means
	 *	"this process has never used the x87, start it with fninit"
	 *	and 1 means "these are live".  A fresh process, and a process
	 *	that has just exec'd, are both 0.
	 */
	int	u_fpsave[27];	/* the x87 state, fnsave format */
	int	u_fpsaved;	/* 1 if u_fpsave holds live state */

	/*
	 *	THE SIGNAL-DELIVERY SCRATCH, per process.
	 *
	 *	These describe "a handler frame was built and not yet entered",
	 *	"a sigreturn is expected", and where to resume.  They used to be
	 *	globals in kern_sig.c, and the assembly return path in locore.s
	 *	reads some of them directly -- which is exactly why they HAVE to
	 *	be per process: two processes with handlers in flight shared one
	 *	set of flags, so the second sigreturn found sig_inflight == 0
	 *	and returned WITHOUT restoring the interrupted pc and esp.  The
	 *	handler's process then resumed in the trampoline with a dead
	 *	stack.  Measured: two processes sleeping at once, each with a
	 *	SIGALRM handler -- the parent woke and the child never did.
	 *
	 *	They live in u, so `usave[ndx] = u' on every switch carries them
	 *	to the right process, and sigstate_out()/sigstate_in() copy them
	 *	between here and the globals locore reads.
	 */
	int	u_sigeip;	/* where the handler resumes */
	int	u_sigesp;
	int	u_sigefl;
	int	u_sigrecd;	/* a frame was built, not yet entered */
	int	u_sigret;	/* sigreturn is applying it */
	int	u_siginf;	/* a handler is running */
	int	u_sigrf[7];	/* the restored registers, pusha order */

	/*
	 *	The ptrace scratch, for the same reason and by the same
	 *	mechanism as the signal scratch above.
	 *
	 *	_ptracefr (locore.s) applies these to the iret frame just before
	 *	the iret, and it runs AFTER userret() -- which may switch away.
	 *	The values therefore have to travel with the process, exactly as
	 *	the signal scratch does; while they were bare globals, a switch
	 *	between procxmt() recording them and _ptracefr consuming them
	 *	handed them to an unrelated process, which had its eip, eflags
	 *	and user esp overwritten with the tracee's -- and the flag was
	 *	cleared, so the tracee never got them at all.
	 */
	int	u_ptracepend;	/* _ptracefr has work to do for THIS process */
	int	u_ptraceeip;
	int	u_ptraceusp;
	int	u_ptraceefl;

	/*
	 *	The exec scratch: exec_pending, exec_eip, exec_usp and exec_eflags
	 *	in kern_exec.c.  Same hazard as the two above and it was still open:
	 *	execve() sets the flag and returns with nothing in between, so a
	 *	switch could not happen there TODAY -- correctness by ordering rather
	 *	than by construction.  One call added after the flag is set, that
	 *	touches a user page or sleeps, and process A's pending frame is
	 *	consumed by process B's return: B resumes at A's eip.
	 */
	int	u_execpend;
	int	u_execeip;
	int	u_execusp;
	int	u_execefl;

	int	u_stack[1];
};

/* u_eosys values */
#define	JUSTRETURN	1
#define	RESTARTSYS	2
#define NORMALRETURN	3

/* u_error codes */
#ifdef KERNEL
#include "errno.h"
#else
#include <errno.h>
#endif

#ifdef KERNEL
extern	struct user u;
extern	struct user swaputl;
extern	struct user forkutl;
extern	struct user xswaputl;
extern	struct user xswap2utl;
extern	struct user pushutl;
extern	struct user vfutl;
#endif

