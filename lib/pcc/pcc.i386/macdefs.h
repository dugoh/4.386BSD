/*	macdefs.h — i386 PCC machine definitions	*/

#ifndef _MACDEFS_
#define _MACDEFS_

#define makecc(val,i)	lastcon = (lastcon<<8)|((val<<24)>>24);		

/*
 * Stack frame layout.
 * ARGINIT: offset of first argument from frame pointer (in bits).
 * AUTOINIT: initial offset for automatic variables.
 * Arguments are above FP (positive offsets), autos/temps below (negative).
 */
#define ARGINIT		(2*SZINT)	/* FP-relative: first arg at 8(%ebp) */
#define AUTOINIT	(3*SZINT)	/* FP-relative: skip saved EBX+ESI+EDI below EBP */

/*
 * Storage space requirements (in bits).
 */
#define SZCHAR		8
#define SZSHORT		16
#define SZINT		32
#define SZLONG		32
#define SZPOINT		32

#define SZFLOAT		32
#define SZDOUBLE	64

/*
 *	MASKFOR -- (1 << bits) - 1, correct for bits up to and including
 *	SZINT.
 *
 *	local2.c writes this as `(1 << dstlen * SZCHAR) - 1' in several
 *	places, and for a 4-byte destination that is `1 << 32' on an int,
 *	which is undefined.  The VAX's ashl answers 0 for a count of 32, so
 *	the mask came out -1 and every one of those sites was right by
 *	accident.  A machine that masks shift counts to five bits -- every
 *	x86, ARM and PowerPC -- answers 1, giving a mask of 0, which zeroes
 *	the constant being converted: `return 42' would compile to
 *	`movl $0,%eax'.
 *
 *	That is why the back end could not be built or tested anywhere but
 *	a VAX, which is the one thing CROSSBUILD.md says it must be.  A
 *	full-width mask is all ones, and saying so costs nothing: the
 *	value is the same one the VAX was already computing.
 */
#define	MASKFOR(bits)	((bits) >= SZINT ? -1 : ((1 << (bits)) - 1))

/*
 * Alignment constraints (in bits).
 */
#define ALCHAR		8
#define ALSHORT		16
#define ALINT		32
#define ALLONG		32
#define ALPOINT		32
#define ALSTACK		32
#define ALSTRUCT	8

#define ALFLOAT		32
#define ALDOUBLE	32

/*
 * Format strings for printing constants.
 */
#define ACONFMT	"$0x%lx"
#define CONFMT	"%ld"
#define LABFMT	"LLB%d"

typedef	long	CONSZ;
typedef	unsigned long	U_CONSZ;
typedef	long	OFFSZ;

/*
 *	FPREG_FLOOR -- how deep the frame must reach, in bytes below the saved
 *	registers.
 *
 *	fpregaddr() addresses the x87 slots at -64 to -120(%ebp) and
 *	fpreg_cw() at -128, and NONE of them is in maxoff: PCC hands those
 *	slots out by register number rather than through the temporary
 *	allocator.  So a frame sized from maxoff alone would put %esp above
 *	them, and the first fstp would write below the stack pointer.
 *
 *	116 = 128 - 12.  128 is the deepest slot; 12 is the three saved
 *	registers, which the frame adjustment has already subtracted when it
 *	applies this.  Both the C path (code.c's bfcode) and the Fortran path
 *	(local2.c's eobl2) size their frame from it; it lives here so they
 *	cannot disagree.
 */
#define	FPREG_FLOOR	116

