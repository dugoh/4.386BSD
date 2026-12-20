/*
 * user.c -- the system call interface, and dropping to ring 3.
 *
 * The ABI is X86ABI.md's, which is 4.3BSD's with the trap instruction
 * changed: call number in %eax, arguments on the user stack at ESP+4, result
 * in %eax, second result in %edx, failure reported by the carry flag.
 * Arguments stay on the user stack so that sysent's argument counts apply
 * unchanged from sysent.c.
 *
 * Call numbers are 4.3BSD's (exit 1, write 4) because unmodified libc asks
 * for those numbers.
 */
#include "param.h"
#include <machine/i386.h>
#include <machine/vmparam.h>	/* USER_VA */
#include "systm.h"
#include "dir.h"		/* NULL */
#include "user.h"		/* u, and its pcb */
#include "proc.h"
#include "reboot.h"		/* RB_SINGLE, RB_ASKNAME, for init's argv */
#include "syscall.h"		/* SYS_sigpause */

/*
 * The TSS exists for one reason on this machine: crossing from ring 3 to
 * ring 0 needs a ring 0 stack, and the CPU takes it from TSS.ss0/esp0.
 * There is no hardware task switching here -- a 4.3BSD kernel switches
 * stacks by hand, and so will this one -- so esp0 is updated whenever the
 * current process changes.
 */
struct tss {
	int	link;
	int	esp0, ss0;
	int	esp1, ss1;
	int	esp2, ss2;
	int	cr3;
	int	eip, eflags;
	int	eax, ecx, edx, ebx;
	int	esp, ebp, esi, edi;
	int	es, cs, ss, ds, fs, gs;
	int	ldt;
	int	trap;
	int	iomap;
};

struct tss tss;

/*
 * There is no global ring-0 trap stack, and that is a fix rather than an
 * absence.
 *
 * TSS.esp0 must point at a valid stack before any iret into user mode, or the
 * CPU cannot find one to push the trap frame on -- which looks like a jump to
 * a garbage address from CPL 0, not like a stack problem.  There used to be
 * one array here for that, shared by every process.  A process asleep in the
 * kernel has its continuation on that stack, so the next process's syscall
 * overwrote it, and the sleeper resumed into somebody else's frames.
 *
 * Each process now traps onto its own kstack[ndx]; swtchto() points esp0 at it
 * before the switch.  The array that was here is gone rather than left unused,
 * because an unused "the trap stack" is an invitation to use it again.
 */
int	tss_ss0_marker;	/* keeps the symbol block simple */

/*
 * The two values a system call returns.  %eax carries the first and %edx
 * the second, as X86ABI.md specifies -- the register pair a 64-bit return
 * uses, which is why a double comes back in the same pair.
 */
int	sys_ret0;
/*
 * restart_pending -- this system call must run again, in user mode.
 *
 *	4.3BSD sets no such flag: its trap.c rewinds the saved PC before it
 *	delivers the signal (trap.c:273, `pc = opc`), so the frame the
 *	handler is entered with names the syscall instruction and the call is
 *	re-executed when the handler returns.  That needs the return path to
 *	touch the iret frame, which only locore.s can do, so the decision is
 *	made here and carried across in a global -- the same arrangement exec
 *	uses with exec_pending.
 */
int	restart_pending;
/*
 * The number the restarted call will be made with.
 *
 * Rewinding the program counter to the int $0x80 is only half a restart:
 * the instruction reads its call number out of eax, and by then eax holds
 * the result of the call being abandoned.  Re-executing with that in eax
 * asks for syscall 0.  So the number is kept here and written back into the
 * frame with the rewind -- measured without it: the restarted wait()
 * returned EINVAL (22), which is what a null sysent entry says.
 */
int	restart_sysno;
int	sys_ret1;

#define	SEL_TSS		0x28
#define	SEL_UCODE	0x1b		/* 0x18 | RPL 3 */
#define	SEL_UDATA	0x23		/* 0x20 | RPL 3 */

extern	int	gdt[];

/*
 * Fill the TSS descriptor and load the task register.
 *
 * The i/o map offset is set past the end of the structure, which means
 * there is no permission bitmap and every port access from ring 3 is
 * denied -- what a user program expects.
 */
tss_install()
{
	register int *e;
	unsigned base, limit;

	base = (unsigned)&tss;
	limit = sizeof(tss) - 1;

	tss.ss0 = 0x10;			/* kernel data */
	tss.esp0 = 0;			/* set when a process is switched in */
	tss.iomap = sizeof(tss);

	e = &gdt[(SEL_TSS >> 3) * 2];
	e[0] = (limit & 0xffff) | ((base & 0xffff) << 16);
	e[1] = ((base >> 16) & 0xff)
	     | (0x89 << 8)		/* present, DPL 0, 32-bit TSS */
	     | (((limit >> 16) & 0x0f) << 16)
	     | (((base >> 24) & 0xff) << 24);

	ltr(SEL_TSS);
}

tss_set_esp0(esp0)
	unsigned esp0;
{
	tss.esp0 = esp0;
}

/*
 * sys_exit_ -- the exit system call, as this port wires it.
 *
 * A thin recorder in front of 4.3BSD's rexit().  The ring-3 program is now a
 * child process, so its exit has a parent to notify and a scheduler to switch
 * away to -- the real machinery -- and this only notes the status for the
 * verdict and then hands over to rexit(), which is where the encoding lives.
 */
int	user_exit_code = -1;
int	nexits;			/* times exit() was called from ring 3 */

sys_exit_()
{
	extern rexit();

	nexits++;
	/*
	 *	The status comes from u_arg, not from a pointer passed in.
	 *
	 *	This used to take `ap', the user's argument block, and read
	 *	ap[0] -- which made it the one handler that depended on the
	 *	dispatcher passing the raw user pointer through.  Now that
	 *	the dispatcher copies the arguments into u_arg and points
	 *	u_ap there, reading the kernel copy is both correct and the
	 *	only safe thing to do: the user pointer is no longer trusted
	 *	anywhere, and a handler that reached back to it faulted the
	 *	machine the moment the copy landed (measured: pid 22,
	 *	page fault in sys_exit_ at the first exit after boot).
	 */
	user_exit_code = u.u_arg[0];
	rexit();
	return (0);			/* not reached: rexit() does not return */
}

