/*
 * machdefs.h
 *
 * Machine definitions for f77 compiler, pass 1.  VAX version.
 *
 * University of Utah CS Dept modification history:
 *
 * $Header: machdefs.h,v 2.2 85/01/14 03:41:13 donn Exp $
 * $Log:	machdefs.h,v $
 * Revision 2.2  85/01/14  03:41:13  donn
 * Added changes to make the storage used for constants that are passed
 * as arguments to functions come out read-only.
 * 
 * Revision 2.1  84/07/19  12:55:11  donn
 * Changed comment header to UofU.
 * 
 * Revision 1.3  84/07/02  12:04:42  donn
 * I goofed when I added the original changes for SZFLOAT and SZDOUBLE.
 * Thanks to Raleigh Romine for pointing this out (sigh).
 * 
 * Revision 1.2  84/02/28  20:46:16  donn
 * Added definitions for SZFLOAT and SZDOUBLE, needed by Berkeley changes to
 * produce shorter offsets to variables in machine code.
 * 
 */

#ifndef TARGET
TARGET NOT DEFINED !!!
#endif
#if TARGET!=I386
Target= TARGET OUT OF RANGE!!
#endif

#ifndef FAMILY
FAMILY NOT DEFINED!!!
#endif
#if FAMILY!=PCC && FAMILY!=DMR
Family = FAMILY OUT OF RANGE
#endif

#define SDB 1

#define TYLENG		TYLONG

#define TYINT		TYLONG
#define SZADDR		4
#define SZSHORT		2
#define SZINT		4
#define SZFLOAT		4
#define SZDOUBLE	8

#define SZLONG		4
#define SZLENG		SZLONG

#define ALIADDR SZADDR
#define ALISHORT SZSHORT
#define ALILONG 4
#define ALIDOUBLE 4
#define ALIINT	ALILONG
#define ALILENG	ALILONG

/*
 *	AUTOREG / ARGREG / CARGREG -- the VAX's `fp' and `ap', renumbered.
 *
 *	These are REGISTER INDICES into pcc.i386's rnames[], and that table is
 *
 *		0 %eax  1 %edx  2 %ecx  3 %ebx  4 %esi  5 %edi  6 %ebp  7 %esp
 *		8..15   %st(0)..%st(7)
 *
 *	The VAX values were 13 and 12, which on the VAX are `fp' and `ap' --
 *	correct there, and left in place when the target changed.  Here 13 is
 *	%st(5) and 12 is %st(4), so pass 1 emitted
 *
 *		movl	8(%st(4)),%eax
 *		fstps	v.2-v.1(%st(3))
 *
 *	-- x87 stack registers used as ADDRESS BASES.  Nothing caught it
 *	because an x87 register name in an address position is not a syntax
 *	error to the assembler's parser until it tries to build the operand,
 *	and the earlier checks only asked whether the frame was emitted, not
 *	where it pointed.
 *
 *	6 is %ebp, which is the frame base on this machine (STKREG in
 *	pcc.i386/macdefs.h, and what f1's local.c rewrites AUTO into).  There
 *	is no argument pointer at all, so ARGREG is %ebp too and ARGOFFSET
 *	below carries the "+8 to skip the return address".
 */
#define AUTOREG 6
#define ARGREG 6
#define CARGREG 6
/*
 *	ARGOFFSET -- where the caller's first argument sits, relative to %ebp.
 *
 *	On the VAX it is 4 because `ap' points at the argument-count word and
 *	the first real argument is one word past it.  i386 has no count word,
 *	and after `pushl %ebp; movl %esp,%ebp' the return address is at 4(%ebp)
 *	and the first argument at 8(%ebp).  So 8, not 4.
 *
 *	F77ABI.md ("Arguments") is the argument; getting it wrong reads the
 *	return address as the first argument's address, which is a fault that
 *	looks like a wild pointer rather than an offset.
 */
#define ARGOFFSET 8
#define SAVESPACE 40


#define FUDGEOFFSET 1
#define BITSPERCHAR 8
#define XL 16

#define USETEXT	".text\t0"
#define USECONST	".text\t1"
#define USEBSS	".data\t0"
#define USEINIT	".data\t1"

