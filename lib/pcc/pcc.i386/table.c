#ifndef lint
static char sccsid[] = "@(#)table.c	1.24 (Berkeley) 7/14/88";
#endif

# include "pass2.h"
/* special shapes (SSOREG,SZERO etc.) shouldn't be or-ed */
# define AWD SNAME|SOREG|SCON|STARNM|STARREG
/* tbl */
# define ANYSIGNED TPOINT|TINT|TSHORT|TCHAR
# define ANYUSIGNED TUNSIGNED|TUSHORT|TUCHAR
# define ANYFIXED ANYSIGNED|ANYUSIGNED
# define TWORD TINT|TUNSIGNED|TPOINT
/* tbl */

struct optab  table[] = {

#ifdef REG_CHAR
PCONV,	INAREG|INTAREG,
	SAREG|AWD,	TCHAR|TSHORT,
	SANY,	TPOINT,
		NAREG|NASL,	RESC1,
		"	cvtZLl	AL,A1\n",

PCONV,	INAREG|INTAREG,
	SAREG|AWD,	TUCHAR|TUSHORT,
	SANY,	TPOINT,
		NAREG|NASL,	RESC1,
		"	movzZLl	AL,A1\n",
#endif

	/* the following entry is to fix a problem with
	   the manner that the first pass handles the
	   type of a shift expression                 */
PCONV,	INAREG|INTAREG,
	SAREG|AWD,	TINT|TUNSIGNED,
	SANY,	TPOINT,
		NAREG|NASL,	RLEFT,
		"",

/* take care of redundant conversions introduced by reclaim() */
SCONV,	INAREG|INTAREG,
	STAREG,	TWORD,
	SANY,	TWORD,
		0,	RLEFT,
		"",

SCONV,	INAREG|INTAREG,
	SAREG|AWD,	ANYFIXED,
	SANY,	ANYFIXED,
		NAREG|NASL,	RESC1,
		"	ZU\n",

SCONV,	FORCC,
	SAREG|AWD,	ANYFIXED,
	SANY,	ANYFIXED,
		NAREG|NASL,	RESCC,
		"	ZV\n",

SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TDOUBLE,
	SANY,	TFLOAT,
		NAREG|NASL,	NTEMP|RESC1|RESCC,
		"	Zv\n",

SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT,
	SANY,	TDOUBLE,
		NAREG|NASL,	RESC1|RESCC,
		"	Zv\n",

SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TINT,
	SANY,	TFLOAT|TDOUBLE,
		NAREG|NASL,	RESC1|RESCC,
		"	Zx\n",

/* the hard stuff */
/* XXX how about TUCHAR|TUSHORT to TFLOAT|TDOUBLE? */
SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TUNSIGNED,
	SANY,	TFLOAT|TDOUBLE,
		NAREG|NASL,	RESC1|RESCC,
		"	ZY\n",

SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SANY,	ANYUSIGNED,
		NAREG|NASL,	RESC1|RESCC,
		"	ZW\n",

/*
 *	float/double -> int.  This used to reclaim with RNULL, which tells
 *	reclaim() to clobber the whole node; the caller (setasg) had asked
 *	for the value in a register so it could retry the assignment, and
 *	got a FREE marker in the tree instead.  RESC1 makes reclaim leave
 *	the result where the caller asked for it, as every neighbouring
 *	conversion entry does.  The old template also loaded with flds
 *	whatever the operand was, which reads half a double.
 */
SCONV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SANY,	ANYSIGNED,
		NAREG|NASL,	RESC1|RESCC,
		"	Zy\n",

INIT,	FOREFF,
	SCON,	TANY,
	SANY,	TWORD,
		0,	RNOP,
		"	.long	CL\n",

INIT,	FOREFF,
	SCON,	TANY,
	SANY,	TSHORT|TUSHORT,
		0,	RNOP,
		"	.word	CL\n",

INIT,	FOREFF,
	SCON,	TANY,
	SANY,	TCHAR|TUCHAR,
		0,	RNOP,
		"	.byte	CL\n",

#ifdef FORT
	/* for the use of fortran only */

GOTO,	FOREFF,
	SCON,	TANY,
	SANY,	TANY,
		0,	RNOP,
		"	jmp	*CL\n",
#endif

GOTO,	FOREFF,
	AWD,	TANY,
	SANY,	TANY,
		0,	RNOP,
		"	jmp	*AL\n",

GOTO,	FOREFF,
	SAREG,	TANY,
	SANY,	TANY,
		0,	RNOP,
		"	jmp	(AL)\n",

STARG,	FORARG,
	SCON|SOREG,	TANY,
	SANY,	TANY,
		NTEMP+2*NAREG,	RESC3,
		"ZS",

STASG,	FORARG,
	SNAME|SOREG,	TANY,
	SCON|SAREG,	TANY,
		0,	RNULL,
		"	ZT\nZS",

STASG,	FOREFF,
	SNAME|SOREG,	TANY,
	SCON|SAREG,	TANY,
		NAREG,	NAREG|RESC1,
		"ZS\n",

STASG,	INAREG,
	SNAME|SOREG,	TANY,
	SCON,	TANY,
		NAREG,	RESC1,
		"ZS\tmovl\tAR,A1\n",

STASG,	INAREG,
	SNAME|SOREG,	TANY,
	SAREG,	TANY,
		NAREG,	RESC1,
		"ZS\tmovl\tAR,A1\n",

/*
 *	Integer compares match the right operand as SAREG|SCON, not
 *	SAREG|AWD.  x86 can compare register with memory in either
 *	direction but cannot have memory on both sides, and the table
 *	language has no way to say "not both": with AWD here,
 *	"cm[*p] == cm[*q]" matched this template and emitted
 *	"cmpb b^(%edi)[%edx],b^(%edi)[%eax]", which has no encoding.
 *	The assembler produced a wrong-length sequence instead, and the
 *	phase check caught it as "PHASE ERROR, 1st: 97, 2nd: 98".
 *
 *	Leaving the mismatch to the generic OPLOG rewrite at the end of
 *	this file is the intended path: it evaluates one side into a
 *	register and retries, which is what PLUS and friends do.
 */
OPLOG,	FORCC,
	SAREG,		TWORD,
	SAREG|AWD,	TWORD,
		0,	RESCC,
		"	cmpl	AR,AL\nZP",

/*
 *	AL must not be a constant here.
 *
 *	`cmpl AR,AL' prints AR first, and AT&T syntax puts the SOURCE first, so
 *	this is `cmpl <AR>,<AL>' and an immediate has to be AR.  `AWD' is
 *	SNAME|SOREG|SCON|STARNM|STAREG -- it includes SCON -- so with AL taken
 *	from AWD a comparison whose LEFT operand was a constant matched this
 *	rule and emitted
 *
 *		cmpl	%edi,$1
 *
 *	an immediate in the destination slot, which has no encoding.  The
 *	assembler refuses it: "unsupported addressing type 7".
 *
 *	Measured, not guessed: the Fortran DO loop's zero-trip test
 *	(`DO 10 I = N, 1`) produced exactly that line, twice, in a test that had
 *	never existed before.  ccom never produced the shape -- every compare in
 *	its output is `cmpl $const,<mem>', immediate first -- which is why this
 *	latent fault survived every C program in the tree.
 *
 *	The fix is the one the char and short rules above already use for a
 *	different constant problem: narrow the class, and let a shape that no
 *	longer fits fall through to the generic OPLOG rewrite at the end of this
 *	file, which evaluates the operand into a register and retries.  That
 *	preserves the operand order and the branch condition, so it is correct
 *	whichever side the constant was on; only the constant's materialisation
 *	changes.
 *
 *	The rule before this one is unaffected: it takes AL from SAREG, a
 *	register, so it can never see a constant there.
 */
OPLOG,	FORCC,
	SAREG|SNAME|SOREG|STARNM|STAREG,	TWORD,
	SAREG|SCON,	TWORD,
		0,	RESCC,
		"	cmpl	AR,AL\nZP",

/* more grot: constants in unsigned char/short comparisons sign-extend */
/* optim2() ensures that SCCON/SSCON iff high bit is not set */
OPLOG,	FORCC,
	SAREG|AWD,	TUCHAR,
	SCCON,	TANY,
		0,	RESCC,
		"	cmpZL	AR,AL\nZP"	/* FP compare */,

OPLOG,	FORCC,
	AWD,		TUCHAR,
	SCON,	TANY,
		NAREG,	RESCC,
		"	movzZLl	AL,A1\n	cmpl	AR,A1\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TUSHORT,
	SSCON,	TANY,
		0,	RESCC,
		"	cmpZL	AR,AL\nZP"	/* FP compare */,

OPLOG,	FORCC,
	AWD,		TUSHORT,
	SCON,	TANY,
		NAREG,	RESCC,
		"	movzZLl	AL,A1\n	cmpl	AR,A1\nZP",

/*
 *	A char or short compared with a constant.  The constant has to fit
 *	the *narrow* type, or the compare truncates it: the code generator
 *	emits "cmpb AR,AL" because the variable is a char, and the assembler
 *	then encodes 200 as one byte, which is -56.  "3 < 200" came out
 *	false, and only ordering comparisons show it -- an equality test is
 *	undisturbed by truncation, which is why this survived so long.
 *
 *	SCCON and SSCON are exactly "the value fits a signed char / signed
 *	short", tested in match.c.  The unsigned twins below already carry
 *	their guards, and the comment above them says so; this rule was the
 *	one that did not, with a comment claiming optim2() had ensured it.
 *
 *	A constant that does not fit now falls through to the generic OPLOG
 *	rewrite at the end of this file, which evaluates the operand and
 *	retries -- the intended path, as the comment above describes.
 */
OPLOG,	FORCC,
	SAREG|AWD,	TCHAR,
	SCCON,	TANY,
		0,	RESCC,
		"	cmpb	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TSHORT,
	SSCON,	TANY,
		0,	RESCC,
		"	cmpw	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG,		TSHORT,
	SAREG|AWD,	TSHORT,
		0,	RESCC,
		"	cmpw	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TSHORT,
	SAREG|SCON,	TSHORT,
		0,	RESCC,
		"	cmpw	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG,		TUSHORT,
	SAREG|AWD,	TUSHORT,
		0,	RESCC,
		"	cmpw	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TUSHORT,
	SAREG|SCON,	TUSHORT,
		0,	RESCC,
		"	cmpw	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG,		TCHAR,
	SAREG|AWD,	TCHAR,
		0,	RESCC,
		"	cmpb	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TCHAR,
	SAREG|SCON,	TCHAR,
		0,	RESCC,
		"	cmpb	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG,		TUCHAR,
	SAREG|AWD,	TUCHAR,
		0,	RESCC,
		"	cmpb	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TUCHAR,
	SAREG|SCON,	TUCHAR,
		0,	RESCC,
		"	cmpb	AR,AL\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TFLOAT,
		0,	RESCC,
		/*
		 *	x87 compares into its own status word, so the result
		 *	has to be moved into EFLAGS before ZP can branch on
		 *	it.  fstsw/sahf puts SF:ZF:AF:PF:CF where CMP would.
		 */
		"	flds	AL\n	fcomps	AR\n	fstsw\n	sahf\nZP",

OPLOG,	FORCC,
	SZERO,		TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		0,	RESCC,
		"	fldl	AL\n	fcompl	AR\n	fstsw\n	sahf\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		0,	RESCC,
		"	fldl	AL\n	fcompl	AR\n	fstsw\n	sahf\nZP",

#ifdef FORT
/*
 *	Mixed precision: REAL compared with DOUBLE PRECISION.
 *
 *	Both rules were broken, and in two different ways, which is why one
 *	test caught both only after the other was out of the way.
 *
 *	1. NEITHER ended in `fstsw' and `sahf'.  Every other float comparison
 *	   rule in this table does, and the comment five rules above says why:
 *	   the x87 leaves its result in its own status word, and `ZP' branches
 *	   on EFLAGS.  match.c's template walker sends `ZP' straight to
 *	   zzzcode()'s cbgen(), which is `j<cond>' and nothing else -- so these
 *	   two comparisons branched on whatever flags an earlier instruction
 *	   happened to leave, and answered correctly only by luck.  Measured
 *	   before the fix: 24 float comparisons in the control-flow test's
 *	   assembly against 13 `fstsw'.
 *
 *	2. The DOUBLE-vs-FLOAT one emitted `fcompl AL,A1' with two memory
 *	   operands -- which is not an instruction.  The assembler refused it:
 *	   "x87 memory form cannot take a general register" and "too many
 *	   operands for `fcompl': 2 given, 1 expected".  The A1 spill existed
 *	   only to make the operand order come out right after `flds AR'
 *	   loaded the RIGHT operand.
 *
 *	The fix for both is to do what the rules above already do: put the
 *	LEFT operand in st(0) and give the RIGHT one as the memory compare.
 *	A float loads with `flds' and a double with `fldl'; the compare is
 *	`fcompl' for a 64-bit memory operand and `fcomps' for a 32-bit one.
 *	Neither needs a spill slot, so the DOUBLE-vs-FLOAT rule drops
 *	NAREG|NEVEN|NASR and its `A1' like its neighbours.
 *
 *	This is also the "ought to flip this comparison, save an instruction"
 *	the old comment wanted: loading the left operand is the flip, and it
 *	costs nothing because the load was already being done.
 *
 *	Both conversions are EXACT -- a single is representable as an extended
 *	value -- so no operand is rounded before it is compared.
 */
OPLOG,	FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TDOUBLE,
		0,	RESCC,
		"	flds	AL\n	fcompl	AR\n	fstsw\n	sahf\nZP",

OPLOG,	FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TFLOAT,
		0,	RESCC,
		"	fldl	AL\n	fcomps	AR\n	fstsw\n	sahf\nZP",
#endif

CCODES,	INAREG|INTAREG,
	SANY,	TANY,
	SANY,	TANY,
		NAREG,	RESC1,
		/*
		 *	The boolean result lives in resc[0].
		 *
		 *	BOTH stores into it -- the `1' for true and the `0'
		 *	for false -- are emitted by zzzcode('N'), which names
		 *	the register the allocator actually chose.
		 *
		 *	The `1' used to be written here as a literal "%eax".
		 *	That is correct only when resc[0] happens to be %eax,
		 *	which holds for the first comparison in an expression
		 *	and not for the second: `(i > j) ^ (i > j)' stored the
		 *	second one's 1 into %eax, left %edx holding its old
		 *	value, and printed 4.
		 *
		 *	A1 would go through adrput(), and a comparison whose
		 *	operands were double carries type DOUBLE, so A1 would
		 *	be printed as a float slot.  That is why the store
		 *	lives in zzzcode, not in a format operand.
		 */
		"	ZN",

UNARY CALL,	INAREG|INTAREG,
	SCON,	TANY,
	SANY,	TANY,
		NAREG|NASL,	RESC1, /* should be register 0 */
		"	ZC	CL\nZK",

UNARY CALL,	INAREG|INTAREG,
	SAREG,	TANY,
	SANY,	TANY,
		NAREG|NASL,	RESC1,	/* should be 0 */
		"	ZC	*AL\nZK",

UNARY CALL,	INAREG|INTAREG,
	SNAME,	TANY,
	SANY,	TANY,
		NAREG|NASL,	RESC1,	/* really reg 0 */
		"	ZC	*AL\nZK",

UNARY CALL,	INAREG|INTAREG,
	SSOREG,	TANY,
	SANY,	TANY,
		NAREG|NASL,	RESC1,	/* really reg 0 */
		"	ZC	*AL\nZK",

FORTCALL,	INAREG|INTAREG,
	SCON,	TANY,
	SAREG|AWD,	TFLOAT,
		NAREG|NASL|NASR,	RESC1,
		"	flds	AR\n	fchs\n	fstps	TA1\n",

/*
 *	A narrow left-hand side is included here, unlike the value-form
 *	templates below.  "c <<= 1" with c a char is not promoted by the
 *	front end the way "c << 1" is, so without these the tree matched
 *	no shift entry at all and fell through to a template that emits
 *	the operator through hopcode(), which has no shift -- "no hoptab
 *	for <<".  The VAX handles the same input by widening to a
 *	register, shifting, and narrowing again (cvtbl / ashl / cvtlb);
 *	case 'k' does the equivalent.
 */
ASG OPSHFT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD|TCHAR|TUCHAR|TSHORT|TUSHORT,
	SAREG|SCON,	ANYFIXED,
		0,	RLEFT|RESCC,
		"	Zk\n",

ASG OPSHFT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD|TCHAR|TUCHAR|TSHORT|TUSHORT,
	AWD,	TCHAR|TUCHAR,
		0,	RLEFT|RESCC,
		"	Zk\n",

ASG OPSHFT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD|TCHAR|TUCHAR|TSHORT|TUSHORT,
	AWD,	ANYFIXED,
		NAREG,	RLEFT|RESCC,
		"	Zk\n",

OPSHFT,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|SCON,	ANYFIXED,
		NAREG|NASL|NASR,	RESC1|RESCC,
		"	Zk\n",

OPSHFT,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	AWD,	TCHAR|TUCHAR,
		NAREG|NASL|NASR,	RESC1|RESCC,
		"	Zk\n",

OPSHFT,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	AWD,	ANYFIXED,
		NAREG|NASR,	RESC1|RESCC,
		"	Zk\n",

INCR,	FOREFF,
	SAREG|AWD,	TANY,
	SCON|SNAME,	TANY,
		0,	RLEFT,
		"	ZE\n",

DECR,	FOREFF,
	SAREG|AWD,	TANY,
	SCON|SNAME,	TANY,
		0,	RLEFT,
		"	ZE\n",

INCR,	INAREG|INTAREG,
	SAREG|AWD,	TANY,
	SCON|SNAME,	TANY,
		NAREG,	RESC1,
		"	ZD\n",

DECR,	INAREG|INTAREG,
	SAREG|AWD,	TANY,
	SCON|SNAME,	TANY,
		NAREG,	RESC1,
		"	ZD\n",

ASSIGN,	INAREG|FOREFF,
	SAREG|AWD,	ANYFIXED,
	SAREG|AWD,	ANYFIXED,
		0,	RLEFT,
		"	ZU\n",

ASSIGN,	FORCC,
	SAREG|AWD,	ANYFIXED,
	SAREG|AWD,	ANYFIXED,
		0,	RESCC,
		"	ZV\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SIREG,	TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n\tfstpl	AL\n"	/* double 0.0 */,

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|SNAME|SOREG,	TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SIREG,	TDOUBLE,
		0,	RLEFT|RRIGHT|RESCC,
		"	fldl	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SIREG,	TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		0,	RLEFT|RRIGHT|RESCC,
		"	fldl	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|SNAME|SOREG,	TDOUBLE,
	SAREG|SNAME|SOREG,	TDOUBLE,
		0,	RLEFT|RRIGHT|RESCC,
		"	fldl	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	STARNM,	TDOUBLE,
		0,	RLEFT|RRIGHT|RESCC,
		"	fldl	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	STARNM,	TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		0,	RLEFT|RRIGHT|RESCC,
		"	fldl	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n	fstps	TAL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TFLOAT,
		0,	RLEFT|RRIGHT|RESCC,
		"	flds	AR\n	fstps	TAL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TDOUBLE,
		0,	RLEFT|RESCC,
		"	fldl	AR\n	fstps	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TFLOAT,
		0,	RLEFT|RESCC,
		"	flds	AR\n	fstpl	AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SAREG|AWD,	TINT,
		0,	RLEFT|RESCC,
		"	Zx\n",

/* XXX need to trim significance here? */
ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TINT,
	SAREG|AWD,	TFLOAT|TDOUBLE,
		0,	RLEFT|RESCC,
		"	Zy\n",

/* unfortunately assignments are exempt from type balancing */
ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TCHAR|TUCHAR|TSHORT|TUSHORT,
	SAREG|AWD,	TFLOAT|TDOUBLE,
		NAREG|NASR,	RLEFT|RESCC,
		"	ldZR	AR\n	cvZRl	A1\n	cvtlZL	A1,AL\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SAREG|AWD,	TCHAR|TSHORT,
		NAREG|NASR,	RLEFT|RESCC,
		"	Zx\n",

ASSIGN,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SAREG|AWD,	TUCHAR|TUSHORT,
		NAREG|NASR,	RLEFT|RESCC,
		"	Zx\n",

ASSIGN, INAREG|FOREFF|FORCC,
	SAREG|AWD,	TUNSIGNED,
	SAREG|AWD,	TFLOAT|TDOUBLE,
		0,	RLEFT|RESCC,
		"	ZW\n",

ASSIGN, INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SAREG|AWD,	TUNSIGNED,
		0,	RLEFT|RESCC,
		"	ZY\n",

ASSIGN,	INAREG|FOREFF,
	SFLD,	TANY,
	SZERO,	TANY,
		0,	RRIGHT,
		"	andl	N,AL\n",

ASSIGN,	FOREFF,
	SFLD,	TANY,
	SCON,	TANY,
		0,	RNOP,
		"	andl	N,AL\n	orl	ZF,AL\n",

ASSIGN,	INAREG,
	SFLD,	TANY,
	SCON,	TANY,
		NAREG,	RESC1,
		"	andl	N,AL\n	orl	ZF,AL\n	ZI\n",

ASSIGN,	FOREFF,
	SFLD,	TANY,
	SAREG|AWD,	TWORD,
		NAREG|NASR,	RNOP,
		/*
		**	i386 shifts take two operands, so the source has
		**	to be put in the scratch register first.  The
		**	Tahoe three-operand form "shll $H,AR,A1" was
		**	assembled as written and rejected.
		*/
		"	movl	AR,A1\n	shll	$H,A1\n	andl	M,A1\n	andl	N,AL\n\
	orl	A1,AL\n",

ASSIGN,	INAREG,
	SFLD,	TANY,
	SAREG|AWD,	TWORD,
		NAREG,	RESC1,
		"	movl	AR,A1\n	shll	$H,A1\n	andl	M,A1\n	andl	N,AL\n\
	orl	A1,AL\n	ZI\n",

/* dummy UNARY MUL entry to get U* to possibly match OPLTYPE */
UNARY MUL,	FOREFF,
	SCC,	TANY,
	SCC,	TANY,
		0,	RNULL,
		"	help help help\n",

REG,	INTEMP,
	SANY,	TANY,
	SAREG,	TDOUBLE,
		/*
		**	A double is one slot here, not an even/odd VAX pair, so
		**	the pair copy ("movl UR,U1; movl AR,A1") came out as two
		**	memory-to-memory movls and lost the upper half.  One
		**	temp register, moved through the FPU.
		**
		**	2*NTEMP, NOT NTEMP.  `fstpl A1' stores EIGHT bytes and
		**	NTEMP reserves four, so every double temp overwrote the
		**	word below it -- and the next temp was allocated only four
		**	bytes lower, so the two overlapped.  The VAX table has
		**	2*NTEMP on this row (pcc.vax: `SAREG, TDOUBLE, 2*NTEMP');
		**	the port carried the row over with the count halved.
		**
		**	Measured: 17 functions in libm ALONE have two doubles
		**	four bytes apart, and in exp() a temp at -52(%ebp) wrote
		**	over the int k at -48(%ebp) -- so exp returned 0 for every
		**	input, which is FCVS fm099 939-942 and 959-960.  The
		**	same shape appears wherever a double-valued expression
		**	needs a temp, which is most of libm.
		*/
		2*NTEMP,	RESC1,
		"	fldl	AR\n	fstpl	A1\n",

REG,	INTEMP,
	SANY,	TANY,
	SAREG,	TFLOAT,
		/*
		**	The float twin of the double row above, and missing for the
		**	same reason it was needed there: the generic row below copies
		**	with "movl AR,A1", which is fine from a register but this
		**	table's SAREG cookie also matches a MEMORY operand, and i386
		**	has no memory-to-memory move.  The assembler rejects it --
		**
		**		movl	-64(%ebp),-136(%ebp)
		**
		**	which is FCVS fm062, the one program of the 51 that does not
		**	compile: `rvcomp = rvon01 ** ivon01 + rvon02' calls pow_ri,
		**	whose real result lands in the canonical slot and then has to
		**	be copied to a temp.  Through the FPU, as the double case
		**	already was.
		*/
		NTEMP,	RESC1,
		"	flds	AR\n	fstps	A1\n",

REG,	INTEMP,
	SANY,	TANY,
	SAREG,	TANY,
		NTEMP,	RESC1,
		"	movl	AR,A1\n",

REG,	FORARG,
	SANY,	TANY,
	SAREG,	TFLOAT,
		0,	RNULL,
		"	pushl	$0\n	pushl	AR\n",

REG,	FORARG,
	SANY,	TANY,
	SAREG,	TDOUBLE,
		0,	RNULL,
		"	pushl	UR\n	pushl	AR\n",

OREG,	INTEMP,
	SANY,	TANY,
	SOREG,	TWORD|TFLOAT,
		NTEMP,	RESC1,
		/*
		**	Through %eax, for the same reason as the movZR rule
		**	below: AR is MEMORY here and A1 is "a temp", which is
		**	a frame slot as often as it is a register.  "movl
		**	AR,A1" is therefore `movl _impltype(%eax),-28(%ebp)',
		**	and x86 has no memory-to-memory form -- the VAX has,
		**	which is why this template was right there and wrong
		**	here.  The assembler refused it, and because cc used
		**	to treat an assembler error as success, the first
		**	symptom was an object file that did not exist.
		**
		**	%eax is this compiler's scratch, and reading AR
		**	through it is safe even when AR already uses it as a
		**	base: the address is formed before the load writes.
		*/
		"	movl	AR,%eax\n	movl	%eax,A1\n",

OREG,	INTEMP,
	SANY,	TANY,
	SIREG,	TDOUBLE,
		2*NTEMP,	RESC1,		/* one slot, and UR is a VAX notion */
		"	fldl	AR\n	fstpl	A1\n",

OREG,	INTEMP,
	SANY,	TANY,
	SOREG,	TDOUBLE,
		2*NTEMP,	RESC1,
		"	fldl	AR\n	fstpl	A1\n",

/*
 *	Widen into %eax and store from there.
 *
 *	MOVSX and MOVZX write a register, never memory -- the whole point
 *	of the instruction is to widen into something wider.  A1 here is
 *	RESC1, which is a frame slot as often as it is a register, so
 *	"movZR AR,A1" emitted "movsbl (%eax),-16(%ebp)" and the assembler
 *	encoded it as "movsbl (%eax),%ebp": a legal instruction that stores
 *	nothing.  Every "int = char" took this path.
 *
 *	%eax is this compiler's scratch -- case 'Q' widens arguments in it
 *	for the same reason -- so staging through it is free and always
 *	encodable.
 */
OREG,	INTEMP,
	SANY,	TANY,
	SOREG,	TANY,
		NTEMP,	RESC1,
		"	movZR	AR,%eax\n	movl	%eax,A1\n",

OPLEAF,	FOREFF,
	SANY,	TANY,
	SAREG|AWD,	TANY,
		0,	RLEFT,
		"",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SZERO,	TDOUBLE,
		NAREG|NASR,	RESC1,
		"	fldz\n	fstpl	A1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SIREG,	TDOUBLE,
		NAREG|NASR,	RESC1,
		"	fldl	AR\n	fstpl	A1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SAREG|SNAME|SOREG|SCON,	TDOUBLE,
		NAREG|NASR,	RESC1,
		/*
		**	A double is one slot here, not an even/odd VAX pair.
		**	This used to copy it as two words ("movl AR,A1" and
		**	the upper half into U1), which is how the VAX and
		**	Tahoe ports move a double into a register pair; on
		**	the x86 both halves are frame slots and the copy came
		**	out as two memory-to-memory movls, which is not an
		**	instruction.  Every neighbouring double template goes
		**	through the FPU, so do that here too.  NASR makes the
		**	result share the source register when the source is
		**	already a slot, so the common case is a no-op.
		*/
		"	fldl	AR\n	fstpl	A1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	STARNM,	TDOUBLE,
		NAREG|NASR,	RESC1,
		"	fldl	AR\n	fstpl	A1\n",

/*
 *	A FLOAT or DOUBLE zero in a conditional expression -- `c ? f : 0`.
 *
 *	The rule below this one zeroes A1 with `xorl TA1,TA1', which is the
 *	standard idiom when A1 is a general register: xoring a register with
 *	itself clears it in two bytes and no immediate.  On this machine a
 *	FLOAT or DOUBLE "register" is a FRAME SLOT -- adrput() gives every
 *	floating value one -- so TA1 is a memory operand and the idiom becomes
 *
 *		xorl	-64(%ebp),-64(%ebp)
 *
 *	which has no encoding at all.  Found building 4.3BSD's libF77:
 *	`r_dim.c' is `flt_retval = *a > *b ? *a - *b : 0;', and the assembler
 *	refused it with "both operands are memory: x86 has no such
 *	instruction".  Four of the 134 library sources needed this.
 *
 *	A slot needs an immediate store, and a double needs eight bytes of it
 *	-- so `movl $0' for a single and the FPU for a double, which is what
 *	the neighbouring ASSIGN rules already do for SZERO.  These two come
 *	BEFORE the integer rule so a float matches here and never reaches
 *	`xorl'.
 */
OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SZERO,	TFLOAT,
		NAREG|NASR,	RESC1,
		"	movl	$0,TA1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SZERO,	TDOUBLE,
		NAREG|NASR,	RESC1,
		"	fldz\n	fstpl	TA1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SZERO,	TANY,
		NAREG|NASR,	RESC1,
		"	xorl	TA1,TA1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SAREG|AWD,	TFLOAT,
		NAREG|NASR,	RESC1,
		/*
		**	"movl AR,TA1" copied the bits into an integer
		**	register, which is where a VAX or Tahoe port would
		**	put them; here a float "register" is a frame slot,
		**	so go through the FPU to the canonical slot.
		*/
		"	flds	AR\n	fstps	A1\n",

OPLTYPE,	INAREG|INTAREG,
	SANY,	TANY,
	SANY,	ANYFIXED,
		NAREG|NASR,	RESC1,
		"	ZU\n",

OPLTYPE,	FORCC,
	SANY,	TANY,
	SAREG|AWD,	TFLOAT,
		0,	RESCC,
		/*
		 *	ftst compares st(0) with zero but leaves it loaded, so
		 *	it has to come off the x87 stack.  A1 is %eax, an
		 *	integer register, and x87 has no register operand for
		 *	a store -- the old template emitted "fstpl %eax",
		 *	which is not an instruction.  Pop into the transient
		 *	x87 scratch at -128(%ebp) instead; it holds the
		 *	saved control word in the int<-float sequence and is
		 *	never live across a single template.
		 */
		"	flds	AR\n	ftst\n	fstsw\n	sahf\n	fstps	-128(%ebp)\n",

OPLTYPE,	FORCC,
	SANY,	TANY,
	SAREG|AWD,	TDOUBLE,
		0,	RESCC,
		"	fldl	AR\n	ftst\n	fstsw\n	sahf\n	fstpl	-128(%ebp)\n",

OPLTYPE,	FORCC,
	SANY,	TANY,
	SANY,	ANYFIXED,
		0,	RESCC,
		"	cmpZL	$0,AR\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SANY,	TWORD,
		0,	RNULL,
		"	pushl	AR\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SANY,	TCHAR|TSHORT,
		0,	RNULL,
		"	ZQ\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SANY,	TUCHAR|TUSHORT,
		0,	RNULL,
		/*
		**	"movzZRl AR,-(sp)" is the VAX way of pushing a
		**	widened value; i386 has no autodecrement addressing,
		**	and this assembler rejects it.  Case 'Q' widens in
		**	%eax and pushes that, choosing movz or movs from the
		**	operand's signedness -- which covers this case and
		**	the signed one above.
		*/
		"	ZQ\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SZERO,	TFLOAT|TDOUBLE,
		0,	RNULL,
		"	pushl	$0\n	pushl	$0\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SIREG,	TDOUBLE,
		0,	RNULL,
		"	fldl	AR\n	subl $8,%esp; fstpl (%esp)\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SAREG|SNAME|SOREG,	TDOUBLE,
		0,	RNULL,
		"	pushl	UR\n	pushl	AR\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	STARNM,	TDOUBLE,
		0,	RNULL,
		"	fldl	AR\n	subl $8,%esp; fstpl (%esp)\n",

OPLTYPE,	FORARG,
	SANY,	TANY,
	SAREG|AWD,	TFLOAT,
		0,	RNULL,
		"	pushl	$0\n	pushl	AR\n",

/*
 *	A narrow operand must be SIGN-EXTENDED before it is negated.
 *
 *	In C, `-x' with x a short promotes x to int first, so the result is
 *	-(sign_extend(x)).  `movl AL,A1' does not sign-extend: for a short
 *	kept in a two-byte frame slot it imports the two bytes that follow,
 *	and `negl' then negates that.  The low half is right and the whole
 *	value is wrong, which is the worst kind -- it survives every test
 *	that only looks at the low half.
 *
 *	This is not academic: ccom's yacc parser does
 *
 *		if (yyj >= YYLAST || yychk[yystate = yyact[yyj]] != -yyn)
 *
 *	with yyn a `register short'.  A garbage high half made that
 *	comparison TRUE when it should be false, so the parser took its
 *	default action and `int *p;' parsed as if it were `int x;'.  Every
 *	other value in the goto was correct.
 */
UNARY MINUS,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TCHAR|TSHORT,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	movswl	AL,A1\n	negl	A1\n",

UNARY MINUS,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TUCHAR|TUSHORT,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	movzwl	AL,A1\n	negl	A1\n",

UNARY MINUS,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	ANYSIGNED|TUNSIGNED,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	movl	AL,A1\n	negl	A1\n",

UNARY MINUS,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	Zn\n",

COMPL,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	ANYSIGNED|TUNSIGNED,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	movl	AL,A1\n	notl	A1\n",

COMPL,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	ANYFIXED,
	SANY,	TANY,
		NAREG|NASL,	RESC1|RESCC,
		"	movzZLl	AL,A1\n	notl	A1\n",

AND,	FORCC,
	SAREG|AWD,	TWORD,
	SAREG,	TWORD,
		0,	RESCC,
		"	testl	AR,AL\n",

AND,	FORCC,
	SAREG|AWD,	TSHORT|TUSHORT,
	SSCON,	TWORD,
		0,	RESCC,
		"	testw	AR,AL\n",

AND,	FORCC,
	SAREG|AWD,	TSHORT|TUSHORT,
	SAREG,	TSHORT|TUSHORT,
		0,	RESCC,
		"	testw	AR,AL\n",

AND,	FORCC,
	SAREG|AWD,	TCHAR|TUCHAR,
	SCCON,	TWORD,
		0,	RESCC,
		"	testb	AR,AL\n",

AND,	FORCC,
	SAREG|AWD,	TCHAR|TUCHAR,
	SAREG,	TCHAR|TUCHAR,
		0,	RESCC,
		"	testb	AR,AL\n",

/* General cases for DIV and ASG DIV are handled below with OPMUL */
/* Some special cases are handled in optim2() */

DIV,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TUNSIGNED|TULONG,
	SCON,	ANYUSIGNED,
		NAREG|NEVEN,	RESC1|RESCC,
		"	Zq\n",

ASG DIV,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TINT|TLONG|TUNSIGNED|TULONG,
	SMCON,	ANYUSIGNED,
		0,	RLEFT|RESCC,
		"	Zq\n",

ASG DIV,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TINT|TLONG|TUNSIGNED|TULONG,
	SCON,	ANYUSIGNED,
		NAREG|NEVEN,	RLEFT|RESCC,
		"	Zq\n",

MOD,	INAREG|INTAREG,
	SAREG|AWD,	TINT|TLONG,
	SAREG|AWD,	TINT|TLONG,
		NAREG|NEVEN,	RESC1,
		"	Zq\n",

MOD,	INAREG|FOREFF,
	SAREG|AWD,	TUNSIGNED|TULONG,
	SMCON,	ANYUSIGNED,
		NAREG|NASL,	RLEFT|RESC1,
		"	Zq\n",

MOD,	INAREG|FOREFF,
	SAREG|AWD,	TUNSIGNED|TULONG,
	SCON,	ANYUSIGNED,
		NAREG|NEVEN,	RESC1,
		"	Zq\n",

/* should only see UNSIGNED lhs here if converted from UCHAR/USHORT lhs */
/* beware -- the ediv remainder operand must be a register */
ASG MOD,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TINT|TLONG|TUNSIGNED|TULONG,
	SAREG|AWD,	TINT|TLONG,
		NAREG|NEVEN,	RLEFT|RESCC,
		"	Zq\n",

ASG MOD,	INAREG|FOREFF,
	SAREG|AWD,	TINT|TLONG|TUNSIGNED|TULONG,
	SMCON,	ANYUSIGNED,
		0,	RLEFT,
		"	Zq\n",

ASG MOD,	INAREG|FOREFF,
	SAREG|AWD,	TINT|TLONG|TUNSIGNED|TULONG,
	SCON,	ANYUSIGNED,
		NAREG|NEVEN,	RLEFT,
		"	Zq\n",

/*
 *	DIV and MOD are in the OPMUL mask (010004, "*, /"), so without
 *	these catch-alls a division that matches none of the precise
 *	entries above falls through to a multiply template and is encoded
 *	as "divl AR,AL" -- two operands, no dividend in EDX:EAX.  OPMUL
 *	entries follow and are reached only for MUL.
 */
DIV,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG|NASL|NASR,	RESC1|RESCC,
		"	Zq\n",

ASG DIV,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		0,	RLEFT|RESCC,
		"	Zq\n",

MOD,	INAREG|INTAREG|FOREFF,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG|NASL|NASR,	RESC1,
		"	Zq\n",

ASG MOD,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		0,	RLEFT,
		"	Zq\n",

/*
 *	MUL as well as DIV/MOD lives in the OPMUL mask (010004, "*, /").
 *	Without these the generic OPMUL entries match first and emit
 *	Tahoe's two-operand "mull AR,AL" and "mcomZL", neither of which
 *	is an i386 instruction.  Zp is the imull sequence.
 */
MUL,	INAREG|INTAREG|FORCC,
	/*
	**	Addressable operands only.  SANY here accepted a compound
	**	right side -- "qsz * ((lo/qsz) >> 1)" -- and Zp then called
	**	adrput() on a node with no address.  With SAREG|AWD the
	**	allocator reduces such an operand to a register or temp
	**	first, which is what the VAX table relies on: it has no
	**	blanket MUL template at all.
	*/
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG|NASL|NASR,	RESC1|RESCC,
		"	Zp\n",

ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		0,	RLEFT|RESCC,
		"	Zp\n",

/* XXX is this supposed to help on overflow? */
ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TUNSIGNED,
	SAREG|AWD,	TUNSIGNED|TINT,
		NAREG|NEVEN,	RLEFT|RESCC,
		"	Zp\n",

ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TUNSIGNED|TINT,
	SAREG|AWD,	TUNSIGNED,
		NAREG|NEVEN,	RLEFT|RESCC,
		"	Zp\n",

ASG OPMUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		0,	RLEFT|RESCC,
		"	OL	AR,AL\n",

MUL,	INAREG|INTAREG|FORCC,
	STAREG,		TUNSIGNED,
	SAREG|AWD,	TUNSIGNED,
		NAREG|NEVEN,	RLEFT|RESCC,
		"	Zp\n",

OPMUL,	INAREG|INTAREG|FORCC,
	STAREG,		TWORD,
	SAREG|AWD,	TWORD,
		0,	RLEFT|RESCC,
		"	OL	AR,AL\n",

MUL,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TUNSIGNED,
	SAREG|AWD,	TUNSIGNED,
		NAREG|NEVEN,	RESC1|RESCC,
		"	Zp\n",

/*
 *	Same reasoning as the OPSIMP template above: the VAX has a
 *	three-operand multiply and the i386 does not, so A1 cannot be
 *	shared with AR -- the second operand is still needed when A1 is
 *	written.
 */
OPMUL,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG|NASL,	RESC1|RESCC,
		"	movl	AL,A1\n\tOL	AR,A1\n",

#ifdef REG_CHAR
ASG PLUS,	INAREG|FOREFF|FORCC,
	SAREG,	TWORD,
	SONE,	TINT,
		0,	RLEFT|RESCC,
		"	incZL	AL\n",

ASG PLUS,	INAREG|FOREFF|FORCC,
	AWD,	ANYFIXED,
	SONE,	TINT,
		0,	RLEFT|RESCC,
		"	incZL	AL\n",

ASG MINUS,	INAREG|FOREFF|FORCC,
	SAREG,	TWORD,
	SONE,	TINT,
		0,	RLEFT|RESCC,
		"	decZL	AL\n",

ASG MINUS,	INAREG|FOREFF|FORCC,
	AWD,	ANYFIXED,
	SONE,	TINT,
		0,	RLEFT|RESCC,
		"	decZL	AL\n",
#else
ASG PLUS,       INAREG|FOREFF|FORCC,
	SAREG|AWD,	ANYFIXED,
	SONE,	TANY,
		0,	RLEFT|RESCC,
		"	incZL	AL\n",

ASG MINUS,       INAREG|FOREFF|FORCC,
	SAREG|AWD,	ANYFIXED,
	SONE,	TANY,
		0,	RLEFT|RESCC,
		"	decZL	AL\n",
#endif

PLUS,	INAREG|INTAREG|FORCC,
	STAREG,	TWORD,
	SONE,	TWORD,
		0,	RLEFT|RESCC,
		"	incZL	AL\n",

MINUS,	INAREG|INTAREG|FORCC,
	STAREG,	TWORD,
	SONE,	TWORD,
		0,	RLEFT|RESCC,
		"	decZL	AL\n",

/*
 *	x += y, whose value is used.
 *
 *	The first instruction is needed because AR and AL can both be
 *	memory, and there is no memory-to-memory add.  But it loads AR into
 *	A1 and never updates A1, so once "OL A1,AL" has run the result is
 *	in AL and A1 still holds the *addend*.  Anything that wanted the
 *	value of the expression got the addend instead -- silently, since
 *	the instruction count and the side effect on AL are both right.
 *
 *	"(++p)->a = 0" is exactly this shape: ++p is ASG PLUS(p,1), its
 *	value is used as an address, and the address computed was the
 *	increment amount.  rminit() in subr_rmap.c is written that way, so
 *	the map terminator was written to address 8 and rmalloc() looped
 *	forever.
 */
ASG OPSIMP,	INAREG|INTAREG|INTBREG|FOREFF|FORCC,
	/*
	**	The right operand is already in a register, so the usual
	**	"movl AR,A1" is a copy of a register into another register
	**	purely to have something to name.  Going straight to
	**	"OL AR,AL" drops that copy and, with it, the demand for one
	**	fresh scratch register.
	**
	**	That demand is not free here.  This machine has six general
	**	registers and two of them are held by register variables in
	**	ufs_alloc.c's ialloccg, leaving four; the statement
	**	"setbit(cg_inosused(cgp), ipref)" already has all four live
	**	when it reaches this node, so a rule needing a fifth cannot
	**	be satisfied and the compiler reports "no table entry for op
	**	REG" -- an error about the table for a shortage of registers.
	**	The VAX never hits this because "OL2 AR,AL" is a two-operand
	**	form that needs no scratch, and because it has ten scratch
	**	registers where this machine has four.
	**
	**	A1 below is only the place the result is reloaded into, so it
	**	may share with AR (dead after the operation) but not with AL
	**	(the base of the memory operand the reload reads).
	*/
	SAREG|AWD,	TWORD,
	SAREG,		TWORD,
		/*
		**	NASR, not NAREG: the result goes back into the right
		**	operand's register, which the "OL" has just consumed.
		**	Asking for a fresh A register instead is asking for one
		**	more register than the machine has at this point.
		*/
		NASR,	RLEFT|RESC1|RESCC,
		"	OL	AR,AL\n	movl	AL,A1\n",

ASG OPSIMP,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		/*
		**	Neither NASL nor NASR.  A1 holds the right operand
		**	(after "movl AR,A1") and is read back as the result,
		**	so it can share with neither side.  Offering NASL let
		**	A1 share with the base register of a left-side OREG:
		**	"p->f += b" put the base of p->f in %eax and then
		**	loaded the addend into %eax too, giving
		**	"addl %eax,(%eax)" -- a store through the value.
		*/
		NAREG,	RLEFT|RESC1|RESCC,
		"	movl	AR,A1\n	OL	A1,AL\n	movl	AL,A1\n",

ASG OPSIMP,	INAREG|FOREFF|FORCC,
	SAREG,	TWORD,
	SAREG,	TSHORT|TUSHORT|TCHAR|TUCHAR,
		0,	RLEFT|RESCC,
		"	OL	AR,AL\n",

/*
 *	The right operand must be a REGISTER here.
 *
 *	"AWD" on the right allowed a memory source, and on the VAX that is
 *	fine -- "ow AR,AL" with both sides in memory is one instruction.
 *	x86 has no memory-to-memory arithmetic at all, so the rule matched a
 *	shape it could not encode and the template emitted one anyway; the
 *	assembler then encoded something else, silently.  With AWD removed
 *	the shape falls through to the OPANY catch-all and stasg() emits a
 *	load, an operation and a store at the right width.
 */
ASG OPSIMP,	INAREG|FOREFF|FORCC,
	AWD,	TSHORT|TUSHORT,
	SAREG,	TSHORT|TUSHORT,
		0,	RLEFT|RESCC,
		"	OW	AR,AL\n",

ASG OPSIMP,	INAREG|FOREFF|FORCC,
	AWD,	TSHORT|TUSHORT,
	SSCON,	TWORD,
		0,	RLEFT|RESCC,
		"	OW	AR,AL\n",

/*
 *	And the same for bytes: "ob AR,AL" with a memory source is a VAX
 *	instruction, not an i386 one.  Written "q |= c" with both a char in
 *	memory, it produced "orb -14(%ebp),-13(%ebp)" -- which this
 *	assembler used to accept and encode as something else.  It refused
 *	it once it was taught better, and the shell stopped compiling,
 *	which is how the rule was found.
 */
ASG OPSIMP,	INAREG|FOREFF|FORCC,
	AWD,	TCHAR|TUCHAR,
	SAREG,	TCHAR|TUCHAR,
		0,	RLEFT|RESCC,
		"	OB	AR,AL\n",

ASG OPSIMP,	INAREG|FOREFF|FORCC,
	AWD,	TCHAR|TUCHAR,
	SCCON,	TWORD,
		0,	RLEFT|RESCC,
		"	OB	AR,AL\n",

OPSIMP,	INAREG|INTAREG|FORCC,
	STAREG,	ANYFIXED,
	SAREG|AWD,	TWORD,
		0,	RLEFT|RESCC,
		"	OL	AR,AL\n",

/*
 *	x op y, whose value is used.
 *
 *	4.3BSD's VAX template for this shape is
 *
 *		NAREG|NASL|NASR,  RESC1|RESCC,  "  OL3  AR,AL,A1"
 *
 *	and the NASR is safe there because addl3 takes three operands:
 *	AR and AL are read, A1 is written, and no register is clobbered.
 *	The i386 has only two-operand forms, so the translation is
 *
 *		movl	AL,A1
 *		OL	AR,A1
 *
 *	which is correct only if A1 is a register AR is not using.  Left
 *	as NASR, the allocator was allowed to share A1 with AR -- and did,
 *	whenever AR was already in a register.  "a - (b+c)" came out as
 *
 *		movl	_b,%eax
 *		addl	_c,%eax
 *		movl	_a,%eax		; clobbers the right operand
 *		subl	%eax,%eax	; a - a
 *
 *	Sharing with AL is still safe: AL has been copied into A1 and is
 *	dead.  Sharing with AR is not, and must not be offered.
 */
OPSIMP,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG|NASL,	RESC1|RESCC,
		"	movl	AL,A1\n\tOL	AR,A1\n",

ASG OPSIMP,	INAREG|FOREFF,
	SAREG|AWD,	TFLOAT|TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT,
		"",

ASG MUL,	INAREG|FOREFF|FORCC,
	SIREG,	TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n\tfstpl	AL\n"	/* double 0.0 */,

ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|SNAME|SOREG,	TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n	fstpl	AL\n",

ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SZERO,	TANY,
		0,	RLEFT|RESCC,
		"	fldz\n	fstps	TAL\n",

ASG OPFLOAT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TFLOAT,
		0,	RLEFT|RESCC,
		"	flds	AL\n	OF	AR\n	fstps	TAL\n",

ASG OPFLOAT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		0,	RLEFT|RESCC,
		"	fldl	AL\n	OD	AR\n	fstpl	AL\n",

ASG PLUS,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TFLOAT,
		NAREG|NASL,	RLEFT|RESCC,
		"	flds	AR\n	OD	AL\n	fstpl	AL\n",

ASG MUL,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TFLOAT,
		NAREG|NASL,	RLEFT|RESCC,
		"	flds	AR\n	OD	AL\n	fstpl	AL\n",

ASG OPFLOAT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TFLOAT,
		/*
		**	"d += f".  This used a scratch (A1) to hold f converted
		**	to double, but the cookies are RLEFT|RESCC, so allo()
		**	never allocated that scratch and A1 named whatever the
		**	last expression left in resc[0] -- "illegal address,
		**	op 71 type 7".  The x87 needs no scratch: it takes the
		**	float operand straight from memory and works in
		**	extended precision, exactly as the mirror template
		**	("f += d") next door does with flds/OD/fstps.
		*/
		0,	RLEFT|RESCC,
		"	fldl	AL\n	OD	AR\n	fstpl	AL\n",

ASG OPFLOAT,	INAREG|FOREFF|FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TDOUBLE,
		0,	RLEFT|RESCC,
		"	flds	AL\n	OD	AR\n	fstps	TAL\n",

ASG OPFLOAT,	INAREG|FOREFF|FORCC,
	/*
	**	A floating left-hand side as well as an integer one: "d += f"
	**	needs this path and used to fall off the end of the table
	**	onto a template that could not address the conversion C had
	**	inserted.  SANY on the right because that operand may be an
	**	SCONV, which has no address of its own; case 'G' unwraps it.
	*/
	SAREG|AWD,	ANYFIXED|TFLOAT|TDOUBLE,
	SANY,	TFLOAT|TDOUBLE,
		NAREG,	RLEFT|RESCC,
		"	ZG\n",

OPSIMP,	INAREG|INTAREG,
	SAREG,	TFLOAT|TDOUBLE,
	SZERO,	TANY,
		0,	RLEFT,
#if defined(FORT) || defined(SPRECC)
		"T",
#else
		"",
#endif

OPSIMP,	INAREG|INTAREG|FORCC,
	AWD,	TFLOAT,
	SZERO,	TANY,
		NAREG,	RESC1|RESCC,
		"	movl	AL,A1\n",

OPSIMP,	INAREG|INTAREG|FORCC,
	SIREG,	TDOUBLE,
	SZERO,	TANY,
		NAREG,	RESC1|RESCC,
		"	fldl	AL\n	fstpl	A1\n",

OPSIMP,	INAREG|INTAREG|FORCC,
	SAREG|SNAME|SOREG,	TDOUBLE,
	SZERO,	TANY,
		NAREG,	RESC1|RESCC,
		/* "d + 0.0" is just d: copy it, through the FPU. */
		"	fldl	AL\n	fstpl	A1\n",

MUL,	INAREG|INTAREG|FORCC,
	SIREG,	TDOUBLE,
	SZERO,	TANY,
		NAREG|NASR,	RESC1|RESCC,
		/*
		**	x * 0.0 is folded to a constant zero.  Two things have
		**	to happen: the zero goes to the canonical x87 slot,
		**	not to %eax (x87 has no register operand for a
		**	store), and the flags have to be set the way the
		**	comparison that follows expects -- ftst against zero
		**	leaves ZF set, and no x87 store does.  ftst leaves
		**	the value loaded, so the fstpl that ends this also
		**	drops it.
		*/
		"	fldz\n	ftst\n	fstsw\n	sahf\n	fstpl	A1\n",

MUL,	INAREG|INTAREG|FORCC,
	SAREG|SNAME|SOREG,	TDOUBLE,
	SZERO,	TANY,
		NAREG|NASR,	RESC1|RESCC,
		/*
		**	x * 0.0 is folded to a constant zero.  Two things have
		**	to happen: the zero goes to the canonical x87 slot,
		**	not to %eax (x87 has no register operand for a
		**	store), and the flags have to be set the way the
		**	comparison that follows expects -- ftst against zero
		**	leaves ZF set, and no x87 store does.  ftst leaves
		**	the value loaded, so the fstpl that ends this also
		**	drops it.
		*/
		"	fldz\n	ftst\n	fstsw\n	sahf\n	fstpl	A1\n",

MUL,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT,
	SZERO,	TANY,
		NAREG|NASR,	RESC1|RESCC,
		"	fldz\n	ftst\n	fstsw\n	sahf\n	fstps	A1\n",

OPFLOAT,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TFLOAT,
	SAREG|AWD,	TFLOAT,
		/*
		**	The VAX port asks for NAREG|NASL|NASR here and
		**	leaves the result in a register, which is what
		**	makes "return x*y" -- a FORCE asking for a
		**	register-shaped result -- reclaimable.  This port
		**	asked for NTEMP, which no FORCE cookie can satisfy,
		**	so returning a float expression was a compiler
		**	error.  The value itself still lands in the
		**	allocated result slot (A1): A1 and TA1 print as
		**	general registers, and x87 has no register operand
		**	for a store.
		*/
		NAREG|NASL|NASR,	RESC1|RESCC,
		"	flds	AL\n	OF	AR\n	fstps	A1\n",

OPFLOAT,	INAREG|INTAREG|FORCC,
	SZERO,		TANY,
	SAREG|AWD,	TDOUBLE,
		NAREG,	RESC1|RESCC,
		"	Zz\n",

OPFLOAT,	INAREG|INTAREG|FORCC,
	SAREG|AWD,	TDOUBLE,
	SAREG|AWD,	TDOUBLE,
		NAREG|NASL|NASR,	RESC1|RESCC,	/* see the float case above */
		"	fldl	AL\n	OD	AR\n	fstpl	A1\n",

