/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)reg.h	7.2 (Berkeley) 1/13/87
 */

/*
 * i386/reg.h -- the user's saved registers, named.
 *
 * On the VAX this header defines struct regs -- the hardware register block
 * the kernel builds on the stack when it takes an interrupt or a trap -- and
 * the offsets into it.  Kernel code reached the user's registers through
 * u.u_ar0, a pointer into that block: `u.u_ar0[PC]' is where a fault's pc
 * lives and `u.u_ar0[R0]' is how a system call returned its value.
 *
 * The offsets there are NEGATIVE and lie about their own base: R0 is -18
 * because u_ar0 does not point at R0, it points *past* the block, at the
 * word after R13.  That is a VAX fact -- the trap handler's save block and
 * the u area are laid out so that one pointer can reach both directions --
 * and it does not port.  This machine's frame has no such shape, so the
 * offsets here are a plain array index from zero and there is no arithmetic
 * on them anywhere.
 *
 * WHAT THE BLOCK IS.  The pcb holds the user's registers as
 * pcb_reg[NIPCREG], and that array IS the trap frame: it is filled from the
 * hardware's pusha frame at every entry to the kernel and read back when
 * the process next runs.  The two layouts are related by one translation,
 * which lives in saveuframe() alone:
 *
 *	the hardware frame, as trap.c and locore.s document it
 *
 *	    E+0  edi	E+4  esi	E+8  ebp	E+12 saved esp
 *	    E+16 ebx	E+20 edx	E+24 ecx	E+28 eax
 *	    E+32 vector	E+36 error	E+40 eip	E+44 cs
 *	    E+48 eflags	E+52 user esp	E+56 ss
 *
 *	become, in the pcb, a dense array with no dead slots
 *
 *	    pcb_reg[EDI] esi ebp ebx edx ecx eax PC PS ESP
 *
 * Four words of the hardware frame are dropped: `vector' and `error' are
 * about the trap, not the program, and cs and ss are fixed by the GDT in
 * user mode (0x18 and 0x20).  Nothing else is lost -- which matters,
 * because a debugger reading a stopped process's registers is reading this
 * array, and a register that is not here cannot be shown.
 *
 * ESP is the USER stack pointer (the frame's E+52), not the kernel's.  The
 * VAX called it SP once the frame was understood as the user's.
 */

#ifndef _MACHINE_REG_H_
#define _MACHINE_REG_H_

/*
 * The array is indexed in pusha order -- edi first, eax last -- because
 * that is the order the hardware pushes them and the order the translation
 * in saveuframe() walks.  Then the three that are not part of pusha.
 */
#define	EDI	0
#define	ESI	1
#define	EBP	2
#define	EBX	3
#define	EDX	4
#define	ECX	5
#define	EAX	6
#define	PC	7
#define	PS	8
#define	ESP	9

#define	NIPCREG	10

/*
 * The VAX's name for the user stack pointer, kept because 4.3BSD's own
 * machine-independent code says SP and a reader looking for it should find
 * it.  It is the same index.
 */
#define	SP	ESP

/*
 * The registers a debugger may write through ptrace(PT_WRITE_U), and the
 * only ones.  Upstream's ipcreg[] is exactly the set u_ar0 covers; here it
 * is every slot of the block, because the block holds nothing else.
 *
 * This is defined only where IPCREG is defined, which is sys_process.c --
 * the same guard upstream uses.  Elsewhere these are plain macros and no
 * storage is declared.
 */
#ifdef IPCREG
int	ipcreg[NIPCREG] = {
	EDI, ESI, EBP, EBX, EDX, ECX, EAX, PC, PS, ESP
};
#endif

#endif /* _MACHINE_REG_H_ */
