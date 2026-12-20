/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
static char sccsid[] = "@(#)vax.c	5.3 (Berkeley) 1/3/88";
#endif not lint

/*
 * vax.c
 *
 * VAX specific routines for the F77 compiler, pass 1
 *
 * University of Utah CS Dept modification history:
 *
 * $Log:	vax.c,v $
 * Revision 5.2  85/08/10  05:06:30  donn
 * Deleted intcon[] and realcon[], since they are now made redundant by
 * changes in intr.c.  From Jerry Berkman.
 * 
 * Revision 5.1  85/08/10  03:50:38  donn
 * 4.3 alpha
 * 
 * Revision 3.1  85/02/27  19:14:58  donn
 * Changed to use pcc.h instead of pccdefs.h.
 * 
 * Revision 2.3  85/02/22  01:09:22  donn
 * memname() didn't know about intrinsic functions...
 * 
 * Revision 2.2  85/02/12  17:56:44  donn
 * Put the argument to the profiling routine in data space instead of
 * constant space.  From Jerry Berkman.
 * 
 * Revision 2.1  84/07/19  12:05:08  donn
 * Changed comment headers for UofU.
 * 
 * Revision 1.2  84/02/26  06:41:04  donn
 * Added Berkeley changes to move data around to produce shorter offsets.
 * 
 */

#include "defs.h"

#ifdef SDB
#	include <a.out.h>
extern int types2[];
#	ifndef N_SO
#		include <stab.h>
#	endif
#endif

#include <pcc.h>



int maxregvar = MAXREGVAR;
/*
 *	regnum -- the registers a DO variable may live in.
 *
 *	These are INDICES INTO pcc.i386's rnames[]:
 *
 *		0 %eax  1 %edx  2 %ecx  3 %ebx  4 %esi  5 %edi  6 %ebp  7 %esp
 *		8..15   %st(0)..%st(7)
 *
 *	The release's table is { 10, 9, 8, 7, 6 } -- the VAX's r10 down to r6,
 *	every one a general register there.  Here 10 is %st(2), 9 is %st(1),
 *	8 is %st(0), 7 is %esp and 6 is %ebp, so a DO loop whose control
 *	variable went into a "register" produced
 *
 *		movl	$1,%st(2)
 *		incl	%st(2)
 *
 *	-- general-register arithmetic addressed at the x87 stack.  The
 *	assembler refuses it ("Unrecognized instruction or directive", which
 *	names nothing), and NOTHING caught it before because no test in this
 *	tree had ever contained a DO loop.  The control-flow test did, and all
 *	four of its loops were wrong: dosum used %st(2), dodown %st(2),
 *	doempty %st(2), and donest -- two nested loops -- used %st(2) and
 *	%st(1) from regnum[0] and regnum[1].
 *
 *	The pool on this machine is F77ABI.md's: %ebx, %esi, %edi -- indices
 *	3, 4 and 5, all callee-saved and all pushed unconditionally by
 *	prsave().  There are three of them, which is why MAXREGVAR is a COUNT
 *	of 3 and not the number 5; regtab[] and the rest are sized by it.
 */
int regnum[] = { 5, 4, 3 } ;	/* %edi, %esi, %ebx */
/* regmask[] lived here; it was fixlwm's table and is gone with it. */


/*
 * The VAX assembler has a serious and not easily fixable problem
 * with generating instructions that contain expressions of the form
 * label1-label2 where there are .align's in-between the labels.
 * Therefore, the compiler must keep track of the offsets and output
 * .space where needed.
 */
LOCAL int i_offset;		/* initfile offset */
LOCAL int a_offset;		/* asmfile offset */



prsave(proflab)
int proflab;
{
if(profileflag)
	{
	pruse(asmfile, USEINIT);	/* This is not a constant */
	fprintf(asmfile, "L%d:\t.space\t4\n", proflab);
	pruse(asmfile, USECONST);
	p2pi("\tleal\tL%d,%%eax", proflab);
	p2pass("\tcall\tmcount");
	}
/*
 *	THE FRAME.
 *
 *	This replaces the VAX's entry mask, and that is the whole reason it is
 *	here.  A VAX Fortran function begins with
 *
 *		_label:	.word	LWM<n>
 *			subl2	$LF<n>,sp
 *
 *	and nothing else -- no saved registers, no frame pointer setup.  The
 *	`.word' is the callee's REGISTER MASK, and the `calls' instruction that
 *	entered the function read it and saved exactly the registers it named;
 *	`ret' read it again and restored them.  That is why goret() is a bare
 *	`ret', prendproc() is an empty body, and the release's vax.c never
 *	mentions a push.
 *
 *	i386 has no entry mask.  So the save and the restore have to be
 *	written out, and the sequence is ccom's (code.c:281-285 and :212-217)
 *	because a Fortran frame and a C frame must be interchangeable -- libF77
 *	is C, and F77ABI.md says so.
 *
 *		prsave:  pushl %ebp / movl %esp,%ebp / pushl ebx / esi / edi
 *			 / subl $LF<n>,%esp
 *		goret:   leal -12(%ebp),%esp / popl edi / esi / ebx
 *			 / leave / ret
 *
 *	The `leal -12(%ebp),%esp' is not decoration: %esp is below the frame at
 *	this point, so without it the three pops would read the bottom of the
 *	local area and the CALLER's %ebx/%esi/%edi would be replaced by whatever
 *	was there.  code.c's epilogue says the same thing at length; the
 *	symptom is a recursive function with a register parameter passing
 *	garbage the second time.
 *
 *	THREE REGISTERS, ALWAYS, even when the function uses none of them.
 *	Pushing them unconditionally is what keeps %esp 16-byte-aligned at the
 *	call, and it keeps the frame shape a constant -- so a bug in the
 *	epilogue cannot be conditional on which registers happened to be live.
 *	The cost is 12 bytes and three instructions per call.
 */
p2pass("\tpushl\t%ebp");
p2pass("\tmovl\t%esp,%ebp");
p2pass("\tpushl\t%ebx");
p2pass("\tpushl\t%esi");
p2pass("\tpushl\t%edi");
p2pi("\tsubl\t$LF%d,%%esp", procno);
}