/*
 * saveuframe -- record the user trap frame in the process's pcb.
 *
 * Called from syscall_entry in locore.s before the dispatcher runs, and from
 * trap() for a fault taken in user mode.  Both pass a pointer to the
 * hardware frame, whose layout is documented in two places and is the same
 * in both:
 *
 *	E+0  edi	E+4  esi	E+8  ebp	E+12 saved esp
 *	E+16 ebx	E+20 edx	E+24 ecx	E+28 eax
 *	E+32 vector	E+36 error	E+40 eip	E+44 cs
 *	E+48 eflags	E+52 user esp	E+56 ss
 *
 * THIS FUNCTION USED TO TAKE SEVEN SEPARATE ARGUMENTS.  locore.s pushed
 * them one at a time, each offset recomputed as the pushes moved the stack,
 * and the comment there says so at length -- because it had already been
 * got wrong once, by one word.  Taking the frame pointer instead means the
 * offsets exist in exactly one place, this table, and that the two callers
 * cannot drift from each other or from trap.c's copy of the same layout.
 *
 * Two things are dropped.  `vector' and `error' describe the trap, not the
 * program, and nothing that resumes the process can use them.  cs and ss
 * are not dropped but not stored either: in user mode they are the GDT's
 * fixed 0x18 and 0x20, and a process that got here was in user mode.
 *
 * ecx and edx are saved now and were not before.  The kernel never needs
 * them -- they are caller-saved and a system call may destroy them -- but a
 * debugger reading a stopped process's registers does, and a register the
 * pcb does not hold is a register ptrace cannot show.  The cost is two
 * words per process.
 */
saveuframe(fr)
	register int *fr;
{

	u.u_pcb.pcb_edi = fr[0];
	u.u_pcb.pcb_esi = fr[1];
	u.u_pcb.pcb_ebp = fr[2];
	u.u_pcb.pcb_ebx = fr[4];
	u.u_pcb.pcb_edx = fr[5];
	u.u_pcb.pcb_ecx = fr[6];
	u.u_pcb.pcb_eax = fr[7];
	u.u_pcb.pcb_eip = fr[10];
	u.u_pcb.pcb_eflags = fr[12];
	u.u_pcb.pcb_esp = fr[13];

	/*
	 * The callee-saved registers matter beyond ptrace: a forked child
	 * inherits them.  C keeps pointers in these across a call, so a child
	 * resuming the parent's instruction stream with different values in
	 * them dereferences whatever the kernel happened to leave behind.
	 * That is not hypothetical: it is a page fault at the first statement
	 * the child executes, with the address in the "pointer" it inherited.
	 *
	 * fr[3] is the esp pusha saved, which is the same value as fr[13]
	 * here -- pusha pushes the pre-trap esp and the CPU pushes it again
	 * as the ring crossing's stack pointer.  It is not used.
	 */
}

/*
 * saveuresult -- record the registers the user will actually see.
 *
 * saveuframe() above runs at system call *entry*, so what it records is the
 * frame the call was made with.  A return needs the frame the call is
 * returning *to*: eax holds the result and the carry flag says whether that
 * result is an errno.  sendsig() is what needs it -- see pcb_eax in
 * machine/pcb.h -- because the handler's sigcontext is the interrupted
 * user state, and for a system call that is the post-call state.
 *
 * Called from locore.s immediately before userret(), from both the syscall
 * and the trap return, with the eax, edx and eflags out of the pusha frame.
 *
 * EDX IS THE SECOND RESULT, and leaving it out was a real gap.  A few calls
 * return two values: pipe() gives two descriptors, wait3() a rusage pointer,
 * and the return path writes sys_ret1 into the frame's edx.  But a signal
 * delivered on the way out builds the handler's sigcontext from the pcb
 * (kern_sig.c), and the pcb still held the edx the call was *made* with --
 * so a handler interrupted just as pipe() returned saw the first descriptor
 * and a stale second one.  Core files read the same pcb.
 */
saveuresult(eax, edx, eflags)
	int eax, edx, eflags;
{

	u.u_pcb.pcb_eax = eax;
	u.u_pcb.pcb_edx = edx;
	u.u_pcb.pcb_eflags = eflags;
}

sys_write_(ap)
	int *ap;
{
	ap = ap;
	/*
	 * The checks below are about the trap frame, and they belong to the
	 * entry path rather than to write(2), so they stay here.
	 *
	 * What does NOT stay here is a hand-written console writer.  This
	 * used to be
	 *
	 *	if (fd != 1 && fd != 2)
	 *		return (9);			/ * EBADF * /
	 *	... range check ...
	 *	for (i = 0; i < n; i++) putchar(buf[i]);
	 *
	 * -- a syscall that refused every descriptor but the two the boot
	 * transcript used, and wrote to the UART directly instead of
	 * through the file table.  sh does not write to 1: it moves its
	 * output to fd 11 (`Ldup(dup(2), OTIO)' in exfile()) so that a
	 * command's output can be redirected without disturbing the shell's
	 * own.  Every write sh made was therefore refused, and the return
	 * value (9, an errno where a count belongs) was ignored by prs(),
	 * so `set' and every error message printed nothing and the shell
	 * never showed a prompt while still running commands correctly.
	 *
	 * The real write(2) is sys_generic.c's, reached through the file
	 * table: rwuio -> ino_rw -> rdwri -> cdevsw[major].d_write.  That
	 * is 4.3BSD's path and it is the only one that makes fd 11, or a
	 * redirection, or a write to a regular file mean anything.
	 */
	{
		static int framechk = 0;

		if (!framechk) {
			framechk = 1;
			check("the syscall saved the user eip",
			    (unsigned)u.u_pcb.pcb_eip >= USER_VA &&
			    (unsigned)u.u_pcb.pcb_eip < USER_VA + USER_SZ);
			check("the syscall saved the user esp",
			    (unsigned)u.u_pcb.pcb_esp >= USER_VA &&
			    (unsigned)u.u_pcb.pcb_esp < USER_VA + USER_SZ);
			check("the saved user flags have interrupts on",
			    (u.u_pcb.pcb_eflags & 0x200) != 0);
		}
	}
	write();
}

/*
 * sysent -- 4.3BSD's table, sparse because the indices are its numbers.
 *
 * The indices are a binary interface: a user program's int $0x80 passes the
 * number in %eax, and 7 means wait because 4.3BSD says 7 means wait.  A table
 * whose entries are written in order without their indices silently shifts
 * everything after the first gap -- which is how wait() first landed in slot
 * 5 and the user program's wait got EINVAL.
 * The struct and the "extern struct sysent sysent[]" declaration are in
 * systm.h, which is where 4.3BSD keeps them; only the definition is here.
 */
/*
 * Declarations in 4.3BSD's untyped style: these functions are defined as
 * `f()' with no return type, and this compiler rejects a `void f();'
 * declaration that is then defined without one ("redeclaration").  The
 * dispatcher ignores return values anyway (see syscall_dispatch), so the
 * declared type is a formality with one correct shape.
 */