	/* Default actions for hard trees ... */

# define DF(x) FORREW,SANY,TANY,SANY,TANY,REWRITE,x,""

UNARY MUL, DF( UNARY MUL ),

INCR, DF(INCR),

DECR, DF(INCR),

ASSIGN, DF(ASSIGN),

STASG, DF(STASG),

FLD, DF(FLD),

OPLEAF, DF(NAME),

OPLOG,	FORCC,
	SANY,	TANY,
	SANY,	TANY,
		REWRITE,	BITYPE,
		"",

OPLOG,	DF(NOT),

COMOP, DF(COMOP),

INIT, DF(INIT),

OPUNARY, DF(UNARY MINUS),


ASG OPANY,	FOREFF,
	/*
	**	"value += *cp - '0';" as a statement.  SANY accepted the
	**	MINUS node as the right-hand operand and ZS called adrput()
	**	on it.  4.3BSD handles this shape entirely by rewriting --
	**	"ASG OPANY, DF(ASG PLUS)" below turns it into an assignment
	**	whose operands can be reduced -- so requiring addressable
	**	shapes here leaves the rewrite to do its job.
	*/
	SAREG|AWD,	TWORD,
	SAREG|AWD,	TWORD,
		NAREG,	NAREG|RESC1,
		"ZS\n",

ASG OPANY, DF(ASG PLUS),

ASG OPANY, DF(STASG),

OPANY, DF(BITYPE),

FREE,	FREE,	FREE,	FREE,	FREE,	FREE,	FREE,	FREE,	"help; I'm in trouble\n" };