/*
 *	goret -- the epilogue, inline at every return.
 *
 *	Inline rather than a single shared exit because Fortran has several:
 *	proc.c:404 and :427 both call goret(), and a shared epilogue would need
 *	a label and a jump from each, which is more code than the five
 *	instructions it would save.
 *
 *	The VAX version is `ret' alone.  See the note at prsave() for why.
 *
 *	AND THE VALUE HAS TO BE IN st(0) BEFORE THE `ret'.  The i386 ABI
 *	returns a float or double in st(0); x86 has no r0:r1 pair to copy
 *	into and the VAX needed nothing because its caller read r0.  Here
 *	the FORCE in retval() leaves the value in the frame slot
 *	fpregaddr(0) = -64(%ebp) -- putforce() stores it there with `fstps'
 *	-- and then this epilogue used to walk straight out without ever
 *	loading it back.  `fstps' POPS, so st(0) was already empty at the
 *	`ret': the caller's own `fstps -64(%ebp)' popped whatever was left
 *	over from some earlier expression.
 *
 *	The effect was that NO REAL OR DOUBLE FUNCTION EVER RETURNED ITS
 *	VALUE.  FCVS fm080 splits cleanly along that line: ff081 returns
 *	INTEGER, and tests 674/676/677/678 pass; ff082 and ff083 return REAL,
 *	and 680/685/686/690 all fail with 0 where 309, 329 and the rest
 *	belong.  Integer returns arrive in %eax and were never affected,
 *	which is exactly why this hid for so long.
 *
 *	The width comes from `type', which retval() has always passed and
 *	which used to be ignored.  A single loads with flds and a double
 *	with fldl, the same rule as prarif() -- reading eight bytes from a
 *	four-byte slot yields {float bits, 0x00000000}, a positive denormal
 *	near 1e-314, which converts to 0.
 */
goret(type)
int type;
{
 /*
  *	The load comes FIRST, before %esp is restored: -64(%ebp) is an
  *	offset from %ebp, which nothing below touches until `leave', and
  *	the pops write edi/esi/ebx, so the order does not matter for
  *	correctness and this one reads as "fetch the result, then tear the
  *	frame down".
  */
switch(type)
	{
	case TYREAL:
		p2pass("\tflds\t-64(%ebp)");
		break;
	case TYDREAL:
		p2pass("\tfldl\t-64(%ebp)");
		break;
	default:
		break;
	}
p2pass("\tleal\t-12(%ebp),%esp");
p2pass("\tpopl\t%edi");
p2pass("\tpopl\t%esi");
p2pass("\tpopl\t%ebx");
p2pass("\tleave");
p2pass("\tret");
}




/*
 * move argument slot arg1 (relative to ap)
 * to slot arg2 (relative to ARGREG)
 *
 *	PORT: through %eax, because i386 cannot move memory to memory.
 *
 *	The VAX form is `movl n(ap),m(fp)' -- two VAX addressing modes in one
 *	instruction.  i386 has no such encoding (the assembler's validator
 *	rejects it, and the CPU has none either), so it is a load and a
 *	store.  %eax is the right scratch register for it and not an
 *	arbitrary choice: this runs in the prologue, before anything the
 *	caller put in %eax can still matter, and %eax is scratch across a
 *	call by X86ABI.md's rules.
 *
 *	ARGOFFSET and argloc are still the VAX's numbers -- 4, and a
 *	positive offset from a locals base that does not exist on i386.
 *	Those are F3's (F77ABI.md, "The frame"); the FORM is what F2 fixes.
 */

mvarg(type, arg1, arg2)
int type, arg1, arg2;
{
p2pij("\tmovl\t%d(%%ebp),%%eax", arg1+ARGOFFSET);
p2pij("\tmovl\t%%eax,%d(%%ebp)", arg2+argloc);
}




prlabel(fp, k)
FILEP fp;
int k;
{
fprintf(fp, "L%d:\n", k);
}



prconi(fp, type, n)
FILEP fp;
int type;
ftnint n;
{
register int i;

if(type == TYSHORT)
	{
	fprintf(fp, "\t.word\t%ld\n", n);
	i = SZSHORT;
	}
else
	{
	fprintf(fp, "\t.long\t%ld\n", n);
	i = SZLONG;
	}
if(fp == initfile)
	i_offset += i;
else
	a_offset += i;
}



prcona(fp, a)
FILEP fp;
ftnint a;
{
fprintf(fp, "\t.long\tL%ld\n", a);
if(fp == initfile)
	i_offset += SZLONG;
else
	a_offset += SZLONG;
}



/*
 *	prconr -- a floating constant, as the BYTES IEEE 754 defines.
 *
 *	This replaces two versions selected by `#ifdef vax', and that is the
 *	whole bug.  `vax' is not "the target is a VAX"; it is a macro the VAX C
 *	compiler predefines because it IS one.  f77pass1 is built and run ON
 *	the VAX and cross-compiles for the i386, so `vax' is true there for
 *	every build this tree does -- and the branch chosen was the one that
 *	reinterprets a HOST float:
 *
 *		.long	0x40C0			# 1.5
 *		.long	0xCCCD3ECC		# 0.1
 *
 *	VAX F-float bits.  In an i386 object file 0x40C0 is a denormal near
 *	1e-41, and the measured effect was that EVERY floating literal in a
 *	Fortran program was wrong while `1.5' still printed as "1.5" in any
 *	diagnostic that reformatted it.
 *
 *	Three defects, each fixed here:
 *
 *	1. `float x' truncated a DOUBLE PRECISION constant.  The caller
 *	   passes `p->constant.cd[i]' and `cd' is `double cd[2]' (defs.h),
 *	   so the value was narrowed by the parameter before anything could
 *	   look at it.  The parameter is `double' now.
 *	2. The radix prefix was `0f' for both directives.  It is not used any
 *	   more: see (3).  (For the record, `.double 0f1.5' makes the
 *	   assembler tag the token TYPF and then read eight bytes out of a
 *	   union that had four written -- asnumber.h.)
 *	3. `%e' is six significant digits.  A single needs 9 to round-trip
 *	   and a double needs 17, so every constant was silently rounded on
 *	   the way through decimal text.  It cannot be fixed by printing more
 *	   digits, either: the assembler parses `.float' with the HOST's
 *	   atof(), and on the VAX that yields VAX float.  So the conversion
 *	   is done here and the result is emitted as `.byte' hex -- the same
 *	   thing ccom does, and the only form whose bytes are the same
 *	   whatever machine assembles them.
 *
 *	THE CONVERSION IS ccom's, DELIBERATELY.  `fincode()' in
 *	pcc.i386/local.c already converts a VAX D-float to an IEEE double and
 *	is what every C float literal in this tree depends on; a second,
 *	independently written converter would be a second opinion about the
 *	same number.  The two programs do not share an object file (f77pass1
 *	is not linked with pcc.i386), so the code is duplicated -- and the
 *	gate compares a literal compiled by ccom against the same literal
 *	compiled by f77pass1, so a divergence between the copies fails a
 *	test instead of corrupting a constant.
 *
 *	`host_ieee()' asks the MACHINE, not a macro.  On the i386 the bytes
 *	are already right and are emitted unchanged; on the VAX they are
 *	converted.  The same reasoning as ccom's: a build that passed the
 *	wrong -D would otherwise produce a compiler that silently miscompiles
 *	every constant it ever sees.
 */