extern	fork();
extern	vfork();
extern	wait();
extern	read();
extern	write();
extern	obreak();
extern	getpagesize();
extern	smmap();		/* 71: mmap(2), 4.3BSD's device mapping */
extern	munmap();		/* 73 */
extern	mprotect();		/* 74 */
extern	madvise();		/* 75 */
extern	mincore();		/* 78 */
extern	ioctl();
extern	dup();
extern	dup2();
extern	kill();
extern	sigvec();
extern	sigblock();
extern	sigsetmask();
extern	killpg();		/* 146 */
extern	sigstack();		/* 112 */
extern	open();
extern	close();
extern	getpid();
extern	lseek();
extern	chdir();
extern	creat();
extern	unlink();
extern	stat();
extern	otime();
extern	execv();
extern	execve();
extern	gettimeofday();
extern	lstat();
extern	chmod();
extern	link();
extern	symlink(), readlink();
extern	mknod();
extern	chown();
extern	sigreturn();
extern	setitimer();
extern	getitimer();
extern	sigpause();
extern	stat();
extern	fstat();
extern	getuid();
extern	getgid();
extern	umask();
extern	getdtablesize();
extern	getpgrp();
extern	setpgrp();
extern	sync();
extern	chroot();
extern	sys_fork();
extern	sys_vfork();
extern	sys_exit_();
/*
 * The file-manipulation calls, declared here for the same reason as the
 * rest of this block: a name used in a struct initializer is not a call, so
 * it cannot be left to the implicit-int rule, and ccom rightly refuses it.
 */
extern	saccess();
extern	fchown();
extern	fchmod();
extern	rename();
extern	truncate();
extern	ftruncate();
extern	mkdir();
extern	rmdir();
extern	utimes();
extern	setreuid();
extern	flock();		/* kern_descrip.c: advisory file locks */
extern	setregid();
extern	smount();
extern	umount();
/*
 * readv and writev.  Their absence was not a missing syscall -- both have
 * been in sys_generic.c all along -- but a missing table entry, and the
 * consequence was that perror() printed nothing: it builds an iovec and calls
 * writev, so every program's error text went to a syscall that was not there.
 */
extern	readv();
extern	writev();
/*
 * The socket layer's syscall entries.  Declared here for the same reason as
 * everything else in this block: a name in a struct initializer is not a call
 * and cannot be left to the implicit-int rule.
 */
extern	socket();
extern	bind();
extern	listen();
extern	accept();
extern	connect();
extern	socketpair();
extern	sendto();
extern	send();
extern	sendmsg();
extern	recvfrom();
extern	recv();
extern	recvmsg();
extern	shutdown();
extern	setsockopt();
extern	getsockopt();
extern	pipe();
extern	getsockname();
extern	getpeername();
extern	swapon();
extern	ptrace();		/* sys_process.c */
extern	profil();		/* kern_clock.c */
/*
 * The calls wired in the "make the syscall surface whole" pass.  Each had a
 * finished implementation and no slot, so libc's stub got EINVAL for a call
 * the kernel could already carry out.  Declared here in one group because
 * they were found together, and because a name missing from this list is a
 * compile error rather than a slot that silently points at nothing.
 */
extern	select();
extern	fcntl();
extern	fsync();
extern	getgroups();
extern	setgroups();
extern	setpriority();
extern	getpriority();
extern	getrusage();
extern	getrlimit();
extern	setrlimit();

/*
 * Phase 2 of MOREADV.md: the five numbers whose names promised a call the
 * table did not have.  All five bodies are empty in 4.3BSD -- sbrk was
 * superseded by brk, sstk by explicit stack growth, getdopt/setdopt were
 * fcntl's obsolete relatives, and 65 is msync despite syscall.h having
 * called it mremap.  Wiring them to the empty bodies is what upstream does,
 * and it makes the header true.
 */
extern	msync();
extern	sbrk();
extern	sstk();
extern	getdopt();
extern	setdopt();
extern	acct();
extern	vhangup();
extern	setquota();		/* 148: disc quotas, both of them */
extern	qquota();		/* 149 */
extern	ovadvise();
extern	gethostname();
extern	sethostname();
extern	gethostid();
extern	sethostid();
extern	settimeofday();
extern	adjtime();

/*
 * sys_fork -- the sysent entry for fork.
 *
 * 4.3BSD's fork() is void and reports failure through u.u_error, because the
 * VAX trap code reads that.  This machine's dispatcher wants an errno back,
 * and this machine's dispatcher now reads u.u_error the same way, so there
 * is nothing left to adapt.  Upstream's fork() is called and its void return
 * ignored, exactly as the VAX trap code does.
 */
sys_fork()
{

	fork();
}

/*
 * sys_vfork -- the sysent entry for vfork.
 *
 * Same shape as sys_fork, and it exists for the same reason: upstream's
 * vfork() is void and reports through u.u_error.
 */
sys_vfork()
{

	vfork();
}