/*
 *	FPREG_RESERVE -- where an automatic or temporary may start, in bits.
 *
 *	FPREG_FLOOR sizes the FRAME so %esp reaches past the x87 slots, but
 *	it does not keep the ALLOCATOR out of them: automatics were handed
 *	out from AUTOINIT (12 bytes) downward, straight through -64..-128
 *	where fpregaddr() and fpreg_cw() put their slots.  A function with a
 *	double expression and enough automatics had the two written in the
 *	same eight bytes.
 *
 *	Measured once already, in libm's drem: `px' lived at -64(%ebp), a
 *	magnitude constant was built there, and the next `*px' faulted --
 *	which surfaced as sin(0.0) failing, because sin calls drem.  The
 *	fix then was to move the arithmetic into scalb, whose `px' sits at
 *	-32: a positional workaround, not a repair.
 *
 *	128 bytes is the deepest slot, so automatics begin below it.  Both
 *	pass 1 (pftn.c sets autooff from this) and the frame size follow,
 *	because maxoff is derived from the offsets the allocator actually
 *	hands out -- so reserving the band grows the frame by the same 116
 *	bytes FPREG_FLOOR already assumed, rather than leaving automatics
 *	below %esp.
 */
#define	FPREG_RESERVE	(128*SZCHAR)	/* bits: below fpreg_cw()'s slot */

#define CCTRANS(x) x

/*
 * i386 Register Model
 *
 *  0: EAX — scratch (caller-save), return value
 *  1: EDX — scratch (caller-save), high word of mul/div
 *  2: ECX — scratch (caller-save), shift count
 *  3: EBX — saved (callee-save)
 *  4: ESI — saved (callee-save)
 *  5: EDI — saved (callee-save)
 *  6: EBP — frame pointer (not allocatable)
 *  7: ESP — stack pointer (not allocatable)
 *
 * MINRVAR/MAXRVAR define the range available for register variables.
 *
 * These must be the *callee-saved* registers only, 3..5 (EBX, ESI, EDI).
 * A register variable is by definition live somewhere across a call, and
 * EAX/EDX/ECX are destroyed by every call; handing one out would
 * miscompile silently.  4.3BSD makes the same split on the VAX, where
 * temporaries are R0-R5 and register variables R6-R11, and callee-save
 * comes from the entry mask.  Here it comes from the prologue pushing
 * EBX, ESI and EDI.
 *
 * rstatus[] below already marks 0-2 as temporary and 3-5 as not; this
 * range has to agree with it.  It did not, and the disagreement showed
 * up as "register allocation error" when a function had four or more
 * register variables and allchk() found a temporary still busy at a
 * call: the fourth variable had been given ECX.
 */
#define MINRVAR		3
#define MAXRVAR		5
#define STKREG		6	/* EBP — FP-relative frame */

/*
 *	NBYTEREG -- how many general registers can be named at byte width.
 *
 *	The byte registers are al, cl, dl and bl and nothing else: they are
 *	the low halves of %eax, %edx, %ecx and %ebx, which rnames[] numbers
 *	0..3.  %esi and %edi have a 16-bit name (%si, %di) but no 8-bit one.
 *
 *	So a char value must not be allocated to %esi or %edi.  The emitter
 *	names a byte operand through widenick(), which hands back the FULL
 *	name when there is no byte column to hand back -- deliberately, so a
 *	missing byte form is loud rather than silently wrong.  The assembler
 *	then refuses it, correctly: "movb ...,%esi" is not an instruction.
 *
 *	usable() in allo.c enforces this.  It narrows the pool for a char
 *	expression from six registers to four, which is why it is worth
 *	saying out loud: the VAX never had to think about it, because all
 *	sixteen of its registers have a byte form and only the first four
 *	here do.  egrep is what surfaced it -- "cmap[*(unsigned char *)s--]"
 *	loads a byte into whichever register the allocator chose, and with
 *	three register variables in play %esi was in reach.
 */
#define NBYTEREG	4

/*
 * Register set size (for rstatus[] array).
 * 8 integer registers + 8 x87 stack slots.
 */
#define REGSZ		16

/*
 * Stack grows downward.
 */
#define BACKAUTO
#define BACKTEMP

/*
 * i386 is little-endian — bytes run right to left within a word.
 */
#define RTOLBYTES

/*
 * The assembler handles string/data initializations.
 */
#define ASSTRINGS
#define STABDOT
#define LCOMM