/*
 *	Is `double' already IEEE here?  IEEE 1.0 is 3FF0000000000000, so its
 *	last byte is 0x3F and its first is 0x00.  VAX D 1.0 is
 *	0x0000000000004080 -- first byte 0x80.  Asking is one comparison and
 *	cannot be got wrong by a makefile.
 */
LOCAL int
host_ieee()
{
	double one;
	register unsigned char *b;

	one = 1.0;
	b = (unsigned char *) &one;
	return (b[0] == 0x00 && b[7] == 0x3f);
}

/*
 *	ieee_bytes -- fill out[0..sz-1] with the IEEE 754 words for x.
 *
 *	Every floating constant in the object comes through here, and it has
 *	to: a value that reaches the object by any other route reaches it as
 *	the HOST's float layout.  That is exactly what happened -- `packbytes'
 *	copied the raw `cd[]' words for a DATA statement and every DATA
 *	constant in every Fortran program was VAX D-float, while the
 *	assignment form (which goes through prconr) was correct.
 *
 *	sz is 4 for a single and 8 for a double, in BYTES.
 */
LOCAL void
ieee_bytes(x, sz, out)
double x;
int sz;
unsigned char *out;
{
	register unsigned char *b;
	register int i;
	float f;

	/*
	 *	A single is rounded to a single and then stored, so the bytes are
	 *	the IEEE single nearest the value rather than a double's top
	 *	half.  Forcing it through `f' is what does the rounding; a plain
	 *	cast and store would depend on the host's mode.
	 */
	if (sz == SZFLOAT) {
		f = x;
		x = f;
	}

	if (host_ieee()) {
		b = (unsigned char *)
			(sz == SZFLOAT ? (char *) &f : (char *) &x);
		for (i = 0; i < sz; i++)
			out[i] = b[i];
		return;
	}

	/*
	 *	VAX host.  This arithmetic is ccom's, character for character
	 *	(pcc.i386/local.c's fincode), because it is the one conversion
	 *	in this tree that is exercised by every C literal and is known to
	 *	produce correct objects.  Writing a "cleaner" one here -- mine,
	 *	the first attempt, computed the exponent from first principles --
	 *	is a second opinion about the same number, and the first opinion
	 *	wins.
	 */
	{
		long *ip;
		int v0, v1, v2, v3, v4, v5, v6, v7;

		if (sz == SZFLOAT) {
			ip = (long *) &f;
			v0 = *ip & 0xFF; v1 = (*ip >> 8) & 0xFF;
			v2 = (*ip >> 16) & 0xFF; v3 = (*ip >> 24) & 0xFF;
			/* VAX[0,1,2,3] -> IEEE[2,3,0,1]; bias 129 -> 127 */
			v1--;
			out[0] = v2 & 0xFF; out[1] = v3 & 0xFF;
			out[2] = v0 & 0xFF; out[3] = v1 & 0xFF;
		} else {
			unsigned long w0, w1, w2, w3, hi, lo;
			int e, sign;

			ip = (long *) &x;
			w0 = ((unsigned long) ip[0]) & 0xFFFFL;
			w1 = (((unsigned long) ip[0]) >> 16) & 0xFFFFL;
			w2 = ((unsigned long) ip[1]) & 0xFFFFL;
			w3 = (((unsigned long) ip[1]) >> 16) & 0xFFFFL;

			sign = (w0 >> 15) & 1;
			e = (w0 >> 7) & 0xFF;
			if (e == 0) {
				hi = lo = 0;
			} else {
				lo = ((w1 & 7) << 29) | (w2 << 13) | (w3 >> 3);
				hi = ((unsigned long) sign << 31)
				   | (((unsigned long) (e + 894) & 0x7FF) << 20)
				   | ((((w0 & 0x7F) << 13) | (w1 >> 3)) & 0xFFFFF);
				/*
				 *	ROUND, don't truncate.  D-float has 56
				 *	bits of mantissa and IEEE double has 53,
				 *	so three bits are dropped.  Measured:
				 *	0.1 came out ...99 instead of ...9A
				 *	and 1./3 ...54 instead of ...55 -- one
				 *	unit in the last place, on every value
				 *	not exactly representable.  Round half
				 *	to even, as IEEE arithmetic does.
				 */
				if ((w3 & 7) > 4 || ((w3 & 7) == 4 && (lo & 1))) {
					lo++;
					if (lo == 0)
						hi++;	/* mantissa carry */
				}
			}
			v0 = lo & 0xFF; v1 = (lo >> 8) & 0xFF;
			v2 = (lo >> 16) & 0xFF; v3 = (lo >> 24) & 0xFF;
			v4 = hi & 0xFF; v5 = (hi >> 8) & 0xFF;
			v6 = (hi >> 16) & 0xFF; v7 = (hi >> 24) & 0xFF;
			out[0] = v0; out[1] = v1; out[2] = v2; out[3] = v3;
			out[4] = v4; out[5] = v5; out[6] = v6; out[7] = v7;
		}
	}
}

LOCAL void
prconr_bytes(fp, x, sz)
FILEP fp;
double x;
int sz;
{
	unsigned char b[8];
	register int i;

	ieee_bytes(x, sz, b);
	fprintf(fp, "\t.byte\t");
	/*
	 *	`i < sz', not `i < sz / SZCHAR'.  In THIS tree's machdefs.h
	 *	SZFLOAT and SZDOUBLE are 4 and 8 BYTES; in pcc.i386's macdefs.h
	 *	they are 32 and 64 BITS, which is what fincode divides by.  The
	 *	two headers were in front of me at the same time and only one of
	 *	them was the one being compiled.
	 */
	for (i = 0; i < sz; i++)
		fprintf(fp, i ? ",0x%02x" : "0x%02x", b[i]);
	/*
	 *	The decimal in the comment is for the reader.  It is NOT how the
	 *	value travels -- see the note above on why the text cannot be
	 *	trusted to carry it.
	 */
	fprintf(fp, "\t# %.17g\n", x);
}

prconr(fp, type, x)
FILEP fp;
int type;
double x;
{
	prconr_bytes(fp, x, type == TYREAL ? SZFLOAT : SZDOUBLE);
}