struct sysent sysent[] = {
	{ 0, 0 },			/* 0 unused */
	{ 1, sys_exit_ },		/* 1 exit */
	{ 0, sys_fork },		/* 2 fork */
	{ 3, read },			/* 3 read */
	{ 3, sys_write_ },		/* 4 write */
	{ 3, open },			/* 5 open */
	{ 1, close },			/* 6 close */
	{ 0, wait },			/* 7 wait (the old, argumentless form) */
	{ 2, creat },			/* 8 creat */
	{ 2, link },			/* 9 link */
	{ 1, unlink },			/* 10 unlink */
	{ 2, execv },			/* 11 execv */
	{ 1, chdir },			/* 12 chdir */
	{ 0, otime },			/* 13 time (the old form) */
	{ 3, mknod },			/* 14 mknod */
	{ 2, chmod },			/* 15 chmod */
	{ 3, chown },			/* 16 chown */
	{ 1, obreak },			/* 17 brk (obreak) */
	{ 2, stat },			/* 18 stat */
	{ 3, lseek },			/* 19 lseek */
	{ 0, getpid },			/* 20 getpid */
	{ 3, smount },			/* 21 mount */
	{ 1, umount },			/* 22 umount */
	{ 0, 0 }, { 0, getuid }, { 0, 0 },	/* 23-25 */
	{ 4, ptrace },			/* 26 ptrace */
	{ 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },	/* 27-30 */
	{ 0, 0 }, { 0, 0 }, { 2, saccess }, { 0, 0 }, { 0, 0 },	/* 31-35 */
	{ 0, sync },			/* 36 sync */
	{ 2, kill },			/* 37 kill */
	{ 2, stat }, { 0, 0 },	/* 38-39 */
	{ 2, lstat },			/* 40 lstat */
	{ 2, dup },			/* 41 dup */
	{ 0, pipe }, { 0, 0 },		/* 42-43 */
	{ 4, profil },			/* 44 profil */
	{ 0, 0 },			/* 45 */
	{ 0, 0 }, { 0, getgid }, { 0, 0 }, { 0, 0 }, { 0, 0 },	/* 46-50 */
	{ 1, acct }, { 0, 0 }, { 0, 0 },	/* 51-53 */
	{ 3, ioctl },			/* 54 ioctl */
	{ 1, boot },			/* 55 reboot */
	{ 0, 0 },			/* 56 unused (setpgrp is 82) */
	{ 2, symlink },			/* 57 symlink */
	{ 3, readlink },		/* 58 readlink */
	{ 3, execve },			/* 59 execve */
	{ 1, umask },			/* 60 umask */
	{ 1, chroot }, { 2, fstat }, { 0, 0 },	/* 61-63 */
	{ 0, getpagesize },		/* 64 getpagesize */
	{ 2, msync },			/* 65 msync (see syscall.h: named mremap there) */
	{ 0, sys_vfork },		/* 66 vfork */
	{ 0, 0 }, { 0, 0 }, { 1, sbrk }, { 1, sstk },	/* 67-70 */
	/*
	 * The mmap family, with 4.3BSD's argument counts.  mmap takes six
	 * -- addr, len, prot, share, fd, pos -- and the two addresses in it
	 * are what smmap() bounds-checks against the process's window.
	 *
	 * mprotect, madvise and mincore take three each and, in 4.3BSD
	 * itself, ignore all of them: their bodies there are empty.  The
	 * counts are upstream's anyway, so a caller that expects to pass
	 * three is not silently short.
	 */
	{ 6, smmap },			/* 71 mmap */
	{ 1, ovadvise },		/* 72 vadvise */
	{ 2, munmap },			/* 73 munmap */
	{ 3, mprotect },		/* 74 mprotect */
	{ 3, madvise },			/* 75 madvise */
	{ 1, vhangup },			/* 76 vhangup */
	{ 0, 0 },			/* 77 */
	{ 3, mincore },			/* 78 mincore */
	{ 2, getgroups }, { 2, setgroups },	/* 79-80 */
	{ 1, getpgrp },			/* 81 getpgrp */
	/*
	 * getpgrp takes one argument and setpgrp two, which is what
	 * 4.3BSD's init_sysent.c says (`1, getpgrp' and `2, setpgrp') and
	 * what their bodies read out of u_ap:
	 *
	 *	getpgrp()	uap->pid
	 *	setpgrp()	uap->pid, uap->pgrp
	 *
	 * Both were declared with zero here.  u_ap points just past the
	 * return address on the user's stack, so with no arguments declared
	 * the kernel reads whatever the caller happened to leave there --
	 * and setpgrp() then writes that into p->p_pgrp.  A shell whose
	 * setpgrp() found a zero in that slot ends up in process group 0,
	 * where no ^C typed at the console will ever reach it, because
	 * gsignal() signals tp->t_pgrp and moves on.
	 */
	{ 2, setpgrp }, { 3, setitimer },	/* 82-83 */
	{ 0, wait },			/* 84 wait (libc calls 84, not 7) */
	{ 1, swapon }, { 2, getitimer },	/* 85-86 */
	{ 2, gethostname }, { 2, sethostname },	/* 87-88 */
	{ 0, getdtablesize },		/* 89 */
	{ 2, dup2 },			/* 90 dup2 */
	{ 2, getdopt },			/* 91 */
	{ 3, fcntl }, { 5, select }, { 2, setdopt },	/* 92-94 */
	{ 1, fsync }, { 3, setpriority },	/* 95-96 */
	{ 3, socket }, { 3, connect }, { 3, accept },
	{ 2, getpriority },		/* 100 getpriority */
	{ 4, send },			/* 101 send */
	{ 4, recv }, { 1, sigreturn }, { 3, bind }, { 5, setsockopt },
	{ 2, listen },			/* 102-106 */
	{ 0, 0 },			/* 107 */
	{ 3, sigvec },			/* 108 sigvec */
	{ 1, sigblock },		/* 109 sigblock */
	{ 1, sigsetmask },		/* 110 sigsetmask */
	{ 1, sigpause },			/* 111 sigpause */
	{ 2, sigstack }, { 3, recvmsg }, { 3, sendmsg }, { 0, 0 },	/* 112-115 */
	{ 2, gettimeofday },		/* 116 gettimeofday */
	/*
	 * 117 and up were unreachable until now: the table simply stopped at
	 * the last entry, so anything numbered higher than it was refused
	 * whatever the header said.  That is why mkdir, rmdir, rename,
	 * truncate and utimes were listed as "beyond the end of the table"
	 * while their implementations sat finished in ufs_syscalls.c -- the
	 * kernel had them, the table never named them.
	 *
	 * The numbers are from <sys/syscall.h>, which is the authority the
	 * C library's stubs are generated against; a slot filled at the
	 * wrong index is a program calling one function and getting another,
	 * which sysent_ok() checks for at boot.
	 */
	{ 2, getrusage }, { 5, getsockopt }, { 0, 0 }, { 3, readv },	/* 117-120 */
	{ 3, writev },			/* 121 writev */
	{ 2, settimeofday },		/* 122 settimeofday */
	{ 3, fchown },			/* 123 fchown */
	{ 2, fchmod },			/* 124 fchmod */
	{ 6, recvfrom },		/* 125 recvfrom */
	{ 2, setreuid },		/* 126 setreuid */
	{ 2, setregid },		/* 127 setregid */
	{ 2, rename },			/* 128 rename */
	{ 2, truncate },		/* 129 truncate */
	{ 2, ftruncate },		/* 130 ftruncate */
	{ 2, flock }, { 0, 0 }, { 6, sendto }, { 2, shutdown },	/* 131-134 */
	{ 5, socketpair },		/* 135 socketpair */
	{ 2, mkdir },			/* 136 mkdir */
	{ 1, rmdir },			/* 137 rmdir */
	{ 2, utimes },			/* 138 utimes */
	{ 0, 0 }, { 2, adjtime },	/* 139-140 */
	{ 3, getpeername },		/* 141 getpeername */
	{ 0, gethostid }, { 1, sethostid },	/* 142-143 */
	{ 2, getrlimit }, { 2, setrlimit },	/* 144-145 */
	/*
	 *	146-149.  Disc quotas, with 4.3BSD's numbers and argument
	 *	counts: `setquota' (148) takes the name of the file the limits
	 *	are read from; `qquota' (149, the `quota' syscall) takes the
	 *	user, the device, the request and the buffer -- four, not the
	 *	two the placeholder row carried.
	 */
	{ 2, killpg }, { 0, 0 }, { 2, setquota }, { 4, qquota },	/* 146-149 */
	{ 3, getsockname },		/* 150 getsockname */
};