#define BLANKCOMMON "_BLNK_"

#define LABELFMT "%s:\n"

#define MAXREGVAR 3
#define TYIREG TYLONG
#define MSKIREG  (M(TYSHORT)|M(TYLONG))

#define MAXINT	2147483647
#define MININT  ((-2147483647) - 1)

#define MAXBYTE	255
#define BYTESIZE	8

#define SMALLVAR(x) ((x) < 512)

/*
 * The sizes below are what the rest of the compiler believes, and the
 * emitters write into fixed-width fields.  They are asserted rather than
 * trusted, so that a wrong edit stops the BUILD -- naming this file -- and
 * not later, as an object whose misaligned constants are found by a wrong
 * answer.
 *
 * These are true for i386 and were true for the VAX, which is why they
 * survive the port unchanged.  F77ABI.md records them as the ABI.
 */
#if SZADDR != 4 || SZSHORT != 2 || SZINT != 4 || SZFLOAT != 4 || SZDOUBLE != 8 || SZLONG != 4
sizes are not the i386 ABI F77ABI.md describes
#endif

/*
 * STILL VAX-SHAPED, and which phase changes each.  F77ABI.md has the values
 * this file will end up with; they are NOT applied yet, because a number
 * changed without the code that uses it is a half-translation, and the plan
 * separates "builds" (F1) from "assembles" (F2) from "runs" (F3) so that a
 * failure has one possible cause.
 *
 *	AUTOREG 13 -> 6		DONE	13 was the VAX's `fp'.  In pcc.i386's
 *				rnames[] it is %st(5), so pass 1 was emitting
 *				x87 stack registers as address bases.  6 is %ebp.
 *	ARGREG 12 -> 6		DONE	12 was `ap'; 6 is %ebp, because there is
 *				no argument pointer.  ARGOFFSET below carries
 *				the +8.  (An earlier note here claimed 13 was
 *				"correct because rnames[] maps it to %ebp" --
 *				it does not, and the assembly proved it.)
 *	CARGREG 12 -> 6		DONE	as ARGREG.
 *	ARGOFFSET 8		DONE	was 4 (the VAX's count word); i386 has no
 *				count word, so the first argument is at 8(%ebp)
 *				-- past the return address.  See F77ABI.md.
 *	SAVESPACE 40		-	UNUSED by this tree.  It was the VAX's
 *				"saved registers plus argument space" figure;
 *				the i386 frame is the three pushes in prsave()
 *				and nothing reads this.  Left at 40 rather than
 *				changed, because a number nothing reads cannot be
 *				wrong -- and flipping it would suggest otherwise.
 *	USETEXT/USECONST	KEPT	MEASURED IN F2: asparse.c:351-371 makes each
 *				number a location counter and asmain.c:495-530
 *				concatenates the four into one text segment,
 *				so ".text 0"/.text 1" are the VAX's "separate
 *				counters, same segment" and need no change.
 *				The gate proves it by assembling a word in
 *				.text 1 and requiring the object to grow.
 *	USEBSS/USEINIT		KEPT	likewise, for the data segment
 *	MAXREGVAR 3		DONE	it is a COUNT of registers, not a register
 *				number: the pool is MINRVAR..MAXRVAR = 3..5
 *				(%ebx, %esi, %edi), so three.  It was 5, and
 *				regnum[] held the VAX's r10..r6 -- which on
 *				i386 are %st(2), %st(1), %st(0), %esp and
 *				%ebp, so every DO variable went into the x87
 *				stack.  See regnum in i386.c.
 *	autoleng start (init.c)	F3	0 on i386 puts pass 1's first local at
 *				-4(%ebp), on top of the saved %ebx.  It
 *				must start at 128: clearing the three saved
 *				registers (-4..-12) and the eight x87 slots
 *				(-64..-128).  See F77ABI.md, "The frame".
 *	SMALLVAR(x)		-	KEPT AS IS deliberately (AFORTPLAN1 4.1):
 *				its only purpose is picking the short form of a
 *				VAX displacement, it is harmless on i386, and
 *				changing it changes which paths in data.c run
 *				for no benefit.
 */