praddr(fp, stg, varno, offset)
FILE *fp;
int stg, varno;
ftnint offset;
{
char *memname();

if(stg == STGNULL)
	fprintf(fp, "\t.long\t0\n");
else
	{
	fprintf(fp, "\t.long\t%s", memname(stg,varno));
	if(offset)
		fprintf(fp, "+%ld", offset);
	fprintf(fp, "\n");
	}
if(fp == initfile)
	i_offset += SZADDR;
else
	a_offset += SZADDR;
}


pralign(k)
int k;
{
register int lg = 0;

if(k > 4)
	{
	if(i_offset & 7)
		lg = 8 - (i_offset & 7);
	}
else if(k > 2)
	{
	if(i_offset & 3)
		lg = 4 - (i_offset & 3);
	}
else if(k > 1)
	{
	if(i_offset & 1)
		lg = 1;
	}
else
	return;
if(lg > 0)
	{
	fprintf(initfile, "\t.space\t%d\n", lg);
	i_offset += lg;
	}
}



prspace(n)
int n;
{

fprintf(initfile, "\t.space\t%d\n", n);
i_offset += n;
}


preven(k)
int k;
{
register int lg = 0;

if(k > 4)
	{
	if(a_offset & 7)
		lg = 8 - (a_offset & 7);
	}
else if(k > 2)
	{
	if(a_offset & 3)
		lg = 4 - (a_offset & 3);
	}
else if(k > 1)
	{
	if(a_offset & 1)
		lg = 1;
	}
else
	return;
if(lg > 0)
	{
	fprintf(asmfile, "\t.space\t%d\n", lg);
	a_offset += lg;
	}
}



praspace(n)
int n;
{

fprintf(asmfile, "\t.space\t%d\n", n);
a_offset += n;
}



vaxgoto(index, nlab, labs)
expptr index;
register int nlab;
struct Labelblock *labs[];
{
register int i;
register int arrlab;

/*
 *	PORT: computed GOTO.  This is only reached for TARGET == VAX; the i386
 *	goes through prcmgoto below (putpcc.c selects on TARGET).  The error
 *	stays so that a future caller on the wrong target says so rather than
 *	emitting nothing.
 */
err("vaxgoto called on a non-VAX target -- use prcmgoto");
}


prarif(p, neg, zer, pos)
expptr p;
int neg, zer, pos;
{
int type;

type = p->headblock.vtype;
putforce(type, p);
/*
 *	PORT: one compare and three jumps, where the VAX used tstl/tstw/tstd
 *	followed by jlss/jeql/jbr.
 *
 *	The VAX test mnemonics set the condition codes from a register; i386
 *	`tstl' becomes `cmpl $0' against %eax (the same idea, spelled out)
 *	and `tstw' becomes `cmpw $0' against %ax.  `tstd' is a DOUBLE, and
 *	its replacement is the x87 sequence below -- see the note there for
 *	why it is not an integer compare.
 *
 *	The branches are je/jl/jmp for jeql/jlss/jbr.
 *
 *	NOTE the operand: the value is in the register the VAX called r0, and
 *	on i386 that is %eax -- because putforce() above put it there, and
 *	because F77ABI.md says integers arrive and leave in %eax.  It happens
 *	to match what code.c does for C, which is why this is a rename and
 *	not a rethink.
 */
if(type == TYLONG)
	p2pass("\tcmpl\t$0,%eax");
else if (type == TYSHORT)
	p2pass("\tcmpw\t$0,%ax");
else
	{
	/*
	 *	A DOUBLE.  The VAX had `tstd', which set the condition codes
	 *	from a 64-bit float in r0/r1.  i386 has no such thing, and the
	 *	x87 is the only place a double lives -- F77ABI.md puts it at
	 *	fpregaddr(0), -64(%ebp), and putforce() leaves it there.
	 *
	 *	fldl + ftst compares st(0) against +0.0 and sets the x87
	 *	condition bits; fstsw moves them into %ax and sahf maps them
	 *	onto the ordinary flags (C0->CF, C3->ZF, C2->PF).  So after
	 *	sahf: `jb' is "less than zero" and `je' is "equal to zero".
	 *
	 *	WHY ftst AND NOT A TWO-WORD INTEGER COMPARE: comparing the
	 *	sign bit of the high word is simpler and uses no x87, but it
	 *	takes -0.0 as negative, where Fortran says -0.0 IS zero.  ftst
	 *	gets that right, and the sequence costs four instructions.
	 *
	 *	The five instructions below are in f77as.s's TARGET section,
	 *	so the gate proves they assemble before this path can rot.
	 */
	/*
	 *	`flds' for a REAL, `fldl' for a DOUBLE.
	 *
	 *	This was `fldl' for both, and a REAL is four bytes: the slot at
	 *	-64(%ebp) holds a SINGLE after `fstps', so `fldl' read eight
	 *	bytes -- the single plus whatever the next frame word held.  For
	 *	-1.5f (0xBFC00000) with a zero high word that is 0x00000000BFC00000,
	 *	a positive denormal near 1e-314, so `jb' and `je' both missed and
	 *	the POSITIVE arm was taken:
	 *
	 *		F77FLOW arithif neg want -1 got 1
	 *
	 *	The value has to reach ftst as the width it was written as.  A
	 *	single loads with flds and pops with fstps; a double with fldl and
	 *	fstpl.  `type` is the arithmetic IF's expression type, and TYREAL
	 *	is the only case that is not a double here (TYLOGICAL/TYINTEGER
	 *	were handled above as integer compares).
	 */
	if (type == TYREAL)
		p2pass("\tflds\t-64(%ebp)");
	else
		p2pass("\tfldl\t-64(%ebp)");
	p2pass("\tftst");
	/*
	 *	`fstsw' with NO operand: this assembler's table gives it zero
	 *	arguments, and it stores the status word into %ax by definition
	 *	(the 0x9B wait + 0xE0 0xDD form).  `fstsw %ax' is what the
	 *	architecture manual calls it and what the assembler rejects.
	 *	The port's own table.c already writes it bare, which is where
	 *	this should have been checked the first time.
	 */
	p2pass("\tfstsw");
	p2pass("\tsahf");
	/*
	 *	And pop the same width that was pushed.  `fstpl' wrote eight
	 *	bytes over a four-byte REAL slot, which clobbered the next frame
	 *	word as well as losing the value.
	 */
	if (type == TYREAL)
		p2pass("\tfstps\t-64(%ebp)");
	else
		p2pass("\tfstpl\t-64(%ebp)");
	p2pi("\tjb\tL%d", neg);
	p2pi("\tje\tL%d", zer);
	p2pi("\tjmp\tL%d", pos);
	return;
	}
p2pi("\tjl\tL%d", neg);
p2pi("\tje\tL%d", zer);
p2pi("\tjmp\tL%d", pos);
}