int	nsysent = sizeof(sysent) / sizeof(sysent[0]);

/*
 * sysent_ok -- does every syscall sit at the number its callers use?
 *
 * A sysent table is a *positional* array: entry N is syscall N.  Writing it
 * in order without its numbers means the first gap shifts everything after
 * it, and the result compiles, links, and answers the wrong question --
 * which is how wait() came to live in slot 5 and the user program's wait
 * returned EINVAL, and how getpid came to be written into slot 8.
 *
 * Checking it needs one thing a table cannot lie about: the functions
 * themselves.  Each line below names a syscall and the number a user program
 * passes for it, and the numbers are 4.3BSD's.  A table that drifts fails
 * here rather than in a baffling place later.
 */
sysent_ok()
{
	static struct { int num; int (*fn)(); char *name; } want[] = {
		{ 1, (int (*)())sys_exit_, "exit" },
		{ 2, sys_fork, "fork" },
		{ 3, read, "read" },
		{ 5, open, "open" },
		{ 6, close, "close" },
		{ 7, wait, "wait" },
		{ 17, obreak, "brk" },
		{ 64, getpagesize, "getpagesize" },
		{ 71, smmap, "mmap" },
		{ 73, munmap, "munmap" },
		{ 74, mprotect, "mprotect" },
		{ 75, madvise, "madvise" },
		{ 78, mincore, "mincore" },
		{ 148, setquota, "setquota" },
		{ 149, qquota, "quota" },
		{ 84, wait, "wait" },
		{ 8, creat, "creat" },
		{ 10, unlink, "unlink" },
		{ 11, execv, "execv" },
		{ 12, chdir, "chdir" },
		{ 13, otime, "time" },
		{ 15, chmod, "chmod" },
		{ 19, lseek, "lseek" },
		{ 18, stat, "stat" },
		{ 20, getpid, "getpid" },
		{ 37, kill, "kill" },
		/*
		 * The numbers libc's stubs pass.  Nine of these were wired
		 * at the number the *kernel's own* checks call them with, or
		 * not at all -- so a userland stat() returned EINVAL while
		 * the kernel's stat() test passed.  Naming them here is what
		 * stops the two views from drifting apart again.
		 */
		{ 24, getuid, "getuid" },
		{ 36, sync, "sync" },
		{ 38, stat, "stat" },
		{ 47, getgid, "getgid" },
		{ 60, umask, "umask" },
		{ 61, chroot, "chroot" },
		{ 62, fstat, "fstat" },
		{ 81, getpgrp, "getpgrp" },
		{ 82, setpgrp, "setpgrp" },
		{ 89, getdtablesize, "getdtablesize" },
		{ 40, lstat, "lstat" },
		{ 41, dup, "dup" },
		{ 54, ioctl, "ioctl" },
		{ 90, dup2, "dup2" },
		{ 108, sigvec, "sigvec" },
		{ 109, sigblock, "sigblock" },
		{ 110, sigsetmask, "sigsetmask" },
		{ 59, execve, "execve" },
		{ 66, sys_vfork, "vfork" },
		{ 116, gettimeofday, "gettimeofday" },
		/*
		 * The file-manipulation calls.  These were the ones the
		 * table simply did not reach: mkdir, rmdir, rename,
		 * truncate, utimes and access all had finished
		 * implementations in ufs_syscalls.c while the table stopped
		 * at 116, so libc's stubs got EINVAL for calls the kernel
		 * could already carry out.  Checking them here against the
		 * numbers in <sys/syscall.h> is what keeps a slot from being
		 * filled at the wrong index.
		 */
		{ 21, smount, "mount" },
		{ 22, umount, "umount" },
		{ 33, saccess, "access" },
		{ 123, fchown, "fchown" },
		{ 124, fchmod, "fchmod" },
		{ 128, rename, "rename" },
		{ 129, truncate, "truncate" },
		{ 130, ftruncate, "ftruncate" },
		{ 136, mkdir, "mkdir" },
		{ 137, rmdir, "rmdir" },
		{ 138, utimes, "utimes" },
		/*
		 * The socket layer.  Each of these sits at the number the C
		 * library's stubs pass, which is what makes socket(2) call
		 * socket() and not, say, accept().  Checked here because a
		 * slot filled at the wrong index is silent otherwise: the
		 * program gets a plausible answer from the wrong routine.
		 */
		{ 42, pipe, "pipe" },
		{ 120, readv, "readv" },
		{ 121, writev, "writev" },
		{ 97, socket, "socket" },
		{ 98, connect, "connect" },
		{ 99, accept, "accept" },
		{ 101, send, "send" },
		{ 102, recv, "recv" },
		{ 104, bind, "bind" },
		{ 105, setsockopt, "setsockopt" },
		{ 106, listen, "listen" },
		{ 113, recvmsg, "recvmsg" },
		{ 114, sendmsg, "sendmsg" },
		{ 118, getsockopt, "getsockopt" },
		{ 125, recvfrom, "recvfrom" },
		{ 133, sendto, "sendto" },
		{ 134, shutdown, "shutdown" },
		{ 135, socketpair, "socketpair" },
		{ 141, getpeername, "getpeername" },
		{ 146, killpg, "killpg" },
		{ 112, sigstack, "sigstack" },
		{ 150, getsockname, "getsockname" },
		/*
		 * The syscall surface, completed.  Each of these had a
		 * finished body and an empty slot, so libc's stub returned
		 * EINVAL for a call the kernel could already do -- and
		 * nothing noticed, because a slot with no entry looks exactly
		 * like a slot with the wrong entry from the outside.  Naming
		 * them here is what makes a slot filled at the wrong index a
		 * boot failure rather than a program calling one routine and
		 * getting another.
		 */
		{ 26, ptrace, "ptrace" },
		{ 44, profil, "profil" },
		{ 51, acct, "acct" },
		{ 72, ovadvise, "vadvise" },
		{ 76, vhangup, "vhangup" },
		{ 79, getgroups, "getgroups" },
		{ 80, setgroups, "setgroups" },
		{ 87, gethostname, "gethostname" },
		{ 88, sethostname, "sethostname" },
		{ 92, fcntl, "fcntl" },
		{ 93, select, "select" },
		{ 95, fsync, "fsync" },
		{ 96, setpriority, "setpriority" },
		{ 100, getpriority, "getpriority" },
		{ 117, getrusage, "getrusage" },
		{ 122, settimeofday, "settimeofday" },
		{ 140, adjtime, "adjtime" },
		{ 142, gethostid, "gethostid" },
		{ 143, sethostid, "sethostid" },
		{ 144, getrlimit, "getrlimit" },
		{ 145, setrlimit, "setrlimit" },
	};
	register int i, bad;

	bad = 0;
	for (i = 0; i < sizeof (want) / sizeof (want[0]); i++) {
		if (want[i].num >= nsysent) {
			printf("        %s: %d is past the table (%d)\n",
			    want[i].name, want[i].num, nsysent);
			bad = 1;
			continue;
		}
		if (sysent[want[i].num].sy_call != want[i].fn) {
			printf("        %s is at %d, not %d\n",
			    want[i].name,
			    (int)sysent[want[i].num].sy_call, (int)want[i].fn);
			bad = 1;
		}
	}
	return (!bad);
}

