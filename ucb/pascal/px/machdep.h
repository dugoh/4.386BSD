/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)machdep.h	5.2 (Berkeley) 11/12/86
 */

/*
 *	i386 port notes.
 *
 *	The 4.4BSD-Lite interpreter in this tree keeps the Pascal stack in
 *	its own array rather than on the machine stack.  The release's
 *	4.3BSD px used ${MACHINE}.sed and the VAX hardware stack; that does
 *	not exist here.  The i386 arm below is the 4.4BSD-Lite model with
 *	the 386's 4-byte alignment:
 *
 *	  - push2 occupies one longword.  The stack is a union of short *,
 *	    long * and double *, and a two-byte item that moved the pointer
 *	    by two would leave every later long unaligned.  A longword slot
 *	    keeps the stack aligned and pop2() returns its low half (DEC11
 *	    order, as on the VAX).
 *	  - DEC11 is the little-endian family: the low half is the value.
 *	  - PCLONGVAL reads a long from the instruction stream, which pi
 *	    aligns on short boundaries only; x86 allows the unaligned read.
 *
 *	The old cpp of 4.3BSD has no #elif or #error; the arms are nested
 *	#ifdefs for that reason.
 */

#ifdef ADDR32
#define pushaddr(x)	push4((long)(x))
#define popaddr()	(char *)pop4()
#endif ADDR32
#ifdef ADDR16
#define pushaddr(x)	push2((short)(x))
#define popaddr()	(char *)pop2()
#endif ADDR16

#define popfile()	(FILE *)(popaddr())

/*
 * Machine specific macros for reading quantities from the
 * interpreter instruction stream. Operands in the instruction
 * stream are aligned to short, but not long boundaries. Blockmarks
 * are always long aligned. Stack alignment indicates whether the
 * stack is short or long aligned. Stack alignment is assumed to
 * be no more than long aligned for ADDR32 machines, short aligned
 * for ADDR16 machines.
 */
#ifdef i386
#   define ALIGNMENT		4
#   define PCLONGVAL(target)	target = *pc.lp++
#   define GETLONGVAL(target, srcptr) target = *(long *)(srcptr)
#   define STACKALIGN(target, value) target = ((value) + 3) &~ 3
#else
#ifdef vax
#   define ALIGNMENT		2
#   define PCLONGVAL(target)	target = *pc.lp++
#   define GETLONGVAL(target, srcptr) target = *(long *)(srcptr)
#   define STACKALIGN(target, value) target = ((value) + 1) &~ 1
#else
#ifdef mc68000
#   define ALIGNMENT		2
#   define PCLONGVAL(target)	target = *pc.lp++
#   define GETLONGVAL(target, srcptr) target = *(long *)(srcptr)
#   define STACKALIGN(target, value) target = ((value) + 1) &~ 1
#else
#ifdef pdp11
#   define ALIGNMENT		2
#   define PCLONGVAL(target)	target = *pc.lp++
#   define GETLONGVAL(target, srcptr) target = *(long *)(srcptr)
#   define STACKALIGN(target, value) target = ((value) + 1) &~ 1
#else
#ifdef tahoe
#   define ALIGNMENT		4
#   define PCLONGVAL(target)	target = *pc.sp++ << 16, target += *pc.usp++
#   define GETLONGVAL(target, srcptr) \
	tsp = (short *)(srcptr), \
	target = *tsp++ << 16, target += *(unsigned short *)tsp
#   define STACKALIGN(target, value) target = ((value) + 3) &~ 3
#endif tahoe
#endif pdp11
#endif mc68000
#endif vax
#endif i386

#ifdef pdp11
#   define popint	pop2
#   define pushint	push2
#else
#   define popint	pop4
#   define pushint	push4
#endif

#define	STACKSIZE	100000
#define	setup()		{ \
	extern char *malloc(); \
	stack.cp = STACKSIZE + malloc((unsigned)STACKSIZE); \
	}

#ifdef i386
#   define push2(x)	(*--stack.lp) = (x)
#   define pop2()	(*stack.lp++)
#else
#ifdef tahoe
#   define push2(x)	((*--stack.lp) = (x) << 16)
#   define pop2()	((*stack.lp++) >> 16)
#else
#   define push2(x)	(*--stack.sp) = (x)
#   define pop2()	(*stack.sp++)
#endif tahoe
#endif i386

#define push4(x)	(*--stack.lp)  = (x)
#define push8(x)	(*--stack.dbp) = (x)
#define pushsze8(x)	(*--stack.s8p) = (x)
#define pushsp(x)	(stack.cp -= (x))
#define pop4()		(*stack.lp++)
#define pop8()		(*stack.dbp++)
#define popsze8()	(*stack.s8p++)
#define popsp(x)	(void)(stack.cp += (x))
#define	enableovrflo()	/*nop*/
#define	disableovrflo()	/*nop*/