char *memname(stg, mem)
int stg, mem;
{
static char s[20];

switch(stg)
	{
	case STGCOMMON:
	case STGEXT:
	case STGINTR:
		sprintf(s, "_%s", varstr(XL, extsymtab[mem].extname) );
		break;

	case STGBSS:
	case STGINIT:
		sprintf(s, "v.%d", mem);
		break;

	case STGCONST:
		sprintf(s, "L%d", mem);
		break;

	case STGEQUIV:
		sprintf(s, "q.%d", mem+eqvstart);
		break;

	default:
		badstg("memname", stg);
	}
return(s);
}




prlocvar(s, len)
char *s;
ftnint len;
{
fprintf(asmfile, "\t.lcomm\t%s,%ld\n", s, len);
}




char *
/*
 *	packbytes -- the bytes of a DATA-statement constant.
 *
 *	A DATA constant does not go through prconr: wrtdata() merges raw bytes
 *	into a scratch file and those bytes become the initialised data.  The
 *	VAX version therefore copied the HOST representation straight out of
 *	`cd[]', and copied it with the WRONG WIDTH as well -- `case TYREAL'
 *	shared the integer arm and took `ci', which is the first four bytes of
 *	a host double, not the value rounded to a single.
 *
 *	Both are fixed by handing every floating case to ieee_bytes(), which is
 *	what prconr uses.  One conversion, two callers: a second route into the
 *	object file is a second chance to emit the host's layout, and that is
 *	exactly how every DATA constant in every Fortran program came out
 *	VAX D-float while the assignment form was right.
 */
packbytes(cp)
register Constp cp;
{
  static char shrt[2];
  static char lng[4];
  static char quad[8];
  static char oct[16];

  switch (cp->vtype)
    {
    case TYSHORT:
      *((short *) shrt) = (short) cp->constant.ci;
      return (shrt);

    case TYLONG:
    case TYLOGICAL:
      *((int *) lng) = cp->constant.ci;
      return (lng);

    case TYREAL:
      ieee_bytes(cp->constant.cd[0], SZFLOAT, (unsigned char *) lng);
      return (lng);

    case TYDREAL:
      ieee_bytes(cp->constant.cd[0], SZDOUBLE, (unsigned char *) quad);
      return (quad);

    case TYCOMPLEX:
      ieee_bytes(cp->constant.cd[0], SZFLOAT, (unsigned char *) quad);
      ieee_bytes(cp->constant.cd[1], SZFLOAT,
                 (unsigned char *) quad + SZFLOAT);
      return (quad);

    case TYDCOMPLEX:
      ieee_bytes(cp->constant.cd[0], SZDOUBLE, (unsigned char *) oct);
      ieee_bytes(cp->constant.cd[1], SZDOUBLE,
                 (unsigned char *) oct + SZDOUBLE);
      return (oct);

    default:
      badtype("packbytes", cp->vtype);
    }
}




prsdata(s, len)
register char *s;
register int len;
{
  static char *longfmt = "\t.long\t0x%x\n";
  static char *wordfmt = "\t.word\t0x%x\n";
  static char *bytefmt = "\t.byte\t0x%x\n";

  register int i;

  i = 0;
  if ((len - i) >= 4)
    {
      fprintf(initfile, longfmt, *((int *) s));
      i += 4;
    }
  if ((len - i) >= 2)
    {
      fprintf(initfile, wordfmt, 0xffff & (*((short *) (s + i))));
      i += 2;
    }
  if ((len - i) > 0)
    fprintf(initfile,bytefmt, 0xff & s[i]);

  i_offset += len;
  return;
}



prquad(s)
char *s;
{
  static char *quadfmt1 = "\t.quad\t0x%x\n";
  static char *quadfmt2 = "\t.quad\t0x%x%08x\n";

  if ( *((int *) (s + 4)) == 0 )
    fprintf(initfile, quadfmt1, *((int *) s));
  else
    fprintf(initfile, quadfmt2, *((int *) (s + 4)), *((int *) s));

  i_offset += 8;
  return;
}



#ifdef NOTDEF

/*  The code for generating .fill directives has been      */
/*  ifdefed out because of bugs in the UCB VAX assembler.  */
/*  If those bugs are ever fixed (and it seems unlikely),  */
/*  the NOTDEF's should be replaced by UCBVAXASM.          */


prfill(n, s)
int n;
register char *s;
{
  static char *fillfmt1 = "\t.fill\t%d,8,0x%x\n";
  static char *fillfmt2 = "\t.fill\t%d,8,0x%x%08x\n";

  if (*((int *) (s + 4)) == 0)
    fprintf(initfile, fillfmt1, n, *((int *) s));
  else
    fprintf(initfile, fillfmt2, n, *((int *) (s + 4)), *((int *) s));

  return;
}

#endif



prext(ep)
register struct Extsym *ep;
{
  static char *globlfmt = "\t.globl\t_%s\n";
  static char *commfmt = "\t.comm\t_%s,%ld\n";
  static char *labelfmt = "_%s:\n";

  static char *seekerror = "seek error on tmp file";
  static char *readerror = "read error on tmp file";

  char *tag;
  register int leng;
  long pos;
  register int i;
  char oldvalue[8];
  char newvalue[8];
  register int n;
  register int repl;

  tag = varstr(XL, ep->extname);
  leng = ep->maxleng;

  if (leng == 0)
    {
      fprintf(asmfile, globlfmt, tag);
      return;
    }

  if (ep->init == NO)
    {
      fprintf(asmfile, commfmt, tag, leng);
      return;
    }

  fprintf(asmfile, globlfmt, tag);
  pralign(ALIDOUBLE);
  fprintf(initfile, labelfmt, tag);

  pos = lseek(cdatafile, ep->initoffset, 0);
  if (pos == -1)
    {
      err(seekerror);
      done(1);
    }

  *((int *) oldvalue) = 0;
  *((int *) (oldvalue + 4)) = 0;
  n = read(cdatafile, oldvalue, 8);
  if (n < 0)
    {
      err(readerror);
      done(1);
    }

  if (leng <= 8)
    {
      i = leng;
      while (i > 0 && oldvalue[--i] == '\0') /* SKIP */;
      if (oldvalue[i] == '\0')
	prspace(leng);
      else if (leng == 8)
	prquad(oldvalue);
      else
	prsdata(oldvalue, leng);

      return;
    }

  repl = 1;
  leng -= 8;

  while (leng >= 8)
    {
      *((int *) newvalue) = 0;
      *((int *) (newvalue + 4)) = 0;

      n = read(cdatafile, newvalue, 8);
      if (n < 0)
	{
	  err(readerror);
	  done(1);
	}

      leng -= 8;

      if (*((int *) oldvalue) == *((int *) newvalue)
	  && *((int *) (oldvalue + 4)) == *((int *) (newvalue + 4)))
	repl++;
      else
	{
	  if (*((int *) oldvalue) == 0
	      && *((int *) (oldvalue + 4)) == 0)
	    prspace(8*repl);
	  else if (repl == 1)
	    prquad(oldvalue);
	  else
#ifdef NOTDEF
	    prfill(repl, oldvalue);
#else
	    {
	      while (repl-- > 0)
		prquad(oldvalue);
	    }
#endif
	  *((int *) oldvalue) = *((int *) newvalue);
	  *((int *) (oldvalue + 4)) = *((int *) (newvalue + 4));
	  repl = 1;
	}
    }

  *((int *) newvalue) = 0;
  *((int *) (newvalue + 4)) = 0;

  if (leng > 0)
    {
      n = read(cdatafile, newvalue, leng);
      if (n < 0)
	{
	  err(readerror);
	  done(1);
	}
    }

  if (*((int *) (oldvalue + 4)) == 0
      && *((int *) oldvalue) == 0
      && *((int *) (newvalue + 4)) == 0
      && *((int *) newvalue) == 0)
    {
      prspace(8*repl + leng);
      return;
    }

  if (*((int *) (oldvalue + 4)) == 0
      && *((int *) oldvalue) == 0)
    prspace(8*repl);
  else if (repl == 1)
    prquad(oldvalue);
  else
#ifdef NOTDEF
    prfill(repl, oldvalue);
#else
    {
      while (repl-- > 0)
	prquad(oldvalue);
    }
#endif

  prsdata(newvalue, leng);

  return;
}