/*
 * run_user() -- copy the program template to USER_VA and go.
 *
 * The copy is what makes this a real user program rather than the kernel
 * executing privileged code with a different CS: the bytes the CPU fetches
 * come from the user region, and the pointer the kernel validates in
 * sys_write_ is in that region too.
 */
extern	char	uprog[];
extern	char	uprog_end[];

run_user()
{
	extern int pmap_demand();
	register char	*d;
	register char	*s;
	register int	n, o;

	/*
	 *	DEMAND THE PAGES FIRST.  A forked process starts with an
	 *	EMPTY window now -- process 0 is no longer a copy source, so
	 *	there is nothing to inherit -- and a kernel store to an
	 *	unmapped window is a panic, not a fault.  This copy used to
	 *	land in whatever the identity mapping had at USER_VA.
	 *
	 *	Returns non-zero if a page could not be made, which the
	 *	caller reports: a machine without the memory for a program
	 *	cannot run one, and that is worth saying rather than dying.
	 */
	for (o = 0; o < uprog_end - uprog; o += NBPG)
		if (pmap_demand(u.u_procp->p_ndx,
		    (unsigned)(USER_VA + o)) != 1)
			return (1);

	/*
	 *	AND THE STACK PAGE, which is nowhere near the program's text.
	 *
	 *	enter_user() hands the process USRSTACK - 64, and the first
	 *	thing crt0 does is read argc there.  Nothing used to demand
	 *	that page and nothing had to: the identity map made every
	 *	address below the top of RAM real, so the top of the user
	 *	region was memory on any machine with enough of it.  With the
	 *	window at 1GB it is not, and the program faults on its first
	 *	instruction -- measured as `fault 40800000 not served: code 6
	 *	pte 0', which is USRSTACK itself.
	 *
	 *	Demanded with room to spare: a few pages, because the boot
	 *	program pushes before it does anything else and a single page
	 *	would make the boundary a trap.
	 */
	for (o = NBPG; o <= 8 * NBPG; o += NBPG)
		if (pmap_demand(u.u_procp->p_ndx,
		    (unsigned)(USER_VA + USER_SZ - o)) != 1)
			return (1);

	d = (char *)USER_VA;
	s = uprog;
	n = uprog_end - uprog;
	while (n-- > 0)
		*d++ = *s++;

	/*
	 * The ring 0 stack for traps must be set before the iret, and it
	 * must be somewhere the kernel is not already using.
	 */
	/*
	 * The ring-0 stack for traps is set by swtchto() to this process's own
	 * kernel stack.  It used to be set here to one global array, which
	 * meant every process's system-call frames landed on the same 4K --
	 * and a sleeping process's context was destroyed by the next process
	 * to make a call.
	 */

	/*
	 *	TWO KILOBYTES BELOW THE TOP, not sixty-four bytes.
	 *
	 *	The template's syscall epilogues did not all pop what they
	 *	pushed, and its error path JUMPED BACK into the verdict block
	 *	that ends with `jb 2f' -- so a failure that kept the carry set
	 *	re-entered itself for ever, pushing five words each pass.  The
	 *	stack climbed 2KB and walked off the top of the address space.
	 *	Three epilogues are fixed and the error path now exits (see
	 *	locore.s), so nothing drifts any more.
	 *
	 *	The headroom stays, and the reason it stays is that it is the
	 *	reason this was FOUND: the climb used to write into physical
	 *	RAM above USRSTACK, because the identity map made that memory
	 *	real.  With the window ending at USRSTACK it faults instead,
	 *	which turned a silent corruption into a diagnosis.  Sixty-four
	 *	bytes of slack would be enough now; two kilobytes means a
	 *	future miscount in the fixture stays a bug in the fixture
	 *	rather than a machine that stops for no stated reason.
	 */
	{
		register char *fp;

		/*
		 * The boot flags reach init the way a VAX passes them in r11.
		 * This machine's init reads them from argv[1] instead: a '-'
		 * followed by 's' for RB_SINGLE and 'a' for RB_ASKNAME.  The
		 * template runs at ring 3 and cannot read boothowto, so the
		 * string is written here, in the top page of the window above
		 * the template's stack (where the stack, which grows down,
		 * never reaches), and the template is handed its address in
		 * %edi by enter_user().
		 *
		 * Neither bit set gives a bare "-", which is what init has
		 * been passed since the template first ran: howto = 0.
		 */
		fp = (char *)(USER_VA + USER_SZ - 64);
		*fp++ = '-';
		if (boothowto & RB_SINGLE)
			*fp++ = 's';
		if (boothowto & RB_ASKNAME)
			*fp++ = 'a';
		*fp = '\0';
		enter_user(USER_VA, USER_VA + USER_SZ - 2048,
		    (int)(USER_VA + USER_SZ - 64));
	}
	return (0);
}

/*
 * syscall_dispatch -- 4.3BSD's trap-level syscall path, reduced to the part a
 * machine without u_ar0 needs.
 *
 * Upstream's trap() calls the handler and then copies the result out of
 * u.u_r into the saved user registers: r_val1 to R0, r_val2 to R1.  That is
 * the convention almost every 4.3BSD syscall is written to -- read() sets
 * u.u_r.r_val1 = count, getpid() sets it to the pid, fork() sets it to the
 * child's -- so a kernel that does not do the copy compiles all of them,
 * links, and returns garbage to user mode.
 *
 * On the VAX R0 and R1 are u_ar0[] entries in the u area.  Here they are the
 * two words syscall_entry in locore.s writes into the pusha frame, so this is
 * where the bridge belongs.
 */
