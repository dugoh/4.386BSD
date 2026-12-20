/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)psl.h	7.2 (Berkeley) 12/10/87
 */

/*
 * i386/psl.h -- the processor status word.
 *
 * On the VAX this header names the bits of the PSL: the condition codes,
 * the interrupt priority level, the processor status and current modes.  The
 * kernel uses them to build a mask for spl*(), to test the result of an
 * arithmetic operation, and to describe a saved trap frame.
 *
 * The i386's counterpart is EFLAGS, and the bits that matter here are the
 * same four condition codes in the same positions -- which is not a
 * coincidence, the 8086 was designed to make 8080 and PDP-11 code
 * transliterate, and the PDP-11 is the VAX's ancestor.
 *
 * Deliberately absent: PSL_IPL.  The VAX has a three-bit interrupt priority
 * in the PSL and spl*() sets it; this machine has one interrupt-enable bit
 * in EFLAGS and no ladder, so spl*() masks and unmasks in software (see
 * locore.s).  Naming a priority field that does not exist would be worse
 * than leaving it out.
 */

#ifndef _MACHINE_PSL_H_
#define _MACHINE_PSL_H_

#define	PSL_C		0x00000001	/* carry bit */
#define	PSL_V		0x00000800	/* overflow bit */
#define	PSL_Z		0x00000040	/* zero bit */
#define	PSL_N		0x00000080	/* sign (negative) bit */
#define	PSL_ALLCC	0x000008c1	/* all cc bits */

#define	PSL_T		0x00000100	/* trace enable bit */
#define	PSL_I		0x00000200	/* interrupt enable bit */
#define	PSL_D		0x00000400	/* direction bit (string ops) */
#define	PSL_IPL		0x00000200	/* the one interrupt bit, under the
					   VAX's name, so callers read alike */

/*
 * The flags a process is allowed to set on itself, and the ones it is not.
 *
 * Upstream's pair, PSL_USERSET and PSL_USERCLR, answer "which bits may a
 * debugger write through ptrace(PT_WRITE_U)".  The answer here is the
 * condition codes, the trap flag, the interrupt flag and the direction
 * flag -- the bits that describe what the program is doing rather than what
 * the machine is allowed to do.
 *
 * Everything outside PSL_USERSET is kept as it was rather than cleared, and
 * that is not laziness: EFLAGS bit 1 is reserved and MUST be 1, so a word
 * that cleared it would make the iret that resumes the process raise a
 * general protection fault.  Clearing privileged bits by writing zeros
 * would do exactly that, which is why sys_process.c preserves the old word
 * for everything it does not own.
 */
#define	PSL_USERSET	(PSL_C|PSL_V|PSL_Z|PSL_N|PSL_T|PSL_I|PSL_D)

#endif /* _MACHINE_PSL_H_ */