prlocdata(sname, leng, type, initoffset, inlcomm)
char *sname;
ftnint leng;
int type;
long initoffset;
char *inlcomm;
{
  static char *seekerror = "seek error on tmp file";
  static char *readerror = "read error on tmp file";

  static char *labelfmt = "%s:\n";

  register int k;
  register int i;
  register int repl;
  register int first;
  register long pos;
  register long n;
  char oldvalue[8];
  char newvalue[8];

  *inlcomm = NO;

  k = leng;
  first = YES;

  pos = lseek(vdatafile, initoffset, 0);
  if (pos == -1)
    {
      err(seekerror);
      done(1);
    }

  *((int *) oldvalue) = 0;
  *((int *) (oldvalue + 4)) = 0;
  n = read(vdatafile, oldvalue, 8);
  if (n < 0)
    {
      err(readerror);
      done(1);
    }

  if (k <= 8)
    {
      i = k;
      while (i > 0 && oldvalue[--i] == '\0')
	/*  SKIP  */ ;
      if (oldvalue[i] == '\0')
	{
	  if (SMALLVAR(leng))
	    {
	      pralign(typealign[type]);
	      fprintf(initfile, labelfmt, sname);
	      prspace(leng);
	    }
	  else
	    {
	      preven(ALIDOUBLE);
	      prlocvar(sname, leng);
	      *inlcomm = YES;
	    }
	}
      else
	{
	  fprintf(initfile, labelfmt, sname);
	  if (leng == 8)
	    prquad(oldvalue);
	  else
	    prsdata(oldvalue, leng);
	}
      return;
    }

  repl = 1;
  k -= 8;

  while (k >=8)
    {
      *((int *) newvalue) = 0;
      *((int *) (newvalue + 4)) = 0;

      n = read(vdatafile, newvalue, 8);
      if (n < 0)
	{
	  err(readerror);
	  done(1);
	}

      k -= 8;

      if (*((int *) oldvalue) == *((int *) newvalue)
	  && *((int *) (oldvalue + 4)) == *((int *) (newvalue + 4)))
	repl++;
      else
	{
	  if (first == YES)
	    {
	      pralign(typealign[type]);
	      fprintf(initfile, labelfmt, sname);
	      first = NO;
	    }

	  if (*((int *) oldvalue) == 0
	      && *((int *) (oldvalue + 4)) == 0)
	    prspace(8*repl);
	  else
	    {
	      while (repl-- > 0)
		prquad(oldvalue);
	    }
	  *((int *) oldvalue) = *((int *) newvalue);
	  *((int *) (oldvalue + 4)) = *((int *) (newvalue + 4));
	  repl = 1;
	}
    }

  *((int *) newvalue) = 0;
  *((int *) (newvalue + 4)) = 0;

  if (k > 0)
    {
      n = read(vdatafile, newvalue, k);
      if (n < 0)
	{
	  err(readerror);
	  done(1);
	}
    }

  if (*((int *) (oldvalue + 4)) == 0
      && *((int *) oldvalue) == 0
      && *((int *) (newvalue + 4)) == 0
      && *((int *) newvalue) == 0)
    {
      if (first == YES && !SMALLVAR(leng))
	{
	  prlocvar(sname, leng);
	  *inlcomm = YES;
	}
      else
	{
	  if (first == YES)
	    {
	      pralign(typealign[type]);
	      fprintf(initfile, labelfmt, sname);
	    }
	  prspace(8*repl + k);
	}
      return;
    }

  if (first == YES)	
    {
      pralign(typealign[type]);
      fprintf(initfile, labelfmt, sname);
    }

  if (*((int *) (oldvalue + 4)) == 0
      && *((int *) oldvalue) == 0)
    prspace(8*repl);
  else
    {
      while (repl-- > 0)
	prquad(oldvalue);
    }

  prsdata(newvalue, k);

  return;
}
	    



prendproc()
{
}




prtail()
{
}





