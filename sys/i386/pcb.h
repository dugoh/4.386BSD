/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)pcb.h	7.1 (Berkeley) 6/5/86
 */

/*
 * pcb.h -- i386 process control block.
 *
 * 4.3BSD's vax/pcb.h saves sixteen general registers, the PC and PSL, three
 * stack pointers and four address-translation registers, because that is
 * what a VAX context is: the hardware has registers for all of it.
 *
 * An i386 context is much smaller, and for a specific reason: the CPU's
 * general registers are already saved by the interrupt entry path, on the
 * process's own kernel stack.  So what survives a switch is a *stack
 * pointer* -- the rest of the context is the stack it points at.  That is
 * the same economy Jolitz describes for 386BSD's swtch(): save what the
 * compiler does not treat as scratch and nothing else.
 *
 * The address space is one field, pcb_cr3, because the whole of it is a
 * page directory's physical address.
 *
 * THE USER'S REGISTERS, AND WHY THEY ARE AN ARRAY.  pcb_reg holds the user
 * state as machine/reg.h defines it: a dense block in pusha order, plus PC,
 * PS and the user's ESP.  It is the trap frame -- filled by saveuframe()
 * from the hardware's frame at every entry, and the thing a debugger reads
 * and writes through ptrace().  Upstream's u_ar0 points at the VAX's save
 * block for the same reason: there has to be one place, addressable by
 * index, holding what the user will resume with.
 *
 * It is an array and not eight named ints because ptrace's PT_READ_U and
 * PT_WRITE_U address it by *offset*, and because a debugger wants every
 * register -- including the two the kernel itself never needs, ecx and edx.
 * The names below keep every existing `u.u_pcb.pcb_eip' reading the same.
 *
 * The names that mean the same thing on both machines are kept --
 * pcb_ksp, pcb_szpt, pcb_sswap, pcb_sigc -- so machine-independent code
 * that touches them (mostly the swap scheduler) reads unchanged, and
 * pcb_ksp stays the FIRST member: locore.s indexes it at 0(%edx).
 */

#ifndef _I386_PCB_H_
#define _I386_PCB_H_

#include <machine/reg.h>	/* NIPCREG and the register indices */

struct pcb
{
	int	pcb_ksp;	/* kernel stack pointer: the switch point */
	int	pcb_cr3;	/* physical address of the page directory */
	int	pcb_reg[NIPCREG];	/* the user's registers: the trap frame */
/*
 * Software pcb (extension), keeping 4.3BSD's names.
 */
	int	pcb_szpt;	/* number of pages of user page table */
	int	*pcb_sswap;	/* swap area, if any */
	int	pcb_sigc[5];	/* pending signal codes */
};

/*
 * The register names, as this tree's own files already spell them.
 * `u.u_pcb.pcb_eip' is pcb_reg[PC] and nothing else; these are aliases,
 * not storage.
 */
#define	pcb_edi		pcb_reg[EDI]
#define	pcb_esi		pcb_reg[ESI]
#define	pcb_ebp		pcb_reg[EBP]
#define	pcb_ebx		pcb_reg[EBX]
#define	pcb_edx		pcb_reg[EDX]
#define	pcb_ecx		pcb_reg[ECX]
#define	pcb_eax		pcb_reg[EAX]
#define	pcb_eip		pcb_reg[PC]
#define	pcb_eflags	pcb_reg[PS]
#define	pcb_esp		pcb_reg[ESP]

/*
 * pcb_eax is not just a register, it is the system call's return value --
 * and for sendsig() that is the difference between a signal frame that
 * reports the truth and one that does not.  A signal delivered on the way
 * back from a system call builds the handler's frame from this pcb, and a
 * system call's return convention is eax plus the carry flag -- so a frame
 * built from a pcb snapshotted at *entry* hands the handler the pre-call
 * eax and a pre-call carry.  Every syscall that failed and was interrupted
 * then reported success to the code that made it.  Measured: wait()
 * interrupted by SIGALRM with SV_INTERRUPT returned 0 instead of -1/EINTR.
 *
 * saveuresult() exists for that reason and rewrites pcb_eax and pcb_eflags
 * on the way out.
 */

/*
 * THE x87 IS SWITCHED -- but its state is NOT in the pcb.
 *
 *	A 108-byte area used to be described here, "beside the pcb", and for a
 *	long time it was described and never built.  It now exists, and it
 *	lives in struct user instead -- see u_fpsave in <sys/user.h>.  Two
 *	reasons, both structural rather than stylistic:
 *
 *	  usave[ndx] = u runs on every switch, so a field in u is carried to
 *	  the right process for free; a field here would need a second copy
 *	  step, and copying the pcb on its own is not what a switch does.
 *
 *	  core() writes struct user, so the FPU state lands in a core file
 *	  without core() knowing anything about the x87.
 *
 *	The modes below are kept because they name the question the kernel
 *	asks ("does this process have state worth restoring") even though the
 *	flag itself is spelled u_fpsaved.
 */
#define	FPU_NONE	0	/* no floating point used */
#define	FPU_USED	1	/* state is live */

#endif /* _I386_PCB_H_ */