/*
 * SPRECC: what it MEANS, what it COSTS, and why it is still here.
 *
 *	"Single precision in single not double."  With it defined, a float
 *	result that lands in a register keeps type FLOAT instead of being
 *	retyped DOUBLE by allo(), so a float expression is computed in single
 *	precision.  K&R C says the opposite -- 16777216.0f + 1.0f is
 *	16777217.0 -- and this compiler therefore rounds.  That is a real
 *	deviation and `floatprec' is the test that measures it, so the
 *	deviation is gated rather than assumed.
 *
 *	WHY IT CANNOT SIMPLY COME OFF, measured, not guessed: remove this
 *	define and
 *
 *		double d;  float f;  int i;
 *		d = f + i;
 *
 *	compiles to
 *
 *		fldl  -64(%ebp)
 *		fstpl -64(%ebp)
 *
 *	repeated until the node pool is exhausted -- "expression causes
 *	compiler loop: try simplifying" after 10*TREESZ nodes (seen on
 *	ps.c:1066, newfs/mkfs.c:523, fsck/main.c:263, asmain.c:427).  The
 *	SCONV that matches DOUBLE<-FLOAT writes its result back into the
 *	operand's own slot, so the tree still contains the same conversion
 *	and match() finds the same entry again, for ever.
 *
 *	Upstream never meets that shape: without SPRECC, pcc.vax compiles
 *	the float<->double SCONV entries OUT (table.c: "#if defined(FORT)
 *	|| defined(SPRECC)") and the operand is converted earlier, as a
 *	register pair.  This port copied those entries unconditionally and
 *	has no register-pair widening, so the shape is reachable here.
 *
 *	The work to remove this define, therefore, is: make that conversion
 *	consumable (its own slot, and the parent operand redirected to it),
 *	THEN drop the define and flip what `floatprec' asserts.
 *
 *	NOT NOW, and that is a decision rather than an oversight: the define
 *	stays until the port's userland and kernel milestones are complete.
 *	`floatprec' runs in the gate and asserts this behaviour on every run,
 *	so a future table.c edit that changes float promotion fails the gate
 *	instead of changing it silently.  See MISCTODO, "SPRECC stays".
 */
#define SPRECC

/*
 * Enums are stored as full ints.
 */
#define ENUMSIZE(high,low) INT

/*
 * Support for address-of OREG (leal).
 */
#define ADDROREG

/*
 * Fixups at symbol definition / argument time.
 */
#define FIXDEF(p)	if (!nerrors) outstab(p); else
#define FIXARG(p)	if (!nerrors) fixarg(p); else
#define FIXSTRUCT(p,q)	if (!nerrors) outstruct(p,q); else

#ifndef ncopy
#define	ncopy(q, p)	((q)->in = (p)->in)
#endif

#define aobeg()
#define aocode(p)
#define aoend()

#define	PRTDCON		/* machine-specific prtdcon() */
extern	prtdcon();

/*
 *	The condition code to BRANCH on for a comparison, given the operator
 *	and the OPLOG node it came from.
 *
 *	On this machine an x87 comparison leaves its answer in the x87 status
 *	word, and `fstsw' + `sahf' copy it into EFLAGS -- but into CF, PF and
 *	ZF only.  SF becomes the x87's BUSY bit, and OF is not written at all.
 *	So the signed branches (`jl', `jle', `jge', `jg') are meaningless
 *	after a float compare: they read flags the x87 never set.
 *
 *	`fstsw' leaves CF set when the first operand is LESS, which is the
 *	unsigned convention, so a float comparison must branch UNSIGNED.
 *	Equality is unaffected, which is why `je'/`jne' always work.
 *
 *	This is a hook rather than a local rule because the branch is emitted
 *	in two places: by the template walker in local2.c, and directly by
 *	mip/reader.c's fast path for `x < 0'.  The second one bypassed the
 *	first, and that is how `if (arg < 0)' came out as `jge' -- which
 *	branches on the x87 BUSY bit and whatever the last integer
 *	instruction left in OF.  In cvt() it took the branch that skips the
 *	negation, and the loop that follows never terminated.
 */
extern	int ccfp();

#endif