prolog(ep, argvec)
struct Entrypoint *ep;
Addrp  argvec;
{
int i, argslot, proflab;
int size;
register chainp p;
register Namep q;
register struct Dimblock *dp;
expptr tp;

p2pass("\t.align\t1");


/*
 *	PORT: the label, then the frame.  The `fudgelabel' branches are gone.
 *
 *	They existed so that a function whose entry had ALREADY been emitted --
 *	by putpcc.c's fake-jump fudge -- could emit the label out of order.  But
 *	that fudge is `#if TARGET == VAX' (putpcc.c:170) and the PDP11 one is
 *	`#if TARGET == PDP11', so for I386 fudgelabel is always 0 and both
 *	branches were unreachable.  Keeping them would have meant three paths
 *	to reason about where there is one.
 *
 *	AND THE FRAME NOW GOES ON A MAIN PROGRAM TOO.  prsave() was called only
 *	for a NAMED subroutine; a PROGRAM took the `_MAIN_:' path and got no
 *	frame at all.  On the VAX that is correct: libF77's main() calls _MAIN_
 *	with `calls', which sets up fp, and a main program's locals live in a
 *	BSS block reached through r11.  i386 has neither -- no `calls', no r11 --
 *	so a main program would have no %ebp, and every reference to its locals
 *	would be relative to whatever %ebp happened to hold.
 *
 *	prsave() is the one place that knows how to set a frame up, so every
 *	non-block procclass calls it.  CLBLOCK still returns first: a BLOCK DATA
 *	subprogram has no code to run.
 */
/*
 *	A MAIN PROGRAM GETS `_MAIN_:' AS WELL AS ITS OWN NAME.
 *
 *	libF77's main() calls MAIN_() and nothing else knows a Fortran
 *	PROGRAM by name, so `_MAIN_' must be defined by the program object.
 *	This emitted only the program's name when it had one, which is right
 *	for a SUBROUTINE (its name IS how Fortran calls it) and wrong for a
 *	PROGRAM: `PROGRAM F77PROG' emitted `_f77prog_:' alone, and the link
 *	reported `_MAIN_' undefined while the assembly had declared it
 *	`.globl'.  A global declared and never defined is the shape of this
 *	bug, and the declaration came from puthead("MAIN_", CLMAIN).
 *
 *	BOTH LABELS, not a swap.  The program's own name is declared
 *	`.globl' as well -- prext() emits a bare `.globl' for a symbol with
 *	no storage, and the program name is one -- so it too needs a
 *	definition or the link simply reports the other name as undefined
 *	instead.  The VAX carries both for the same reason: its fudgelabel
 *	path emits `_<name>:' and its non-fudge path emits `_MAIN_:'.
 */
if(procclass == CLMAIN) {
	if(ep->entryname)
		p2ps("_%s:",  varstr(XL, ep->entryname->extname));
	p2pass( "_MAIN_:" );
} else if(ep->entryname)
	p2ps("_%s:",  varstr(XL, ep->entryname->extname));

if(procclass == CLBLOCK)
	return;

prsave(newlabel());
/*
 *	The locals base load is GONE, and it was F2's scaffolding.
 *
 *	`movl $v.N,r11' set the VAX's locals-base register: on the VAX a
 *	function's locals live in a BSS block and are addressed as N(r11), so
 *	something has to load r11.  i386 has no such register -- %ebx, %esi and
 *	%edi are register-variable candidates, and %ecx is scratch that does
 *	not survive a call -- so F2 emitted it into %ecx as a placeholder that
 *	assembled and did nothing useful.
 *
 *	Now that locals are %ebp-relative (proc.c's memoffset is negative for
 *	I386 and autoleng starts at 128), there is no base register to load and
 *	no BSS block to point at.  The line is deleted rather than left emitting
 *	a load into a register nothing reads.
 */
if(argvec)
	{
	if (argvec->tag != TADDR) badtag ("prolog",argvec->tag);
	argloc = argvec->memoffset->constblock.constant.ci + SZINT;
			/* first slot holds count */
	if(proctype == TYCHAR)
		{
		mvarg(TYADDR, 0, chslot);
		mvarg(TYLENG, SZADDR, chlgslot);
		argslot = SZADDR + SZLENG;
		}
	else if( ISCOMPLEX(proctype) )
		{
		mvarg(TYADDR, 0, cxslot);
		argslot = SZADDR;
		}
	else
		argslot = 0;

	for(p = ep->arglist ; p ; p =p->nextp)
		{
		q = (Namep) (p->datap);
		mvarg(TYADDR, argslot, q->vardesc.varno);
		argslot += SZADDR;
		}
	for(p = ep->arglist ; p ; p = p->nextp)
		{
		q = (Namep) (p->datap);
		if(q->vtype==TYCHAR && q->vclass!=CLPROC)
			{
			if(q->vleng && ! ISCONST(q->vleng) )
				mvarg(TYLENG, argslot,
					q->vleng->addrblock.memno);
			argslot += SZLENG;
			}
		}
	p2pi("\tleal\t%d(%%ebp),%%eax", argloc-ARGOFFSET);
	p2pi("\tmovl\t$%d,(%%eax)\n", lastargslot/SZADDR);
	}

for(p = ep->arglist ; p ; p = p->nextp)
	{
	q = (Namep) (p->datap);
	if(dp = q->vdim)
		{
		for(i = 0 ; i < dp->ndim ; ++i)
			if(dp->dims[i].dimexpr)
				puteq( fixtype(cpexpr(dp->dims[i].dimsize)),
					fixtype(cpexpr(dp->dims[i].dimexpr)));
#ifdef SDB
                if(sdbflag) {
		for(i = 0 ; i < dp->ndim ; ++i) {
			if(dp->dims[i].lbaddr)
				puteq( fixtype(cpexpr(dp->dims[i].lbaddr)),
					fixtype(cpexpr(dp->dims[i].lb)));
			if(dp->dims[i].ubaddr)
				puteq( fixtype(cpexpr(dp->dims[i].ubaddr)),
					fixtype(cpexpr(dp->dims[i].ub)));
		    
                                                }
                            }
#endif
		size = typesize[ q->vtype ];
		if(q->vtype == TYCHAR)
			if( ISICON(q->vleng) )
				size *= q->vleng->constblock.constant.ci;
			else
				size = -1;

		/* on VAX, get more efficient subscripting if subscripts
		   have zero-base, so fudge the argument pointers for arrays.
		   Not done if array bounds are being checked.

		   THIS IS A VAX OPTIMISATION AND IT IS WRONG ON I386.
		   It moves the dummy array's pointer back by
		   baseoffset*size, which only makes sense if the element
		   address is then computed as subscript*size.  The i386
		   subscript code does NOT do that -- it computes the plain
		   Fortran offset, (i-1) + (j-1)*dim1, times the element size
		   -- so the two subtractions add up and every element access
		   lands baseoffset elements too low.

		   Measured on FCVS fm080/fs081, whose prologue read
		   `subl $4,12(%ebp)' and `subl $20,16(%ebp)':

			iddn10(2)   emitted 4(%eax)   -> element 1, not 2
			iddn20(1,3) emitted 32(%eax)  -> element 4, not 9
			iddn10(4)=+40 -> 12(%edx)     -> element 3, not 4

		   which is exactly the report: 674 gives 2+0+0+999 = 1001
		   where 1015 belongs, 676 leaves element 2 at 4, and 677
		   finds 40 in element 3.  Loads and stores shift alike, so
		   this is one defect and not a caller/callee disagreement.
		*/
		if(dp->basexpr)
			puteq( 	cpexpr(fixtype(dp->baseoffset)),
				cpexpr(fixtype(dp->basexpr)));
#if TARGET == VAX
#ifdef SDB
		if( (! checksubs) && (! sdbflag) )
#else
		if(! checksubs)
#endif
			{
			if(dp->basexpr)
				{
				if(size > 0)
					tp = (expptr) ICON(size);
				else
					tp = (expptr) cpexpr(q->vleng);
				putforce(TYINT,
					fixtype( mkexpr(OPSTAR, tp,
						cpexpr(dp->baseoffset)) ));
				p2pi("\tsubl\t%%eax,%d(%%ebp)",
					p->datap->nameblock.vardesc.varno +
						ARGOFFSET);
				}
			else if(dp->baseoffset->constblock.constant.ci != 0)
				{
				char buff[25];
				if(size > 0)
					{
					sprintf(buff, "\tsubl\t$%ld,%d(%%ebp)",
						dp->baseoffset->constblock.constant.ci * size,
						p->datap->nameblock.vardesc.varno +
							ARGOFFSET);
					}
				else	{
					putforce(TYINT, mkexpr(OPSTAR, cpexpr(dp->baseoffset),
						cpexpr(q->vleng) ));
					sprintf(buff, "\tsubl\t%%eax,%d(%%ebp)",
						p->datap->nameblock.vardesc.varno +
							ARGOFFSET);
					}
				p2pass(buff);
				}
			}
#endif	/* TARGET == VAX */
		}
	}

if(typeaddr)
	puteq( cpexpr(typeaddr), mkaddcon(ep->typelabel) );
/* replace to avoid long jump problem
putgoto(ep->entrylabel);
*/
p2pi("\tjmp\tL%d", ep->entrylabel);
}

