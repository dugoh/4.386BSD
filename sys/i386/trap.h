/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)trap.h	7.3 (Berkeley) 7/11/87
 */

/*
 * trap.h -- trap type values and the codes signal.h needs, for the i386.
 *
 * 4.3BSD's vax/trap.h numbers the VAX's own faults (T_RESADFLT,
 * T_PRIVINFLT, T_RESOPFLT ...) and signal.h includes this header for the
 * ILL_* and FPE_* codes it derives from them.  The names are kept, because
 * machine-independent code uses them; the meanings are the i386's nearest
 * equivalents, and where the VAX has no counterpart the i386 exception that
 * plays that role is named.
 *
 * The kernel's own trap() prints the Intel vector number, not these; these
 * are the codes handed to a process in si_code when a signal is raised.
 */

#ifndef _I386_TRAP_H_
#define _I386_TRAP_H_

/*
 * Trap type values.  Kept in the VAX's numbering where the meaning carries
 * over, so that code comparing against T_BPTFLT still works.
 */
#define	T_RESADFLT	0		/* addressing fault (i386: #GP/#PF) */
#define	T_PRIVINFLT	1		/* privileged instruction fault */
#define	T_RESOPFLT	2		/* invalid opcode */
/* definitions for <sys/signal.h> */
#define	    ILL_RESAD_FAULT	T_RESADFLT
#define	    ILL_PRIVIN_FAULT	T_PRIVINFLT
#define	    ILL_RESOP_FAULT	T_RESOPFLT

#define	T_BPTFLT	3		/* breakpoint (int3) */
#define	T_XFCFLT	4		/* no i386 counterpart */
#define	T_SYSCALL	5		/* int $0x80 */
#define	T_ARITHTRAP	6		/* x87 exception */
#define	T_ASTFLT	7		/* software ast delivery */
#define	T_SEGFLT	8		/* stack fault / not present */
#define	T_PROTFLT	9		/* general protection */
#define	T_TRCTRAP	10		/* debug exception, single step */
#define	T_COMPATFLT	11		/* no i386 counterpart */
#define	T_PAGEFLT	12		/* page fault */
#define	T_KSP_notpr	13		/* kernel stack not valid */
#define	T_KDBTRAP	14		/* debugger trap */

/*
 * Arithmetic fault codes for SIGFPE, after the i386 x87 exception.
 */
#define	FPE_INTOVF_TRAP	0x1		/* integer overflow (into) */
#define	FPE_INTDIV_TRAP	0x14		/* integer divide by zero */
#define	FPE_FLTINV_TRAP	0x7b		/* invalid operation */
#define	FPE_FLTDIV_TRAP	0x77		/* divide by zero */
#define	FPE_FLTOVF_TRAP	0x78		/* overflow */
#define	FPE_FLTUND_TRAP	0x79		/* underflow */
#define	FPE_FLTRES_TRAP	0x7a		/* precision lost */
#define	FPE_FLTSUB_TRAP	0x7c		/* subscript out of range */

/*
 *	The FAULT family, which this machine NEVER DELIVERS.
 *
 *	The VAX has two kinds of arithmetic exception: a TRAP, taken with the
 *	instruction's state intact, and a FAULT, taken after a microcode
 *	sequence has overwritten registers.  Its trap.h therefore defines both
 *	families, and machine-independent 4.3BSD code switches on both -- the
 *	Fortran front end's constant-expression handler is one:
 *
 *		case FPE_FLTOVF_TRAP:
 *		case FPE_FLTOVF_FAULT:
 *			message = "floating overflow"; break;
 *
 *	The i386 has no such split.  An x87 exception arrives as #MF and the
 *	codes above are the x87 status-word bits, so nothing here can ever
 *	produce a FAULT code -- which is why this file did not define them,
 *	and why f77pass1 stopped with "FPE_FLTOVF_FAULT undefined" the moment
 *	<machine/trap.h> stopped being the VAX's.
 *
 *	They are defined, with the VAX's values and no meaning, for the same
 *	reason machparam.h defines KERNBASE: machine-independent code refers to
 *	them, and an undefined name is a compile error a long way from its
 *	cause.  A switch arm that can never match is harmless; a file that will
 *	not build is not.
 */
#define	FPE_INTOVF_FAULT	0x8	/* no i386 counterpart */
#define	FPE_FLTOVF_FAULT	0x8	/* no i386 counterpart -- same value on the
					 * VAX too: FPE_INTOVF_FAULT is the same
					 * 0x8 there, so the collision is the
					 * VAX's and not a transcription slip */
#define	FPE_FLTDIV_FAULT	0x9	/* no i386 counterpart */
#define	FPE_FLTUND_FAULT	0xa	/* no i386 counterpart */

#endif /* _I386_TRAP_H_ */