extern	int	copyin();

/*
 * nosys -- a system call this machine does not have.
 *
 *	4.3BSD's, from machine/trap.c, including the conditional error: the
 *	signal is posted whatever the disposition, and the error is set only
 *	when the process has asked not to be told.  See the long note in
 *	syscall_dispatch() for why it is not "fixed" to be simpler.
 */
nosys()
{
	extern psignal();

	if (u.u_signal[SIGSYS] == SIG_IGN || u.u_signal[SIGSYS] == SIG_HOLD)
		return (EINVAL);
	psignal(u.u_procp, SIGSYS);
	return (0);
}

syscall_dispatch(num, ap)
	int num;
	int *ap;
{
	register int err;

	sys_ret0 = 0;
	sys_ret1 = 0;
	u.u_r.r_val1 = 0;
	u.u_r.r_val2 = 0;

	/*
	 *	A call this machine does not have.
	 *
	 *	4.3BSD routes these through nosys(), which RAISES SIGSYS --
	 *	always -- and sets EINVAL only when the process has said it
	 *	does not want to hear about it:
	 *
	 *		if (u.u_signal[SIGSYS] == SIG_IGN ||
	 *		    u.u_signal[SIGSYS] == SIG_HOLD)
	 *			u.u_error = EINVAL;
	 *		psignal(u.u_procp, SIGSYS);
	 *
	 *	This port returned 22 and said nothing, so a program could not
	 *	tell "this machine does not implement that call" from "that
	 *	call failed" -- and a corrupt syscall number was silently an
	 *	ordinary error instead of the loud one Unix makes it.
	 *
	 *	The odd shape is upstream's and is kept: a process that
	 *	CATCHES SIGSYS gets its handler and no error, so the call
	 *	appears to return 0; a process that ignores the signal gets
	 *	EINVAL.  That is what 4.3BSD does, and a port that "fixed" it
	 *	would be a different system.
	 */
	/*
	 *	THE INDIRECT CALL, slot 0 -- 4.3BSD's `indir'.
	 *
	 *	`syscall(n, arg1, ...)' from libc traps through slot 0 and
	 *	leaves the arguments where they are, so the first word the
	 *	kernel reads as an argument is the number.  The number is taken
	 *	out of the way here and the rest re-dispatched.
	 *
	 *	Upstream routes slot 0 through indir() and libc's stub needs no
	 *	trick; this port's stub used to step %esp over the number
	 *	before trapping, which broke every consumer of the stack
	 *	except the call itself -- a signal delivered on the return
	 *	built its frame four bytes out of step.  Measured: a SIGSYS
	 *	handler entered from syscall(9999) returned and executed zeros
	 *	on its own stack.  libc/i386/sys/syscall.s has the story.
	 */
	if (num == 0) {
		int real;	/* not register: copyin takes its address */

		if (copyin((caddr_t)ap, (caddr_t)&real, sizeof (real)))
			return (EFAULT);
		if (real < 0 || real >= nsysent ||
		    sysent[real].sy_call == 0)
			return (nosys());
		num = real;
		ap++;		/* arg1, which is 4(%esp) at the trap */
	}

	if (num < 0 || num >= nsysent || sysent[num].sy_call == 0)
		return (nosys());

	/*
	 * Two conventions meet here.  Most of this kernel's syscalls return an
	 * errno and put the result in u.u_r (4.3BSD's style); a few of the
	 * port's own set sys_ret0 directly.  And upstream's fork() is *void*,
	 * reporting failure through u.u_error -- whose "return value" in K&R
	 * is whatever happens to be in %eax, which a dispatcher reading the
	 * return as an errno would take as a failure.
	 *
	 * The return value is *ignored*, and that is the point.  4.3BSD's
	 * syscalls are `void': they report through u.u_error and u.u_r, and
	 * on the VAX nothing reads a return value because the trap code looks
	 * at the u area.  Reading one here means reading whatever happens to
	 * be in %eax, which for a void function is the last thing that
	 * touched it -- so a *successful* read() or fork() was reported as a
	 * failure with a random errno.
	 *
	 * Every other convention in this kernel has now been brought to
	 * upstream's: the handler sets u.u_error and u.u_r, and this is the
	 * only place either is read.
	 */
	/*
	 * u.u_ap is where every 4.3BSD syscall reads its arguments from, and
	 * until now nothing set it on this path.  The kernel-side tests in
	 * init_main.c set it by hand to a local struct; a real int $0x80 did
	 * not, so every syscall that took an argument read whatever the u area
	 * last happened to hold.
	 *
	 * That was invisible because the only such syscall the user program
	 * made was exit(), and exit(0)'s argument came out as 0 by luck.  A
	 * syscall whose argument is a *pointer* would not have been lucky.
	 *
	 * ap points just past the return-address word the user pushed, so
	 * ap[0] is the first argument -- the same layout the VAX's
	 * u_ar0-based trap code produces.  It is the SOURCE of the copy
	 * below, not what u_ap ends up pointing at.
	 */
	/*
	 * COPY THE ARGUMENTS INTO THE KERNEL, and point u_ap at the copy.
	 *
	 *	4.3BSD does this in trap.c:231 --
	 *
	 *		if ((i = callp->sy_narg * sizeof (int)) &&
	 *		    (u.u_error = copyin(params, (caddr_t)u.u_arg,
	 *			(u_int)i)) != 0)
	 *			... fail ...
	 *
	 *	-- and u_ap is u_arg for the life of the process
	 *	(init_main.c:79).  This port pointed u_ap straight at the
	 *	user's stack instead, which works until a service modifies
	 *	its own argument block: execv() writes NULL into the envp
	 *	slot, and that line is upstream's own.  Against a kernel
	 *	copy it is harmless; against user memory it is a kernel
	 *	write to an address nobody validated.
	 *
	 *	So the copy is not an optimisation -- it is what makes the
	 *	services that already assume ownership of their arguments
	 *	correct.  sy_narg is at most 6 in this table and u_arg holds
	 *	8, and a failed copyin is reported before the call is made,
	 *	not after it has half-run.
	 */
	if (sysent[num].sy_narg > 0) {
		err = copyin((caddr_t)ap, (caddr_t)u.u_arg,
		    (u_int)sysent[num].sy_narg * sizeof (int));
		if (err) {
			u.u_error = err;
			return (err);
		}
	}
	u.u_ap = u.u_arg;
	/*
	 *	And say so, once, from the one place a real int $0x80 reaches.
	 *
	 *	Kernel-side self-tests set u_ap by hand and call a handler
	 *	directly, so they never come through here -- which is what
	 *	makes this assertion safe to state: if this function ran, a
	 *	user process made a system call, and its arguments must now be
	 *	in the kernel's own u_arg with u_ap pointing there.
	 *
	 *	Before this was true, u_ap was the user's stack pointer, so
	 *	this check is the one that would have failed: execv() writes
	 *	NULL through u_ap, and against user memory that is a kernel
	 *	write to an address nothing validated.
	 */
	{
		static int apchk = 0;

		if (!apchk) {
			apchk = 1;
			check("the dispatcher points u_ap at its own argument copy",
			    u.u_ap == u.u_arg);
		}
	}

	/*
	 * Arm the non-local exit before running the system call.
	 *
	 * 4.3BSD does exactly this on every system call, in trap.c
	 * (sys/vax/trap.c:238):
	 *
	 *	if (setjmp(&u.u_qsave)) {
	 *		if (u.u_error == 0 && u.u_eosys != RESTARTSYS)
	 *			u.u_error = EINTR;
	 *	} else {
	 *		u.u_eosys = NORMALRETURN;
	 *		(*callp->sy_call)();
	 *	}
	 *
	 * and it is what lets a sleep() abandon the call: sleep()'s
	 * `longjmp(&u.u_qsave)' has to land somewhere that knows how to
	 * finish a system call, and without this it landed on whatever the
	 * label last held.  Measured: adding the sleep-side longjmp alone
	 * panicked the machine inside the first ping -- "trap, pc f000ff53",
	 * the classic garbage label -- because recvfrom() reaches
	 * soreceive() without setting one of its own.
	 *
	 * A RESTARTSYS that nothing consumed was the other half: 4.3BSD
	 * rewinds the program counter and runs the instruction again.  Here
	 * the call is simply made again from the top, which is the same thing
	 * -- the arguments are still in u.u_ap, and the paths that set
	 * RESTARTSYS only do so when nothing was transferred (rwuio checks
	 * uio_resid first).
	 */
	u.u_error = 0;
	u.u_eosys = NORMALRETURN;
	if (setjmp(&u.u_qsave)) {
		if (u.u_error == 0 && u.u_eosys != RESTARTSYS)
			u.u_error = EINTR;
	} else
		(void) sysent[num].sy_call();
	/*
	 * A restart is for a call that was interrupted by something with
	 * nothing to tell the process.  A pending signal is the opposite:
	 * it exists precisely so that the call is abandoned and the signal
	 * is delivered on the way back to user mode.
	 *
	 * Restarting in that case livelocks.  Measured, and it is not subtle:
	 * ^C during a blocked read, rwuio sets RESTARTSYS, sleep() longjmps
	 * here, the bit is still in p_sig because sleep() deliberately leaves
	 * it for sendsig(), so the read is started again, sleeps again, is
	 * interrupted again, and the machine spins between read() and sleep()
	 * for ever -- never reaching userret(), which is the only place
	 * sendsig() can run.  The console went dead, the shell never got its
	 * interrupt, and a monitor dump caught the CPU in the kernel inside
	 * read with no output after the ^C.
	 *
	 * So the signal wins: the call returns EINTR and userret() delivers.
	 */
	/*
	 * SIGPAUSE IS NEVER RESTARTED.
	 *
	 *	sigpause sleeps and returns when a signal arrives; it is a
	 *	suspension, not a transfer, so there is nothing to resume.
	 *	Restarting it is not merely pointless, it is a deadlock: the
	 *	signal has been consumed by the time the restart runs, so the
	 *	second sigpause enters its sleep with p_sig clear and nothing
	 *	left to wake it.  Measured, and it is what kept init from
	 *	reaching /etc/rc: the boot's own shutdown() calls sleep(5),
	 *	whose SIGALRM woke it, whose handler ran, and then the
	 *	restarted sigpause slept for ever --
	 *
	 *		SLPPAUSE pid 6 sig 0         (first sleep)
	 *		PSIGA    pid 6 stat 1 pri 40 (the alarm)
	 *		SENDA    pid 6 mask 0        (handler entered)
	 *		SLPPAUSE pid 6 sig 0         (restarted, and stuck)
	 *
	 *	EINTR is what 4.3BSD's arrangement produces by a different
	 *	route: upstream's sigpause never returns and the sleep's
	 *	longjmp leaves u_eosys alone, so trap.c returns to the
	 *	instruction after the trap and libc's `while (!ringring)' sees
	 *	the handler's flag.  This kernel sets RESTARTSYS in sleep(),
	 *	so the equivalent has to be said here.
	 */
	if (num == SYS_sigpause && u.u_eosys == RESTARTSYS) {
		u.u_eosys = NORMALRETURN;
		u.u_error = EINTR;
	}
	if (u.u_eosys == RESTARTSYS && u.u_error == 0) {
		/*
		 * Run the call again -- but in user mode, which is 4.3BSD's
		 * arrangement and not a detail.
		 *
		 *	Restarting here, inside the kernel, cannot coexist with
		 *	delivering the signal: the signal is delivered by
		 *	sendsig() at userret(), and the only way out of this
		 *	function to userret() is to return.  A loop here never
		 *	gets there, which is what livelocked this machine
		 *	before (see the comment above).
		 *
		 *	The alternative that was tried -- forcing EINTR
		 *	whenever a signal is pending -- does reach userret(),
		 *	but it overrides the program's own choice: a handler
		 *	installed without SV_INTERRUPT asked for the call to be
		 *	restarted after the handler runs, and got EINTR
		 *	instead.
		 *
		 *	So: rewind the user program counter to the syscall
		 *	instruction, note that the return path must use it, and
		 *	let the signal be delivered.  The handler's frame saves
		 *	the rewound PC, so sigreturn() resumes at the syscall
		 *	and it runs again -- which is exactly RESTARTSYS.
		 *
		 *	Two bytes is the size of the trap instruction itself:
		 *	CD 80 (int $0x80).  The saved PC points past it.
		 */
		u.u_eosys = NORMALRETURN;
		u.u_pcb.pcb_eip -= 2;	/* back to the int $0x80 */
		restart_sysno = num;	/* and the number it will ask for */
		restart_pending = 1;
	}
	err = u.u_error;
	if (err == 0) {
		sys_ret0 = u.u_r.r_val1;
		sys_ret1 = u.u_r.r_val2;
	}
	return (err);
}