/*
 *	fixlwm -- GONE, and this comment is where it was.
 *
 *	It emitted `.set LWM<n>,<mask>' so that the `.word LWM<n>' at a
 *	function's entry would assemble into the VAX register mask, which
 *	`calls' and `ret' used to save and restore the callee's registers.
 *
 *	i386 has no entry mask, so there is nothing for a mask to describe and
 *	nothing reading it: prsave() pushes %ebx/%esi/%edi explicitly and
 *	goret() pops them.  The `.word' is gone too -- leaving it in place
 *	would put a stray data word at the start of every function, in the
 *	middle of the instruction stream, and the first thing the CPU would do
 *	on entry is try to decode it.
 *
 *	What "saved" was never a decision, either: the mask came from an array
 *	indexed by highregvar, i.e. whichever registers the BACK END happened to
 *	use, so the callee's obligation to its caller depended on an allocation
 *	result.  Pushing all three callee-saved registers unconditionally is what
 *	F77ABI.md decides instead, and it is the reason the epilogue is a fixed
 *	sequence rather than a conditional one.
 */


prhead(fp)
FILEP fp;
{
#if FAMILY==PCC
	p2triple(PCCF_FLBRAC, ARGREG-highregvar, procno);
	p2word( (long) (BITSPERCHAR*autoleng) );
	p2flush();
#endif
}

/*
 * prcmgoto -- the computed-GOTO dispatch AND its table.
 *
 *	`GO TO (t1,...,tn), i' jumps to t_i when 1 <= i <= n and falls through
 *	to the next statement otherwise.  VAX does it with `casel r0,$1,$n-1'
 *	plus a table of self-relative .word offsets.  i386 has no such
 *	instruction, so this emits the algorithm ccom's genswitch already uses
 *	for a C switch -- the only indexed jump form PROVEN to work here:
 *
 *		cmpl	$1,%eax			# i < 1 ?
 *		jb	Lskip
 *		cmpl	$n,%eax			# i > n ?
 *		ja	Lskip
 *		shll	$2,%eax			# byte index
 *		addl	$Ltab,%eax		# entry address
 *		movl	(%eax),%eax		# LOAD the entry...
 *		jmp	*%eax			# ...then jump to it
 *		.align	2			# 4 bytes: the table indexes by 4
 *	Ltab:
 *		.long	Lskip			# entry 0: out of range
 *		.long	L<t1> ... L<tn>
 *
 *	Two steps at the end, not one.  `jmp *Ltab(,%eax,4)' is the obvious
 *	spelling and it DOES NOT ASSEMBLE here -- the assembler's own test
 *	established that (HISTORY, "The assembler has a test").  Loading first
 *	also states the intent: the table holds ADDRESSES, so jumping straight
 *	at it would land in the table.
 *
 *	EVERYTHING GOES THROUGH THE PCC STREAM, not asmfile.  prlabel() and
 *	prcona() write straight to asmfile, which is the file pass 1's prologue
 *	goes in -- f1's output is APPENDED after it.  A table written there
 *	would sit at the top of the assembly and its labels would be nowhere
 *	near the code that jumps through them.
 *
 *	Indexing by the RAW i means entry i is the i'th label with no
 *	arithmetic and entry 0 is the fall-through, which is why the bounds
 *	check is against 1 and n.  Nothing can fall into the table: the
 *	dispatch either jumps or jumps.
 */
prcmgoto(index, nlab, skiplabel, labarray, labs)
expptr index;
int nlab;
int skiplabel;
int labarray;
struct Labelblock *labs[];
{
int i;

putforce(TYINT, index);		/* leaves the index in %eax */
p2pass("\tcmpl\t$1,%eax");
p2pi("\tjb\tL%d", skiplabel);
p2pi("\tcmpl\t$%d,%%eax", nlab);
p2pi("\tja\tL%d", skiplabel);
p2pass("\tshll\t$2,%eax");
p2pi("\taddl\t$L%d,%%eax", labarray);
p2pass("\tmovl\t(%eax),%eax");
p2pass("\tjmp\t*%eax");

p2pass("\t.align\t2");
p2pi("L%d:", labarray);
p2pi("\t.long\tL%d", skiplabel);
for(i = 0 ; i < nlab ; ++i)
	/*
	 *	A null entry still gets a slot.  Skipping it would shorten
	 *	the table and shift every label after it onto the wrong
	 *	index -- a wrong target rather than a missing one.
	 */
	p2pi("\t.long\tL%d", labs[i] ? labs[i]->labelno : skiplabel);

	/*
	 *	The fall-through point, after the table.  The release called
	 *	putlabel(skiplabel) from putcmgo, which writes to asmfile --
	 *	the wrong stream, so the label would have been defined at the
	 *	top of the file and the out-of-range jump would have gone
	 *	nowhere.  It is emitted here, where it belongs: past the data.
	 */
	p2pi("L%d:", skiplabel);
}
