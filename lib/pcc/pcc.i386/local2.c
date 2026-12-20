#ifndef lint
static char sccsid[] = "@(#)local2.c	1.32 (Berkeley) 2/29/88";
#endif

# include "pass2.h"
# include <ctype.h>

/*
 *	Defined further down, and used by stasg() above their definitions.
 *	A K&R compiler assumes 'int f()' at first use and then calls the real
 *	'char *f()' a redeclaration, which is how these came to be needed.
 */
char	*widenick();
char	*spare_at();

# define putstr(s)	fputs((s), stdout)
# define ISCHAR(p)	(p->in.type == UCHAR || p->in.type == CHAR)

/*
 * Declared before their first use: this compiler treats a call to an
 * undeclared function as an implicit "int f()", and then complains that the
 * real definition is a redeclaration with a different type.
 */
char *spare();
int regsused();

/* where a float/double register lives; see adrput() */
char *fpregaddr();
char *fpregaddr_hi();
char *fpreg_cw();
int ismem();
int isfpnode();

# ifdef FORT
int ftlab1, ftlab2;
# endif
/* a lot of the machine dependent parts of the second pass */

# define BITMASK(n) ((1L<<n)-1)

# ifndef ONEPASS
/*ARGSUSED*/
where(c){
	fprintf( stderr, "%s, line %d: ", filename, lineno );
	}
# endif

lineid( l, fn ) char *fn; {
	/* identify line l and file fn */
	printf( "#	line %d, file %s\n", l, fn );
	}

int ent_mask;

/*
 *	Pass 1's record of the lowest register number a register variable
 *	reached in the function being compiled (xdefs.c).  setregs() needs
 *	it to know which of %ebx/%esi/%edi are free.
 */
extern int minrvar;

/*
 *	eobl2's FORT branch needs two globals that no header declares.
 *
 *	maxoff is defined in code.c (the deepest automatic or temporary in
 *	the function, in bits); ftnno is defined in reader.c for the Fortran
 *	reader and in xdefs.c for the C one -- two definitions of the same
 *	name in two halves of the compiler, only ever linked one at a time.
 *	Both are declared here rather than moving them: this is the first
 *	file that needs to see them, and a header change would touch every
 *	build.
 */
extern OFFSZ maxoff;
extern int ftnno;

/*	order.c and reader.c, used to fold an address into an OREG. */
extern	offstar();

eobl2(){
#ifdef FORT
	/*
	 *	The frame size, sent backwards in time.
	 *
	 *	Pass 1 does not know how big the frame is when it emits the
	 *	prologue: f1 has not yet allocated the temporaries.  So the
	 *	prologue emits `subl $LF<n>,%esp' against a symbol that does not
	 *	exist, and this function defines it at FRBRAC -- the end of the
	 *	function -- once maxoff is known.  The assembler is being used
	 *	as a two-pass scratchpad to carry a number backwards.
	 *
	 *	The arithmetic is code.c's, deliberately: maxoff is in BITS and
	 *	includes the 96 bits of saved registers, so take AUTOINIT out,
	 *	convert to bytes, align to 4 for %esp, and raise to the x87
	 *	floor.  Writing it differently here would be a second opinion
	 *	about the same frame.
	 *
	 *	ONLY when FORT is defined.  For C the frame size IS known when
	 *	the prologue is emitted (code.c's deferred adjustment), so this
	 *	body would be dead weight -- which is why the release's version
	 *	is empty and why this one was a no-op until Fortran needed it.
	 */
	{
		OFFSZ spoff;

		spoff = maxoff;
		if( spoff >= AUTOINIT ) spoff -= AUTOINIT;
		spoff /= SZCHAR;
		SETOFF( spoff, 4 );
		if( spoff < FPREG_FLOOR ) spoff = FPREG_FLOOR;
		printf( "\t.set\tLF%d,%ld\n", ftnno, spoff );
	}
#endif
	ent_mask = 0;
	maxargs = -1;
	}

struct hoptab { int opmask; char * opstring; } ioptab[] = {

	PLUS,	"add",
	MINUS,	"sub",
	MUL,	"mul",
	DIV,	"div",
	MOD,	"div",
	OR,	"or",
	ER,	"xor",
	AND,	"and",
	-1,	""    };

hopcode( f, o ){
	/* output the appropriate string from the above table */

	register struct hoptab *q;

	if(asgop(o))
		o = NOASG o;
	for( q = ioptab;  q->opmask>=0; ++q ){
		if( q->opmask == o ){
			if(f == 'E')
				printf( "e%s", q->opstring);
			else if(f == 'F')
				printf("f%ss", q->opstring);
			else if(f == 'D')
				printf("f%sl", q->opstring);
			else
				printf( "%s%c", q->opstring, tolower(f));
			return;
			}
		}
	cerror( "no hoptab for %s", opst[o] );
	}

char *
rnames[] = {  /* keyed to register number tokens — i386 */

	"%eax", "%edx", "%ecx", "%ebx", "%esi", "%edi",
	"%ebp", "%esp",
	"%st(0)", "%st(1)", "%st(2)", "%st(3)",
	"%st(4)", "%st(5)", "%st(6)", "%st(7)",
	};

/* output register name and update entry mask */
char *
rname(r)
	register int r;
{

	if (!istreg(r))
		ent_mask |= 1<<r;
	return(rnames[r]);
}

/*
 *	Which registers may hold temporaries.
 *
 *	0 %eax, 1 %edx and 2 %ecx always may.  %ebx, %esi and %edi may hold
 *	temporaries only when a register variable is not already using
 *	them -- setregs() decides that per function, from minrvar, and
 *	narrows this array accordingly.  They are marked here as well so
 *	that allo0() sees the whole span and computes mina/maxa over it.
 *
 *	The prologue pushes %ebx, %esi and %edi unconditionally (see
 *	code.c), so a temporary in them survives a call and is restored
 *	for the caller.
 */
int rstatus[] = {
	SAREG|STAREG, SAREG|STAREG,
	SAREG|STAREG, SAREG|STAREG, SAREG|STAREG, SAREG|STAREG,
	SAREG, SAREG, SAREG, SAREG, SAREG, SAREG,
	SAREG, SAREG, SAREG, SAREG,
	};

tlen(p) NODE *p;
{
	switch(p->in.type) {
		case CHAR:
		case UCHAR:
			return(1);

		case SHORT:
		case USHORT:
			return(SZSHORT/SZCHAR);

		case DOUBLE:
			return(SZDOUBLE/SZCHAR);

		default:
			return(SZINT/SZCHAR);
		}
}

mixtypes(p, q) NODE *p, *q;
{
	register TWORD tp, tq;

	tp = p->in.type;
	tq = q->in.type;

	return( (tp==FLOAT || tp==DOUBLE) !=
		(tq==FLOAT || tq==DOUBLE) );
}

prtype(n) NODE *n;
{
	switch (n->in.type)
		{

		case DOUBLE:
			putchar('l');	/* i386 FPU: 'l' = double */
			return;

		case FLOAT:
			putchar('s');	/* i386 FPU: 's' = float */
			return;

		case LONG:
		case ULONG:
		case INT:
		case UNSIGNED:
			putchar('l');
			return;

		case SHORT:
		case USHORT:
			putchar('w');
			return;

		case CHAR:
		case UCHAR:
			putchar('b');
			return;

		default:
			if ( !ISPTR( n->in.type ) ) cerror("zzzcode- bad type");
			else {
				putchar('l');
				return;
				}
		}
}

zzzcode( p, c ) register NODE *p; {
	register int m;
	int val;
	switch( c ){

	case 'N':  /* logical ops, turned into 0-1 */
		{
		/*
		 *	BOTH stores must name the register the allocator gave
		 *	resc[0].  The `1' used to come from the table's own
		 *	format string, which said `%eax' and nothing else, while
		 *	the `0' below used getlr(p,'1').  The two agreed only when
		 *	the destination HAPPENED to be %eax -- true for the first
		 *	comparison nested in an expression, false for the second.
		 *	The true arm then wrote %eax and left the real
		 *	destination holding whatever was in it before:
		 *
		 *		(i > j) ^ (i > j)
		 *
		 *	put the second comparison's 1 into %eax and its 0 into
		 *	%edx, so "xorl %edx,%eax" computed 5 ^ 1 and printed 4.
		 *	Measured in the generated code.  `&&' and `||' reach here
		 *	as CCODES too, so they had it as well.
		 *
		 *	The register is computed ONCE, so the two stores cannot
		 *	disagree again.
		 */
		register char *r;

		r = rname( getlr( p, '1' )->tn.rval );

		printf( "	movl	$1,%s\n", r );
		cbgen( 0, m=getlab(), 'I' );
		deflab( p->bn.label );
		printf( "	movl	$0,%s\n", r );
		deflab( m );
		return;
		}

	case 'P': {
		/*
		 *	The unsigned remap lives in ccfp() -- see macdefs.h and
		 *	the comment there -- because mip/reader.c emits a branch
		 *	for `x < 0' without ever reaching this walker.
		 */
		cbgen( ccfp( p->in.op, p ), p->bn.label, c );
		return;
		}

	case 'G':	/* lhs op= rhs, where rhs is float or double */
		{
		register NODE *l = p->in.left;
		register NODE *r = p->in.right;
		int lt, rt;

		/*
		 *	C's usual arithmetic conversions may have wrapped the
		 *	right operand in a conversion, and a conversion has no
		 *	address of its own -- that is what made "d += f" stop
		 *	with "illegal address, op 71 type 7".  The value being
		 *	converted is the operand we want.
		 */
		if (r->in.op == SCONV)
			r = r->in.left;
		lt = l->in.type;
		rt = r->in.type;

		if (lt == FLOAT || lt == DOUBLE) {
			/*
			 *	x87 reads the other operand from memory at its
			 *	own width and computes in extended precision,
			 *	so a float right-hand side needs no conversion
			 *	of its own.  This is the same shape as the
			 *	"f += d" template next door, and it replaces a
			 *	sequence that converted through A1 -- a scratch
			 *	the cookies never allocated.
			 */
			/*
			 *	The right operand must be readable as a
			 *	memory operand.  The template's shape is
			 *	SANY, which also admits an indirection whose
			 *	address is still an unfolded tree:
			 *	"sum += *afp[j]" builds
			 *
			 *	    UNARY MUL( PLUS( MINUS(REG,ICON),
			 *	                    LS(OREG,ICON) ) )
			 *
			 *	and adrput() has no case for PLUS -- it
			 *	prints one instruction's operand and cannot
			 *	emit the address arithmetic.  Asking for an
			 *	addressable form makes the allocator load the
			 *	index into a register, which is what lets
			 *	oreg2() fold the address into an OREG.  The
			 *	VAX reaches the same place by a different
			 *	route: its table has no entry for this shape,
			 *	so the rewrite chain runs offstar() first.
			 */
			if (!canaddr(r)) {
				if (r->in.op == UNARY MUL) {
					offstar(r->in.left);
					canon(r);
					if (r->in.op != OREG) {
						offstar(r->in.left);
						canon(r);
					}
					/*
					 *	A parameter of type "float *afp[]" gives
					 *	two levels of indirection and no amount
					 *	of ordering folds it into one operand;
					 *	ask for the value instead, which lands
					 *	in a float frame slot and is what
					 *	adrput() prints for a float REG.
					 */
					if (r->in.op != OREG)
						order(r, SOREG);
				}
				/*
				 *	Anything still without an address has to be
				 *	computed into one, and indirection is not the only
				 *	shape that arrives here.
				 *
				 *	"fracmem += total/CLSIZE/ecmx" -- ps(1)'s pmem()
				 *	-- puts a division chain on the right, and
				 *	adrput() has no case for DIV at all: it prints one
				 *	instruction's operand and cannot evaluate an
				 *	expression.  That was
				 *
				 *	    ps.c, line 1069: compiler error:
				 *	    illegal address, op /(21) type 6
				 *
				 *	INTAREG|INAREG is the request for "work this out
				 *	into a register", and it is what order() does for
				 *	itself when a tree needs one (order.c's setasop).
				 *	For a float or double the register IS a frame
				 *	slot -- fpregaddr() -- so adrput() prints it as
				 *	memory and the x87 reads it directly.  No copy is
				 *	made, which is what makes this different from
				 *	INTEMP: that lands the value in another slot, and
				 *	the store into it has no encoding between two
				 *	frame slots.
				 */
				if (!canaddr(r))
					order(r, INTAREG|INAREG);
			}
			/*
			 *	AN INTEGER RIGHT-HAND SIDE HAS TO BE CONVERTED.
			 *
			 *	"f += i" reaches here with rt an integer type,
			 *	because the SCONV above was stripped.  Stripping
			 *	it is right when the conversion's source is
			 *	already float -- that was the "d += f" fix, and
			 *	the value is float-shaped either way -- but when
			 *	the source is an INTEGER the conversion is the
			 *	whole point, and dropping it left the x87 with a
			 *	general register for an operand:
			 *
			 *		faddl	%eax
			 *
			 *	which has no encoding.  The assembler used to
			 *	accept it and write the register number into the
			 *	ModR/M field, so the machine added a stack slot
			 *	instead of the value -- wrong arithmetic, no
			 *	diagnostic.  The assembler refuses it now, which
			 *	is how this was found (adb's expr.c, line 756).
			 *
			 *	The conversion is the same three instructions the
			 *	"i += f" path uses in the other direction: stage
			 *	the integer in a scratch slot, load it with
			 *	fildl, and store it back as a DOUBLE so the x87
			 *	below can read it as memory.  Slot 2: slot 1 may
			 *	still hold the left operand's staging.
			 */
			if (rt != FLOAT && rt != DOUBLE) {
				/*
				 *	Through %eax, ALWAYS, and that is not
				 *	tidiness: `movl m1,m2' has no i386
				 *	encoding, and the obvious two-armed
				 *	version (register operand straight to
				 *	the slot, memory operand also straight
				 *	to the slot) emits exactly that for the
				 *	memory case.  Narrow types need the
				 *	sign or zero extension first, so they
				 *	share the register route.
				 */
				switch (rt) {
				case CHAR:	putstr("\tmovsbl\t"); break;
				case UCHAR:	putstr("\tmovzbl\t"); break;
				case SHORT:	putstr("\tmovswl\t"); break;
				case USHORT:	putstr("\tmovzwl\t"); break;
				default:	putstr("\tmovl\t"); break;
				}
				adrput(r);
				printf(",%s\n", "%eax");
				printf("\tmovl\t%%eax,%s\n", fpregaddr(2));
				printf("\tfildl\t%s\n", fpregaddr(2));
				printf("\tfstpl\t%s\n", fpregaddr(2));
				printf("\tfld%c\t", lt == FLOAT ? 's' : 'l');
				adrput(l);
				printf("\n\t");
				hopcode('D', p->in.op);
				printf("\t%s", fpregaddr(2));
				printf("\n\tfstp%c\t", lt == FLOAT ? 's' : 'l');
				adrput(l);
				putchar('\n');
				return;
			}
			printf("\tfld%c\t", lt == FLOAT ? 's' : 'l');
			adrput(l);
			printf("\n\t");
			hopcode(rt == FLOAT ? 'F' : 'D', p->in.op);
			putchar('\t');
			adrput(r);
			printf("\n\tfstp%c\t", lt == FLOAT ? 's' : 'l');
			adrput(l);
			putchar('\n');
			return;
		}
		/*
		 *	An integer left-hand side, "i += f".  This used to emit
		 *	the Tahoe mnemonics "cvl"/"cvlf", which this assembler
		 *	does not know, so it never assembled at all.
		 *
		 *	Bring the left side up to the FPU, do the operation at
		 *	the right-hand side's width (x87 computes in extended
		 *	precision either way), then truncate toward zero back
		 *	into the variable -- C requires truncation, and the
		 *	x87 default is round-to-nearest.  The converted value
		 *	stages in slot 1 and the truncated result in slot 0,
		 *	because fildl and fistpl both need memory operands.
		 */
		/*
		 *	An unsigned left-hand side.
		 *
		 *	This used to be a cerror, so "unsigned long ul; float
		 *	fr; ul += fr;" did not compile at all -- and the VAX
		 *	compiler accepts it.  The port's rule is that the i386
		 *	compiler behaves like the VAX one, so the refusal goes.
		 *
		 *	What the VAX does is convert the long with cvtlf,
		 *	which reads its operand as *signed*: a value at or
		 *	above 2**31 converts to a negative float.  fildl has
		 *	exactly the same limitation, so this path does exactly
		 *	what the VAX does, limitation included.  Fixing the
		 *	limitation here would make the two compilers disagree
		 *	about a program, which is the one thing this port must
		 *	not do.
		 */
		switch (lt) {
		case CHAR:	putstr("\tmovsbl\t"); break;
		case UCHAR:	putstr("\tmovzbl\t"); break;
		case SHORT:	putstr("\tmovswl\t"); break;
		case USHORT:	putstr("\tmovzwl\t"); break;
		}
		if (lt == CHAR || lt == UCHAR || lt == SHORT || lt == USHORT) {
			adrput(l);
			printf(",%s\n", "%eax");
			printf("\tmovl\t%%eax,%s\n", fpregaddr(1));
			printf("\tfildl\t%s\n", fpregaddr(1));
		} else {
			printf("\tfildl\t");
			adrput(l);
			putchar('\n');
		}
		/*
		 *	x87 takes no general-register operand.  case 'x' above
		 *	already says so and stages through a scratch slot; this
		 *	site did not, so "i += f" with the right-hand side in a
		 *	register emitted `faddl %eax' -- which this assembler now
		 *	REFUSES (its x87 rule) and which used to assemble to a
		 *	stack-slot ModR/M naming a different value entirely.
		 *
		 *	Slot 2, not slot 1: slot 1 is where the LEFT side was
		 *	staged before the fildl, and reusing it would be safe
		 *	only because fildl has already consumed it.  Slot 2 is
		 *	unambiguously free, and FPREG_MAX is 8.
		 *
		 *	Note the shape: adrput(r) leaves no trailing newline,
		 *	because the fnstcw below opens with one.  Both arms keep
		 *	that.
		 */
		/*
		 *	A COMPUTED RIGHT-HAND SIDE HAS TO BE ORDERED FIRST.
		 *
		 *	adrput() prints ONE operand and has no case for an
		 *	operator node.  The float-left-hand-side arm above
		 *	already asks order() for an addressable form; this arm
		 *	did not, so a right side that is a float expression
		 *	never got past adrput():
		 *
		 *	    indent's parse.c:194  i_l_follow += case_indent + 1
		 *	    "parse.c", line 194: compiler error:
		 *	    illegal address, op +(12) type 6
		 *
		 *	case_indent is a float in indent_globs.h, so `case_indent
		 *	+ 1' is a PLUS of type FLOAT and the parent is
		 *	`int += float'.  INTAREG|INAREG is the request for "work
		 *	this out into a register"; for a float the register is a
		 *	frame slot (fpregaddr), which adrput prints as memory
		 *	and the x87 reads directly.
		 *
		 *	Not yet proven on the target; the pass-B build of
		 *	indent is what will say.
		 */
		if (!canaddr(r))
			order(r, INTAREG|INAREG);
		/*
		 *	A FLOAT "REGISTER" IS A FRAME SLOT, AND adrput PRINTS IT
		 *	AS MEMORY.  So the staging below -- which exists to get a
		 *	general register out of `faddl %eax' -- would emit
		 *
		 *		movl	-64(%ebp),-80(%ebp)
		 *
		 *	which is both operands in memory and has no x86 encoding.
		 *	"both operands are memory" is what the assembler said
		 *	about indent's line once the order() above was added.
		 *
		 *	Only a general-register REG needs the copy; a float or
		 *	double one is already an operand the x87 can read.
		 */
		if (r->in.op == REG && rt != FLOAT && rt != DOUBLE) {
			printf("\tmovl\t");
			adrput(r);
			printf(",%s\n", fpregaddr(2));
			hopcode(rt == FLOAT ? 'F' : 'D', p->in.op);
			printf("\t%s", fpregaddr(2));
		} else {
			hopcode(rt == FLOAT ? 'F' : 'D', p->in.op);
			putchar('\t');
			adrput(r);
		}
		{
			int lab;

			printf("\n\tfnstcw\t%s\n", fpreg_cw());
			printf("\tfldcw\tLLB%d\n", lab = getlab());
			printf("\tfistpl\t%s\n", fpregaddr(0));
			printf("\tfldcw\t%s\n", fpreg_cw());
			printf("\t.data\nLLB%d:\t.word\t0x0f7f\n\t.text\n", lab);
			/*
			 *	i386 has no memory-to-memory mov, and the
			 *	result and the variable are both in memory.
			 *	Via %eax, the same way float -> int does it.
			 */
			printf("\tmovl\t%s,%%eax\n", fpregaddr(0));
			putstr("\tmovl\t%eax,");
			adrput(l);
			putchar('\n');
		}
		return;
		}

	case 'J':	/* unsigned DIV/MOD with constant divisors */
		{
		register int ck = INAREG;
		int label1, label2;

		/* case constant <= 1 is handled by optim() in pass 1 */
		/* case constant < 0x80000000 is handled in table */
		switch( p->in.op ) {
		/* case DIV: handled in optim2() */
		case MOD:
			if( p->in.left->in.op == REG &&
			    p->in.left->tn.rval == resc->tn.rval )
				goto asgmod;
			label1 = getlab();
			expand(p, ck, "movl\tAL,A1\n\tcmpl\tA1,AR\n");
			printf("\tjb\tLLB%d\n", label1);
			expand(p, ck, "\tsubl\tAR,A1\n");
			printf("LLB%d:", label1);
			break;
		case ASG DIV:
			label1 = getlab();
			label2 = getlab();
			expand(p, ck, "cmpl\tAL,AR\n");
			printf("\tjae\tLLB%d\n", label1);
			expand(p, ck, "\tmovl\t$1,AL\n");
			printf("\tjmp\tLLB%d\nLLB%d:\n", label2, label1);
			expand(p, ck, "\tmovl	$0,\tAL\n");
			printf("LLB%d:", label2);
			break;
		case ASG MOD:
		asgmod:
			label1 = getlab();
			expand(p, ck, "cmpl\tAL,AR\n");
			printf("\tjb\tLLB%d\n", label1);
			expand(p, ck, "\tsubl\tAR,AL\n");
			printf("LLB%d:", label1);
			break;
			}
		return;
		}

	case 'B':	/* get oreg value in temp register for shift */
		{
		register NODE *r;
		if (xdebug) eprint(p, 0, &val, &val);
		r = p->in.right;
		/*
		 *	A CONSTANT is not a memory operand, and the widening
		 *	forms cannot take one.
		 *
		 *	The test below asks the operand's *type* whether a
		 *	widening load is needed, and for the constant 32 cast
		 *	to unsigned char the answer is "yes" -- so the template
		 *	emitted
		 *
		 *		movzbl	$32,%eax
		 *
		 *	which is not an instruction.  The assembler encoded it
		 *	as a load from absolute address 0x20, so
		 *
		 *		echo hi there
		 *
		 *	printed "hi" then whatever byte happened to be at
		 *	linear address 32 -- '"', '#' or 0x0b depending on
		 *	what the machine was doing.  A wild read of low memory,
		 *	silent, from a cast of a constant.
		 *
		 *	A constant is already a full word when it reaches here;
		 *	a plain movl is both correct and encodable.
		 */
		if( r->in.op == ICON ||
		    (tlen(r) == SZINT/SZCHAR && r->in.type != FLOAT) )
			putstr("movl");
		else {
			/*
			 *	movs/movz + prtype() + 'l' is the i386 spelling
			 *	of a widening load: movsbl, movswl, movzwl.
			 *	This said "cvt" for the signed case, which is
			 *	the VAX's instruction -- cvtbl, cvtwl -- and
			 *	the assembler rejected it.  The unsigned half
			 *	was already right, because "movz"+w+"l" happens
			 *	to be the correct i386 name as well.
			 */
			putstr(ISUNSIGNED(r->in.type) ? "movz" : "movs");
			prtype(r);
			putchar('l');
			}
		return;
		}

	case 'C':	/* i386: emit call without byte-count suffix */
		{
		printf("call");
		/* don't change to double (here's the only place to catch it) */
		if(p->in.type == FLOAT)
			rtyflg = 1;
		return;
		}

	case 'D':	/* INCR and DECR */
		if (p->in.left->in.type == FLOAT)
			expand(p, INAREG, "movl\tAL,A1");
		else if (p->in.left->in.type == DOUBLE)
			expand(p, INAREG, "ldd\tAL\n\tstd\tA1");
		else
			zzzcode(p->in.left, 'U');
		putstr("\n	");

	case 'E':	/* INCR and DECR, FOREFF */
 		if (p->in.right->in.op == ICON && p->in.right->tn.lval == 1)
			{
			putstr(p->in.op == INCR ? "inc" : "dec");
			prtype(p->in.left);
			putchar('\t');
			adrput(p->in.left);
			return;
			}
		else if (p->in.left->in.type == FLOAT || p->in.left->in.type == DOUBLE) {
			if (c == 'E' || p->in.left->in.type == FLOAT)
				expand(p, INAREG, "ldZL\tAL\n\t");
			if (p->in.op == INCR)
				expand(p, INAREG, "addZL\tAR\n\tstZL\tAL");
			else /* DECR */
				expand(p, INAREG, "subZL\tAR\n\tstZL\tAL");
			return;
			}
		/*
		 *	Tahoe's two-operand add/sub carry a '2' suffix
		 *	("addl2 $1,_x"); i386 does not, and this assembler
		 *	duly reported "addl2 is not followed by a ':' for a
		 *	label definition".  The operand order and the '$' on
		 *	the immediate are already right for AT&T syntax.
		 */
		putstr(p->in.op == INCR ? "add" : "sub");
		prtype(p->in.left);
		putstr("	");
		adrput(p->in.right);
		putchar(',');
		adrput(p->in.left);
		return;

	case 'F':	/* masked constant for fields */
		printf(ACONFMT, (p->in.right->tn.lval&((1<<fldsz)-1))<<fldshf);
		return;

	case 'I':	/* produce value of bitfield assignment */
			/* avoid shifts -- shifts are SLOW on this machine */
			/* XXX this wouldn't be necessary if we were smarter
			       and masked BEFORE shifting XXX */
		{
		register NODE *r = p->in.right;
		register int mask = (1 << fldsz) - 1;

		/*
		 *	The value has to end up masked and in resc.
		 *
		 *	When the source is a constant, one movl does both.
		 *	When it is not, the mask has to be applied *to* resc,
		 *	so the value goes there first.
		 *
		 *	This used to fall through to a shared ",resc" after
		 *	the andl, which produced
		 *
		 *		andl	$15,%eax,%edx
		 *
		 *	-- three operands, which x86 has no encoding for.
		 *	Found compiling netinet/ip_input.c; the assembler
		 *	accepted it and the check in the gate caught the
		 *	instruction rather than a wrong result, which is the
		 *	only reason it was cheap.
		 */
		if (r->in.op == ICON && r->tn.name[0] == '\0') {
			putstr("movl\t");
			printf(ACONFMT, r->tn.lval & mask);
			putchar(',');
			adrput(resc);
			break;
			}
		if (!(resc->in.op == REG && r->in.op == REG &&
		      resc->tn.rval == r->tn.rval)) {
			putstr("movl\t");
			adrput(r);
			putchar(',');
			adrput(resc);
			putchar('\n');
			}
		putstr("andl\t");
		printf(ACONFMT, mask);
		putchar(',');
		adrput(resc);
		break;
		}

	case 'H':	/* opcode for shift */
		if(p->in.op == LS || p->in.op == ASG LS)
			putstr("shll");
		else if(ISUNSIGNED(p->in.left->in.type))
			putstr("shrl");
		else
			putstr("sarl");
		return;

	case 'k':	/* shift by a count, i386 style */
		{
		/*
		 *	i386 shifts take at most two operands and the count
		 *	must be an immediate or %cl -- there is no three-operand
		 *	form, and the destination is the second operand.
		 */
		register NODE *cnt = getlr(p, 'R');
		register NODE *src = getlr(p, 'L');
		register NODE *dst;
		int isasg = (p->in.op == ASG LS || p->in.op == ASG RS);
		int cntimm, needmove, ecxclash;

		dst = isasg ? src : resc;

		/*
		 *	A narrow destination has to be widened, shifted in a
		 *	register, and stored back at its own width -- shifting
		 *	the word in place would take the neighbouring bytes
		 *	with it.  This is the same shape as the VAX's
		 *	cvtbl / ashl / cvtlb for "char <<= 1".
		 */
		{
		int lt = p->in.left->in.type;

		if (isasg && (lt == CHAR || lt == UCHAR
			      || lt == SHORT || lt == USHORT)) {
			int isbyte = (lt == CHAR || lt == UCHAR);

			switch (lt) {
			case CHAR:	putstr("\tmovsbl\t"); break;
			case UCHAR:	putstr("\tmovzbl\t"); break;
			case SHORT:	putstr("\tmovswl\t"); break;
			default:	putstr("\tmovzwl\t"); break;
			}
			adrput(src);
			putstr(",%eax\n");

			{
			char *mne;

			if (p->in.op == ASG LS)
				mne = "shll";
			else if (lt == UCHAR || lt == USHORT)
				mne = "shrl";
			else
				mne = "sarl";

			if (cnt->in.op == ICON && cnt->in.name[0] == '\0') {
				printf("\t%s\t$", mne);
				printf(CONFMT, cnt->tn.lval);
				putstr(",%eax\n");
			} else {
				putstr("\tmovl\t");
				adrput(cnt);
				printf(",%s\n\t%s\t%%cl,%%eax\n", "%ecx", mne);
			}
			}

			putstr("\tmov");
			putchar(isbyte ? 'b' : 'w');
			putchar('\t');
			putstr(isbyte ? "%al," : "%ax,");
			adrput(src);
			putchar('\n');
			return;
		}
		}

		/*
		 *	A variable count has to reach %cl, and i386 takes it
		 *	nowhere else.  It is loaded HERE, before the value is
		 *	moved into its destination, because the destination
		 *	may be the very register the count's address uses:
		 *
		 *		return b << fs->fsbtodb;
		 *
		 *	compiled to
		 *
		 *		movl	8(%ebp),%eax	; fs
		 *		movl	12(%ebp),%eax	; b, over the base
		 *		movl	4(%eax),%ecx	; fsbtodb from b
		 *		shll	%cl,%eax
		 *
		 *	so the count was read from inside the value being
		 *	shifted, and fsbtodb() in the kernel returned 243 <<
		 *	16 instead of 243 << 1.  Reading the count first puts
		 *	it where nothing can move it.
		 */
		cntimm = (cnt->in.op == ICON && cnt->in.name[0] == '\0');
		needmove = !isasg && !(src->in.op == REG && dst->in.op == REG
		                && src->tn.rval == dst->tn.rval);
		/*
		 *	%ecx cannot hold both the value and the count, so when
		 *	the allocator picks it for the result the shift is done
		 *	on the stack instead, where an x86 shift can act
		 *	directly and only %ecx is touched:
		 *
		 *		pushl	src	; the value
		 *		movl	cnt,%ecx	; the count, now %cl
		 *		shll	%cl,(%esp)
		 *		popl	%ecx	; the result
		 *
		 *	The value is pushed first: its address may use %ecx,
		 *	which the next line overwrites.
		 *
		 *	Without this, "1 << ((L + j) % 8)" -- where %ecx held
		 *	both -- generated
		 *
		 *		movl	%ecx,%ecx	; the count, a no-op
		 *		movl	$1,%ecx		; written over the count
		 *		shll	%cl,%ecx	; 1 << (1 & 31) == 2
		 *
		 *	so every such shift was by one.  In blkfree() that
		 *	turned "is this fragment free" into a test of the
		 *	wrong bit, and the file system panicked on a block it
		 *	had just allocated, which is how this was found.
		 */
		/*
		 *	The condition does not mention needmove: the value is
		 *	destroyed whenever %ecx is the destination, whether it
		 *	gets there by the move below or was already there.  For
		 *	"x <<= n" the value is in the destination to begin
		 *	with, and loading the count over it is the same
		 *	mistake.  (A narrow destination has already been
		 *	widened into %eax above, so it cannot be %ecx.)
		 */
		/*
		 *	AND IT IS A CLASH WHEN THE *SOURCE* HOLDS %ecx, not
		 *	only when the destination does.
		 *
		 *	The check above guards the destination because that is
		 *	where the VAX-era bug showed.  The path below loads the
		 *	COUNT into %ecx first and then moves the source into the
		 *	destination -- so if the allocator already put the
		 *	source in %ecx, the count is written over the value
		 *	being shifted.
		 *
		 *	Measured in libm's scalb(), where the source is the
		 *	static `mexp' and the count is the static `gap':
		 *
		 *		cmpl	k, (mexp >> gap)
		 *
		 *	produced
		 *
		 *		movswl	_gap,%edx	; the count
		 *		movzwl	_mexp,%ecx	; the value, in %ecx
		 *		movl	%edx,%ecx	; count over the VALUE
		 *		movl	%ecx,%edx	; "value" is now the count
		 *		shrl	%cl,%edx	; 4 >> 4 = 0
		 *
		 *	so `mexp >> gap' evaluated to 0 instead of 0x7ff.  scalb
		 *	then compared every exponent against 0, took its OVERFLOW
		 *	branch every time, and returned `novf + novf' -- which the
		 *	guest's probe measured as 3.402823669e+38 for
		 *	scalb(1,0), sqrt(25) and exp(0) alike.  That is FCVS
		 *	fm020 562-563 and fm099 939-948.
		 *
		 *	The push/movl/shl/pop path below is already correct for
		 *	this: it pushes the value before %ecx is touched.
		 */
		ecxclash = !cntimm &&
		    ((dst->in.op == REG && dst->tn.rval == 2) ||
		     (src->in.op == REG && src->tn.rval == 2));

		if (ecxclash) {
			char *mne3;

			if (p->in.op == LS || p->in.op == ASG LS)
				mne3 = "shll";
			else if (ISUNSIGNED(p->in.left->in.type))
				mne3 = "shrl";
			else
				mne3 = "sarl";

			putstr("\tpushl\t");
			adrput(src);
			putchar('\n');
			putstr("\tmovl\t");
			adrput(cnt);
			printf(",%s\n", "%ecx");
			printf("\t%s\t%%cl,(%%esp)\n", mne3);
			/*
			 *	POP INTO THE DESTINATION, not into %ecx.
			 *
			 *	This path was written for the case where the
			 *	DESTINATION is %ecx, so popping back into %ecx
			 *	returned the result to the right place.  When the
			 *	SOURCE is %ecx instead -- the case the guard above
			 *	now also catches -- the destination is some other
			 *	register, and `popl %ecx' left the shifted value in
			 *	the wrong one.
			 *
			 *	Measured in libm's scalb: `mexp >> gap' with src in
			 *	%ecx and dst %edx emitted
			 *
			 *		pushl	%ecx / movl %edx,%ecx
			 *		shrl	%cl,(%esp)
			 *		popl	%ecx		; result to %ecx
			 *		cmpl	%edx,%eax	; but compares %edx!
			 *
			 *	so the shift result was discarded and %edx still
			 *	held the COUNT.  `k < (mexp>>gap)' became `k < 4',
			 *	which is false for a normal exponent, and scalb
			 *	took its overflow branch -- 3.402823669e+38 -- for
			 *	every input.  That is fm020 562-563 and fm099
			 *	939-948, and it survived the first version of this
			 *	guard because that version only pushed.
			 */
			putstr("\tpopl\t");
			adrput(dst);
			putchar('\n');
			return;
		}

		if (!cntimm) {
			putstr("\tmovl\t");
			adrput(cnt);
			printf(",%s\n", "%ecx");
		}

		/*
		 *	A plain shift produces a value in a register, so the
		 *	operand has to be there first.
		 */
		if (needmove) {
			putstr("\tmovl\t");
			adrput(src);
			putchar(',');
			adrput(dst);
			putchar('\n');
		}

		/*
		 *	The mnemonic is emitted once, in the branch that needs
		 *	it.  It used to be emitted before the branch as well,
		 *	so a variable count produced a bare "shll" line
		 *	followed by the real instruction -- two instructions
		 *	where the assembler expected one, and "expression
		 *	expected" at assembly time.
		 */
		{
		char *mne;

		if (p->in.op == LS || p->in.op == ASG LS)
			mne = "shll";
		else if (ISUNSIGNED(p->in.left->in.type))
			mne = "shrl";
		else
			mne = "sarl";

		if (cnt->in.op == ICON && cnt->in.name[0] == '\0') {
			printf("\t%s\t$", mne);
			printf(CONFMT, cnt->tn.lval);
			putchar(',');
		} else {
			/*
			 *	The count is already in %ecx -- see above,
			 *	where it is loaded before the value moves.
			 */
			printf("\t%s\t%%cl,", mne);
		}
		adrput(dst);
		putchar('\n');
		return;
		}
		}

	case 'L':	/* type of left operand */
	case 'R':	/* type of right operand */
		{
		register NODE *n;
		extern int xdebug;

		n = getlr ( p, c);
		if (xdebug) printf("->%d<-", n->in.type);

		prtype(n);
		return;
		}

	case 'M': {  /* initiate idiv for mod and unsigned div */
		putstr("movl	$0,\t");
		adrput(resc);
		putstr("\n\tmovl\t");
		adrput(p->in.left);
		putchar(',');
		upput(resc, SZLONG);
		printf("\n\tjge\tLLB%d\n\tnegl\t", m = getlab());
		adrput(resc);
		putchar('\n');
		deflab(m);
		return;
	}

	case 'T': {	/* rounded structure length for arguments */
		int size = p->stn.stsize;
		SETOFF( size, 4);
		printf("	subl	$%d,\%%esp", size);
		return;
	}

	case 'S':  /* structure assignment */
		stasg(p);
		break;

#ifdef I_don_t_understand_this
	case 'X':	/* multiplication for short and char */
		if (ISUNSIGNED(p->in.left->in.type)) 
			printf("\tmovz");
		else
			printf("\tcvt");
		zzzcode(p, 'L');
		printf("l\t");
		adrput(p->in.left);
		printf(",");
		adrput(&resc[0]);
		printf("\n");
		if (ISUNSIGNED(p->in.right->in.type)) 
			printf("\tmovz");
		else
			printf("\tcvt");
		zzzcode(p, 'R');
		printf("l\t");
		adrput(p->in.right);
		printf(",");
		adrput(&resc[1]);
		printf("\n");
		return;
#endif

	case 'U':		/* SCONV */
	case 'V':		/* SCONV with FORCC */
		sconv(p, c == 'V');
		break;

	case 'W': {		/* SCONV or ASSIGN float/double => unsigned */
		NODE *src = p->in.op == SCONV ? p->in.left : p->in.right;

		putstr("fld");
		prtype(src);
		putchar('\t');
		adrput(src);
		putstr("\n\t");
		float_to_unsigned(p);
		break;
	}

	case 'Y':		/* SCONV or ASSIGN unsigned => float/double */
		unsigned_to_float(p);	/* leaves the value in st(0) */
		putstr("\n\tfstp");
		prtype(p);
		putchar('\t');
		if (p->in.op == SCONV)
			adrput(resc);
		else
			adrput(p->in.left);
		rtyflg = 1;
		break;

#ifdef I_don_t_understand_this
	case 'Z':
		p = p->in.right;
		switch (p->in.type) {
		case SHORT: {
			short w = p->tn.lval;
			p->tn.lval = w;
			break;
		}
		case CHAR: {
			char c = p->tn.lval;
			p->tn.lval = c;
			break;
		}
		}
		printf("$%d", p->tn.lval);
		break;
#endif

	case 'p':  /* integer multiply */
		{
		/*
		 *	i386 imull takes a register or memory source and a
		 *	register destination; there is no three-operand form.
		 *	The left side is already a register (the templates
		 *	require SAREG), so multiply in place and move the
		 *	product to wherever it belongs.
		 */
		register NODE *l = getlr(p, 'L');
		register NODE *r = getlr(p, 'R');
		register NODE *dst = (p->in.op == ASG MUL) ? l : resc;

		/*
		 *	Multiply into the register the allocator chose for the
		 *	result, not into %eax.
		 *
		 *	This used %eax as a fixed workspace and then moved the
		 *	product to its destination, which is fine only when the
		 *	destination is %eax.  When it is not, %eax has just
		 *	been destroyed -- and %eax may be holding the other
		 *	half of an enclosing expression.  "a + b*10 + c*100"
		 *	came out as "a + b*10" in %eax, then "c*100" in %eax
		 *	over it, then the sum of the wrong pair.  The VAX
		 *	compiler puts the second product in r1 because its
		 *	three-operand mull3 allows it; here the equivalent is
		 *	to aim the two-operand imull at the result register.
		 */
		/*
		 *	A memory destination has no "imul r/m, mem" form, and
		 *	"movl l,l" -- copying the destination to itself to
		 *	"bring it into a register" -- was what this used to
		 *	emit for "c *= b" with c in the data segment:
		 *
		 *		movl	_c,_c
		 *		imull	_b,_c
		 *
		 *	The first is a no-op memory-to-memory move and the
		 *	second has no encoding at all.  A real register is
		 *	needed: load, multiply, store back.
		 */
		if (p->in.op == ASG MUL &&
		    (dst->in.op == OREG || dst->in.op == NAME)) {
			register char *tmp;

			tmp = spare(r, l);
			putstr("\tmovl\t");
			adrput(l);
			putchar(',');
			putstr(tmp);
			putchar('\n');
			putstr("\timull\t");
			adrput(r);
			putchar(',');
			putstr(tmp);
			putchar('\n');
			putstr("\tmovl\t");
			putstr(tmp);
			putchar(',');
			adrput(dst);
			putchar('\n');
			return;
		}
		/*
		 *	When the right operand is reached through memory, load
		 *	it the other way round.
		 *
		 *	"movl l,dst" then "imull r,dst" is the natural order and
		 *	is wrong when r's address is computed into a register and
		 *	that register is dst: the first instruction overwrites
		 *	the base the second one needs, and the operand reads
		 *	address base+offset rather than the field.
		 *
		 *	That is not a rare corner.  fsck's cgstart() is
		 *
		 *		fs->fs_cgoffset * (c & ~fs->fs_cgmask)
		 *
		 *	with the left side in a register and the right side in
		 *	memory, and ccom emitted
		 *
		 *		movl	_sblock,%eax
		 *		movl	%edx,%eax
		 *		imull	24(%eax),%eax
		 *
		 *	which faults at address 24 on the first call, because
		 *	%eax was the pointer and is now the value 0.  fsck died
		 *	in pass 1 with a segmentation fault that no line of
		 *	fsck's source explains.
		 *
		 *	Multiplication commutes, so the fix is to say it in the
		 *	other order: the memory operand is loaded first, while
		 *	its base is still there, and the register operand -- the
		 *	left one, which the templates guarantee is in a register
		 *	-- multiplies it.  Reading r before writing dst is safe
		 *	even when they name the same register, because the load
		 *	is part of the same instruction.
		 */
		/*
		 *	And when the product's register is already the left
		 *	operand's, the move is a no-op that must not be
		 *	emitted: "movl %eax,%eax" is harmless, but the swapped
		 *	form below would load the memory operand *into* %eax
		 *	and destroy the very value it is multiplying.  The
		 *	product is already where it belongs, so one instruction
		 *	is the whole expression.
		 */
		if (l->in.op == REG && dst->in.op == REG &&
		    l->tn.rval == dst->tn.rval) {
			putstr("\timull\t"); adrput(r); putchar(',');
			adrput(dst); putchar('\n');
			return;
		}
		if (r->in.op == OREG && l->in.op == REG) {
			putstr("\tmovl\t"); adrput(r); putchar(',');
			adrput(dst); putchar('\n');
			putstr("\timull\t"); adrput(l); putchar(',');
			adrput(dst); putchar('\n');
			return;
		}
		putstr("\tmovl\t"); adrput(l); putchar(',');
		adrput(dst); putchar('\n');
		putstr("\timull\t"); adrput(r); putchar(',');
		adrput(dst); putchar('\n');
		return;
		}

	case 'q':  /* integer divide and remainder */
		{
		/*
		 *	i386 divides EDX:EAX by its operand, leaving the
		 *	quotient in EAX and the remainder in EDX.  Divisor
		 *	goes on the stack first: it may live in EAX or EDX,
		 *	which the dividend is about to overwrite.
		 *
		 *	EDX:EAX is not negotiable -- idivl divides that pair
		 *	and nothing else -- so this template clobbers two
		 *	registers the allocator may have assigned to other
		 *	nodes.  On the VAX the same expansion names *this*
		 *	node's A register and a second named register for the
		 *	odd partner (movl AL,A1; clrl U1; ediv AR,A1,A1,U1),
		 *	and ediv can use any pair, so two live divisions
		 *	simply get two pairs.  Here they cannot.
		 *
		 *	Without the saves below, "a/4 - a/100 + a/400" was
		 *	compiled as: a/4 into %eax, then the next division
		 *	loading its dividend into %eax and destroying it, so
		 *	the subtraction cancelled and the answer was 8
		 *	instead of 482.  A silently wrong number.
		 *
		 *	So save both registers, divide, put the result where
		 *	the node wanted it, and restore whichever of the pair
		 *	the result did not overwrite.  A saved value is dead
		 *	exactly when the destination is that register, which
		 *	is what the three cases below encode.
		 */
		register NODE *l = getlr(p, 'L');
		register NODE *r = getlr(p, 'R');
		register NODE *dst;
		int uns, ismod, dstreg;

		uns = ISUNSIGNED(l->in.type) || ISUNSIGNED(r->in.type);
		ismod = (p->in.op == MOD || p->in.op == ASG MOD);
		/*
		 *	ASG DIV/MOD rewrite the left operand to the result
		 *	register (RLEFT), so the destination is l there and
		 *	resc everywhere else.
		 */
		dst = (p->in.op == ASG DIV || p->in.op == ASG MOD) ? l : resc;
		dstreg = (dst->in.op == REG) ? dst->tn.rval : -1;

		putstr("\tpushl\t"); adrput(r); putchar('\n');
		putstr("\tpushl\t%eax\n\tpushl\t%edx\n");
		putstr("\tmovl\t"); adrput(l); putstr(",%eax\n");
		putstr(uns ? "\txorl\t%edx,%edx\n" : "\tcltd\n");
		putstr(uns ? "\tdivl\t8(%esp)\n" : "\tidivl\t8(%esp)\n");

		if (ismod) {
			/*
			 *	The remainder is in %edx.
			 */
			if (dstreg == 1) {
				/*
				 *	The remainder is already in the
				 *	destination, so the saved %edx is
				 *	dead -- but the saved %eax may be
				 *	live and must go back.  Discarding
				 *	both saves lost it: itod() in
				 *	sys/h/fs.h divides by fs_ipg twice
				 *	in one expression and came out 0
				 *	where cgimin() answered 32.
				 */
				putstr("\taddl\t$4,%esp\n");
				putstr("\tpopl\t%eax\n");
				putstr("\taddl\t$4,%esp\n");
			} else if (dstreg == 0) {
				putstr("\tmovl\t%edx,%eax\n");
				putstr("\tpopl\t%edx\n");
				putstr("\taddl\t$8,%esp\n");
			} else {
				putstr("\tmovl\t%edx,"); adrput(dst);
				putchar('\n');
				putstr("\tpopl\t%edx\n\tpopl\t%eax\n");
				putstr("\taddl\t$4,%esp\n");
			}
		} else {
			/*
			 *	The quotient is in %eax.
			 */
			if (dstreg == 0) {
				/*
				 *	The quotient is already in the
				 *	destination, so the saved %eax is
				 *	dead -- but the saved %edx may be
				 *	live and must go back.  Discarding
				 *	both saves lost it.
				 */
				putstr("\tpopl\t%edx\n");
				putstr("\taddl\t$8,%esp\n");
			} else if (dstreg == 1) {
				putstr("\tmovl\t%eax,%edx\n");
				putstr("\taddl\t$4,%esp\n");
				putstr("\tpopl\t%eax\n");
				putstr("\taddl\t$4,%esp\n");
			} else {
				putstr("\tmovl\t%eax,"); adrput(dst);
				putchar('\n');
				putstr("\tpopl\t%edx\n\tpopl\t%eax\n");
				putstr("\taddl\t$4,%esp\n");
			}
		}

		/*
		 *	The quotient or remainder is now in its destination, and
		 *	the code that consumes an expression's value as a
		 *	condition branches on the flags rather than emitting a
		 *	compare of its own.  That contract holds for every other
		 *	operator because its last instruction sets the flags from
		 *	the result -- but IDIV does not: Intel leaves CF, OF, SF,
		 *	ZF, AF and PF *undefined* after DIV/IDIV, so whatever the
		 *	stack cleanup above left in them is all there is.
		 *
		 *	Measured, and the reason this line exists: `for (m=2*j-1;
		 *	m/=2; )' in the shell's gsort() ran its body with m == 0,
		 *	because the `addl $4,%esp' that discards the divisor set
		 *	ZF=0 and the loop's `je' therefore never fired.  The body
		 *	then did `i -= m' with m == 0 and never terminated --
		 *	which is why `echo *' hung the shell while `echo x y' did
		 *	not: only a glob produces a list long enough to sort.
		 *
		 *	So the flags are established explicitly instead of being
		 *	inherited.  One compare on a path that just divided is
		 *	cheap next to a compiler whose conditions mean nothing.
		 */
		putstr("\tcmpl\t$0,"); adrput(dst); putchar('\n');
		return;
		}
	case 'y':  /* float/double -> int */
		{
		/*	The result needs a memory operand, so it lands in
		 *	the scratch slot and is moved to wherever the
		 *	assignment or the caller wants it.
		 */
		/*
		 *	For an assignment the result goes to the left side;
		 *	for a bare conversion the tree is unary and the result
		 *	goes to the scratch register.
		 */
		register NODE *dst = (p->in.op == ASSIGN) ? getlr(p, 'L') : resc;
		register NODE *src = (p->in.op == ASSIGN) ? getlr(p, 'R') : getlr(p, 'L');
		char c = (src->in.type == FLOAT) ? 's' : 'l';
		int l;

		/*
		 *	fistpl obeys the rounding mode in the control word,
		 *	and the default is round-to-nearest, so 1.5 would
		 *	convert to 2.  C requires truncation toward zero:
		 *	save the control word, select truncation, convert,
		 *	and put the caller's mode back.
		 */
		printf("\tfnstcw\t%s\n", fpreg_cw());
		printf("\tfldcw\tLLB%d\n", l = getlab());
		printf("\tfld%c\t", c);
		adrput(src);
		printf("\n\tfistpl\t%s\n", fpregaddr(0));
		printf("\tfldcw\t%s\n", fpreg_cw());
		printf("\t.data\nLLB%d:\t.word\t0x0f7f\n\t.text\n", l);
		putstr("\tmovl\t");
		printf("%s,", fpregaddr(0));
		adrput(dst);
		putchar('\n');
		return;
		}

	case 'v':  /* convert between float and double */
		{
		/*
		 *	The destination is a scratch register whose type the
		 *	allocator does not keep up to date, so adrput() would
		 *	print a general register and the x87 store would go to
		 *	address 0.  Write to the fixed slot that the consumer
		 *	will read instead.
		 */
		register NODE *src = getlr(p, 'L');
		char sc = (src->in.type == FLOAT) ? 's' : 'l';
		char dc = (p->in.type == FLOAT) ? 's' : 'l';

		printf("\tfld%c\t", sc);
		adrput(src);
		printf("\n\tfstp%c\t%s\n", dc,
			fpregaddr(getlr(p, '1')->tn.rval));
		return;
		}

	case 'z':  /* multiply by zero, in floating point */
		{
		register NODE *r = getlr(p, 'R');
		register NODE *l = getlr(p, 'L');
		char c = (p->in.type == FLOAT) ? 's' : 'l';
		char oc = (p->in.op == MUL || p->in.op == ASG MUL) ? 'm'
		        : (p->in.op == DIV || p->in.op == ASG DIV) ? 'd' : 'a';

		(void) l;
		putstr("\tfldz\n\tf");
		printf("%c%c\t", oc, c);
		adrput(r);
		printf("\n\tfstp%c\t%s\n", c,
			fpregaddr(getlr(p, '1')->tn.rval));
		return;
		}

	case 'x':  /* integer -> float/double */
		{
		register NODE *dst = (p->in.op == ASSIGN) ? getlr(p, 'L') : resc;
		register NODE *src = (p->in.op == ASSIGN) ? getlr(p, 'R') : getlr(p, 'L');
		char c = (dst->in.type == FLOAT) ? 's' : 'l';
		int st = src->in.type;

		/*
		 *	fildl needs a memory operand: x87 cannot load from a
		 *	general register, and "fildl %eax" assembles to a
		 *	register-form ModR/M that means something else
		 *	entirely -- it quietly loads garbage rather than
		 *	failing.  The front end may hand us either a narrow
		 *	type to widen or an operand it has already put in a
		 *	register, so stage through a scratch slot whenever the
		 *	source is not something we can name as memory.
		 */
		if (src->in.op == REG
		    || st == CHAR || st == UCHAR || st == SHORT || st == USHORT) {
			switch (st) {
			case CHAR:	putstr("\tmovsbl\t"); break;
			case UCHAR:	putstr("\tmovzbl\t"); break;
			case SHORT:	putstr("\tmovswl\t"); break;
			case USHORT:	putstr("\tmovzwl\t"); break;
			case INT:
			case UNSIGNED:
			case LONG:
			case ULONG:	putstr("\tmovl\t"); break;
			}
			adrput(src);
			printf(",%%eax\n\tmovl\t%%eax,%s\n", fpregaddr(1));
			printf("\tfildl\t%s\n", fpregaddr(1));
		} else {
			putstr("\tfildl\t");
			adrput(src);
			putchar('\n');
		}
		printf("\tfstp%c\t", c);
		adrput(dst);
		putchar('\n');
		return;
		}

	case 'n':  /* negate a float or double */
		{
		register NODE *l = getlr(p, 'L');
		char c = (l->in.type == FLOAT) ? 's' : 'l';

		printf("\tfld%c\t", c);
		adrput(l);
		printf("\n\tfchs\n\tfstp%c\t%s\n", c,
			fpregaddr(getlr(p, '1')->tn.rval));
		return;
		}

	case 'Q':  /* push a char/short argument, widened to a long */
		{
		/* i386 has no pushb or pushw.  Widen in %eax first: the
		   argument list is being built for an imminent call, and
		   %eax is scratch across it.  Sign matters -- a negative
		   char argument must stay negative in the callee. */
		register NODE *r = getlr(p, 'R');

		/*
		 *	A CONSTANT is widened at compile time and pushed as an
		 *	immediate.
		 *
		 *	There is no "movzbl $32,%eax": the widening forms read a
		 *	register or a memory operand, and adrput() renders a
		 *	constant as "$32" -- an immediate in the one place the
		 *	instruction cannot take one.  The assembler encoded it as
		 *	a read of absolute address 0x20, so
		 *
		 *		return g((unsigned char)' ');
		 *		putchar(' ')
		 *
		 *	passed whichever byte happened to be at linear address
		 *	32 -- which is why `echo hi there' printed `hi"there',
		 *	and why the same program printed '"', '#' and 0x0b on
		 *	different runs.  A silent wild read of low memory.
		 *
		 *	Widening a constant is arithmetic, not a load.  CONFMT is
		 *	the constant format this compiler uses everywhere else;
		 *	"%ld" is not, and a printf whose "%ld" and `long' disagree
		 *	would print a plausible wrong number.
		 */
		if (r->in.op == ICON && r->in.name[0] == '\0') {
			register long v = r->tn.lval;
			register int n = tlen(r);

			if (n < SZINT/SZCHAR) {
				switch (n) {
				case 1:
					v = ISUNSIGNED(r->in.type) ?
					    (long)(unsigned char) v :
					    (long)(char) v;
					break;
				case 2:
					v = ISUNSIGNED(r->in.type) ?
					    (long)(unsigned short) v :
					    (long)(short) v;
					break;
				}
			}
			/*
			 *	The '$' is not decoration.  CONFMT is the
			 *	constant *value* format -- adrput() adds the
			 *	'$' itself -- so writing
			 *
			 *		pushl	1
			 *
			 *	pushes the word at absolute address 1
			 *	instead of the value 1.  That is the same
			 *	class of fault this whole case exists to
			 *	fix, made again one line later: an
			 *	immediate emitted as an address.
			 */
			printf("\tpushl\t$");
			printf(CONFMT, v);
			putchar('\n');
			return;
		}

		putstr(ISUNSIGNED(r->in.type) ? "\tmovz" : "\tmovs");
		prtype(r);
		putstr("l\t");
		adrput(r);
		putstr(",%eax\n\tpushl\t%eax\n");
		return;
		}

	case 'K':  /* i386: caller clean up stack after call */
		{
		extern int gc_numbytes;
		/*
		 *	A float or double comes back in st(0) under the i386
		 *	System V ABI.  Everything downstream of a call reads
		 *	its result as a memory operand -- adrput() on a
		 *	float-typed node yields a frame slot -- so deposit
		 *	st(0) in the slot this node's result register names
		 *	and let the rest of the expression carry on.
		 *
		 *	That register is resc[0], not p->tn.rval.  After a
		 *	call with arguments p does not carry the result
		 *	register and the value reaching fpregaddr() is
		 *	garbage -- "float register 306528 out of range" on
		 *	'return f(d)'.  resc[0] is what the CALL templates
		 *	allocate as RESC1, and what the caller of this
		 *	expression will read.
		 */
		if (p->in.type == FLOAT || p->in.type == DOUBLE)
			printf("\tfstp%c\t%s\n",
				p->in.type == FLOAT ? 's' : 'l',
				fpregaddr(getlr(p, '1')->tn.rval));
		if (gc_numbytes > 0)
			printf("\taddl\t$%d,%%esp\t# gc=%d\n", gc_numbytes, gc_numbytes);
		break;
		}

	default:
		cerror( "illegal zzzcode" );
	}
}

#define	MOVB(dst, src, off) { \
	putstr("\tmovb\t"); upput(src, off); putchar(','); \
	upput(dst, off); putchar('\n'); \
}
#define	MOVW(dst, src, off) { \
	putstr("\tmovzwl\t"); upput(src, off); putchar(','); \
	upput(dst, off); putchar('\n'); \
}
#define	MOVL(dst, src, off) { \
	putstr("\tmovl\t"); upput(src, off); putchar(','); \
	upput(dst, off); putchar('\n'); \
}
/*
 * Generate code for a structure assignment.
 */
stasg(p)
	register NODE *p;
{
	register NODE *l, *r;
	register int size;

	switch (p->in.op) {
	case STASG:			/* regular assignment */
		l = p->in.left;
		r = p->in.right;
		break;
	case STARG:			/* place arg on the stack */
		l = getlr(p, '3');
		r = p->in.left;
		break;
	default:
		/*
		 *	Not a structure operation.  table.c's ASG OPANY
		 *	catch-all covers ordinary assignments as well, and
		 *	those want a plain two-operand instruction:
		 *	"addl AR,AL" and the like.
		 */
		{
			register NODE *l, *r;
			register char *tmp;

			l = getlr(p, 'L');
			r = getlr(p, 'R');

			/*
			 *	But not when the value is in a register the
			 *	destination's own address uses.  "lp_capture
			 *	[lp_caplen++] = c" put the base in %eax and the
			 *	value in %eax, and the store went to base=c:
			 *
			 *		movl	_lp_capture,%eax
			 *		movl	12(%ebp),%eax
			 *		movl	%eax,b^(%eax)[%edx]
			 *
			 *	The destination address has to survive the
			 *	store, so the value moves aside first.
			 */
			/*
			 *	i386 arithmetic is register-or-memory to
			 *	register, never memory to memory.  "cl *= cr"
			 *	with both in the frame came out as
			 *
			 *		mull	-18(%ebp),-17(%ebp)
			 *
			 *	which the assembler rejects outright -- and
			 *	would be wrong at the wrong width even if it
			 *	assembled.  Bring the source into a register
			 *	first.
			 *
			 *	This is the same fault as the memory-to-memory
			 *	move, on an arithmetic op rather than a move;
			 *	the move was fixed and this was not, because
			 *	the fix tested "the source is a REG" and here
			 *	it is an OREG.
			 */
			if ((l->in.op == OREG || l->in.op == NAME) &&
			    (r->in.op == OREG || l->in.op == NAME)) {
				tmp = spare(r, l);
				/*
				 *	Multiply is the exception: "mull"
				 *	is the one-operand form, and its
				 *	two-operand spelling is imull with a
				 *	register destination.  Loading the
				 *	*source* into a register and then
				 *	multiplying into memory -- which is
				 *	what the code below did -- has no
				 *	encoding.
				 *
				 *	So: load the destination, multiply
				 *	by the source (a memory source is
				 *	fine), store back.
				 */
				/*
				 *	Divide and remainder are the same
				 *	problem and a different shape: idivl
				 *	takes EDX:EAX and one operand, so
				 *	the destination has to be the
				 *	dividend, not somewhere to multiply
				 *	into.  This is what the 'q' handler
				 *	emits for a register destination and
				 *	it is right for memory too -- the
				 *	divisor goes on the stack because it
				 *	may live in EAX or EDX, which the
				 *	dividend is about to overwrite.
				 */
				if (p->in.op == ASG DIV || p->in.op == ASG MOD) {
					register int uns;

					uns = ISUNSIGNED(l->in.type) ||
					    ISUNSIGNED(r->in.type);
					putstr("pushl\t");
					adrput(r);
					putchar('\n');
					putstr("movl\t");
					adrput(l);
					putstr(",%eax\n");
					putstr(uns ? "xorl\t%edx,%edx\n" :
						    "	cltd\n");
					putstr(uns ? "divl\t(%esp)\n" :
						    "	idivl\t(%esp)\n");
					putstr("addl\t$4,%esp\n");
					putstr("movl\t");
					putstr(p->in.op == ASG MOD ? "%edx" : "%eax");
					putchar(',');
					adrput(l);
					putchar('\n');
					return;
				}
				if (p->in.op == ASG MUL) {
					putstr("movl\t");
					adrput(l);
					putchar(',');
					putstr(tmp);
					putchar('\n');
					putstr("imull\t");
					adrput(r);
					putchar(',');
					putstr(tmp);
					putchar('\n');
					putstr("movl\t");
					putstr(tmp);
					putchar(',');
					adrput(l);
					putchar('\n');
					return;
				}
				/*
				 *	The width comes from the destination.
				 *	This was "movl" and hopcode('L') whatever
				 *	the operands were, so "q |= c" on two
				 *	chars staged four bytes and OR'd four
				 *	bytes, taking the neighbouring automatic
				 *	with it.  The staging register is named
				 *	at the same width; "%ecx" has no byte
				 *	form and the assembler would refuse it.
				 */
				{
					register int dn = tlen(l);

					tmp = spare_at(r, l, dn);
					putstr("mov");
					putchar(dn == 1 ? 'b' : 'l');
					putchar('\t');
					adrput(r);
					putchar(',');
					putstr(widenick(tmp, dn));
					putchar('\n');
					hopcode(dn == 1 ? 'B' : 'L', p->in.op);
					putchar('\t');
					putstr(widenick(tmp, dn));
					putchar(',');
					adrput(l);
					putchar('\n');
				}
				return;
			}
			if (r->in.op == REG && l->in.op == OREG &&
			    (regsused(r) & regsused(l))) {
				tmp = spare(r, l);
				printf("mov\t");
				adrput(r);
				printf(",%s\n\tmov\t%s,", tmp, tmp);
				adrput(l);
				putchar('\n');
				return;
			}
			hopcode('L', p->in.op);
			putstr("\t");
			adrput(r);
			putchar(',');
			adrput(l);
			putchar('\n');
		}
		return;
	}
	/*
	 * Pun source for use in code generation.
	 */
	switch (r->in.op) {
	case ICON:
		r->in.op = NAME;
		break;
	case REG:
		r->in.op = OREG;
		break;
	default:
		cerror( "STASG-r" );
		/*NOTREACHED*/
	}
	size = p->stn.stsize;
	if (size <= 0 || size > 65535)
		cerror("structure size out of range");
	/*
	 * Generate optimized code based on structure size
	 * and alignment properties....
	 */
	/*
	 *	i386 cannot move memory to memory, and the short case
	 *	specialisations above all wanted to.  Copy through the
	 *	string instructions instead: rep movsl for whole words and
	 *	rep movsb for the tail, which handles every size and every
	 *	alignment with one path.  ESI and EDI are callee-saved and
	 *	the prologue already preserves them.
	 *
	 *	Not the fastest possible sequence, but a wrong one is worse:
	 *	the old code assembled to "mov %ebp,4(%esp)" and quietly
	 *	copied nothing.
	 */
	{
		int nlong, nbyte;
		register char *scr;

		/*
		 *	size is a byte count -- trees.c divides the type
		 *	table's bit count by SZCHAR before storing it in
		 *	stn.stsize -- while SZLONG is 32 *bits*.  Dividing
		 *	one by the other copied two words of a sixty-four
		 *	byte structure and twelve characters of a
		 *	twelve-byte one: silently short, in the first case
		 *	by six sevenths of the structure.
		 */
		nlong = size / (SZLONG / SZCHAR);
		nbyte = size % (SZLONG / SZCHAR);

		/*
		 *	ESI, EDI and ECX are the register allocator's to hold
		 *	live values in, not the code generator's to take.  An
		 *	earlier version of this used all three without saying
		 *	so, and a caller that had a variable in EDI -- which
		 *	is exactly what a loop over structures does -- found
		 *	it pointing into the copy halfway through the next
		 *	statement.  Save them, copy, put them back.
		 */
		/*
		 *	Both addresses are computed BEFORE anything is
		 *	pushed.  A destination may be a stack temporary and
		 *	then read as N(%esp); pushing first shifted it, and
		 *	the copy wrote twelve bytes past its target.
		 */
		/*
		 *	The two addresses must be captured into registers the
		 *	allocator chose, so staging them through %edx and %eax
		 *	in a fixed order only works when the allocator happens
		 *	to have used exactly those.  setstr() orders the
		 *	destination first, so that a division in it is over
		 *	before the source address is computed, and that leaves
		 *	the destination in %eax and the source in %edx -- the
		 *	opposite of what
		 *
		 *		leal	destination,%edx
		 *		leal	source,%eax
		 *
		 *	assumed.  It emitted
		 *
		 *		leal	(%eax),%edx
		 *		leal	(%edx),%eax
		 *
		 *	which overwrote the source with the destination and
		 *	then read the destination back as the source: the copy
		 *	copied the buffer onto itself.
		 *
		 *	So capture the destination in a register that neither
		 *	address needs -- spare() answers that, and it cannot
		 *	return %edx here because the source is based on %edx --
		 *	and the source straight into %eax.  spare() may return
		 *	%ebx, which the allocator holds values in, so %ebx is
		 *	saved with the other three.
		 */
		scr = spare(l, r);
		putstr("\tleal\t");
		adrput(l);			/* destination */
		printf(",%s\n", scr);
		putstr("\tleal\t");
		adrput(r);			/* source */
		putstr(",%eax\n");
		putstr("\tpushl\t%esi\n\tpushl\t%edi\n\tpushl\t%ecx\n");
		putstr("\tpushl\t%ebx\n");
		printf("\tmovl\t%s,%%edi\n", scr);
		putstr("\tmovl\t%eax,%esi\n\tcld\n");
		if (nlong > 0)
			printf("\tmovl\t$%d,%%ecx\n\trep\n\tmovsl\n", nlong);
		if (nbyte > 0)
			printf("\tmovl\t$%d,%%ecx\n\trep\n\tmovsb\n", nbyte);
		putstr("\tpopl\t%ebx\n\tpopl\t%ecx\n\tpopl\t%edi\n\tpopl\t%esi\n");
	}
	/*
	 * Reverse above pun for reclaim.
	 */
	if (r->in.op == NAME)
		r->in.op = ICON;
	else if (r->in.op == OREG)
		r->in.op = REG;
}

/*
 * Convert a float or double in the accumulator into an unsigned int.
 *
 * This was Tahoe code: "cmp"/"jlss"/"sub"/"cvl", all of which this
 * assembler rejects or misreads.  ccom emitted
 *
 *	lds	-56(%ebp)
 *	cmps	LLB103
 *	jlss	LLB104
 *
 * for "long = float", which is s714's failure.  Written out for the x87:
 *
 *	x87 converts to a *signed* integer, so a value at or above 2**31 has
 *	to be brought into range, converted, and offset back.  fcom compares
 *	without popping, so the value is still on the stack for whichever arm
 *	runs -- the two-arm reload is what the Tahoe code did with its
 *	accumulator, and it is not needed here.
 *
 * Entry: st(0) holds the value.  Exit: dst holds the unsigned result and
 * the x87 stack is empty.
 */
float_to_unsigned(p)
	NODE *p;
{
	register NODE *src, *dst;
	int label1, label2, label3;

	label1 = getlab();
	label2 = getlab();
	label3 = getlab();

	if (p->in.op == SCONV) {
		src = p->in.left;
		dst = resc;
	} else {
		src = p->in.right;
		dst = p->in.left;
	}

	printf("\t.data\n\t.align\t2\nLLB%d:\n\t.long\t0x%s", label1,
	    src->in.type == DOUBLE ? "41f00000" : "4f000000");
	if (src->in.type == DOUBLE)
		putstr(", 0x00000000");
	putstr("\t/* 2**31 */\n\t.text\n");

	/*
	 *	fcomps pops as well as compares, so the value is loaded again
	 *	in whichever arm runs.  There is no non-popping fcom in this
	 *	assembler's table, and adding one to the table would be a
	 *	change to the assembler for the benefit of one emitter.
	 */
	printf("\tfcomp%s\tLLB%d\n", 
	    src->in.type == DOUBLE ? "l" : "s", label1);
	printf("\tfstsw\n\tsahf\n");
	printf("\tjb\tLLB%d\n", label2);
	/* v >= 2**31: take the offset out, convert, put it back */
	printf("\tfld%s\t", src->in.type == DOUBLE ? "l" : "s");
	adrput(src);
	printf("\n\tfsub%s\tLLB%d\n", 
	    src->in.type == DOUBLE ? "l" : "s", label1);
	printf("\tfistpl\t%s\n", fpregaddr(0));
	printf("\tmovl\t%s,%%eax\n", fpregaddr(0));
	printf("\taddl\t$-2147483648,%%eax\n");
	printf("\tmovl\t%%eax,");
	adrput(dst);
	printf("\n\tjmp\tLLB%d\n", label3);
	/* v < 2**31: it fits as a signed value */
	printf("LLB%d:\n", label2);
	printf("\tfld%s\t", src->in.type == DOUBLE ? "l" : "s");
	adrput(src);
	printf("\n\tfistpl\t%s\n", fpregaddr(0));
	printf("\tmovl\t%s,%%eax\n", fpregaddr(0));
	printf("\tmovl\t%%eax,");
	adrput(dst);
	printf("\nLLB%d:\n", label3);
}

/*
 * Convert an unsigned int into a float or double, leaving the result in
 * st(0).
 *
 * Tahoe code again -- "cvl"/"addf"/"jge" -- and it emitted the same
 * unreachable mnemonics.  fildl reads its operand as signed, so a value at
 * or above 2**31 arrives as v-2**32 and 2**32 is added back.
 *
 * The value is staged through a frame slot so that a register source needs
 * no separate case: fildl has no register form.
 */
unsigned_to_float(p)
	NODE *p;
{
	register NODE *src, *dst;
	int label1, label2;

	label1 = getlab();
	label2 = getlab();

	if (p->in.op == SCONV) {
		src = p->in.left;
		dst = resc;
	} else {
		src = p->in.right;
		dst = p->in.left;
	}

	printf("\t.data\n\t.align\t2\nLLB%d:\n\t.long\t0x%s", label1,
	    p->in.type == DOUBLE ? "41f00000" : "4f800000");
	if (p->in.type == DOUBLE)
		putstr(", 0x00000000");
	putstr("\t/* 2**32 */\n\t.text\n");

	/*
	 *	Through %eax, in two steps.
	 *
	 *	"movl AR,A1" here has a *frame slot* for A1 -- fpregaddr(1) --
	 *	and a memory source is the common case, so it emitted
	 *
	 *		movl	-112(%ebp),-72(%ebp)
	 *
	 *	which x86 cannot encode.  The old assembler encoded something
	 *	else; this one refuses it, which is why s626 stopped compiling.
	 *
	 *	And "testl slot,slot" is the same fault: TEST takes a
	 *	register and a memory operand, never two memories.  cmpl
	 *	against zero asks the question the branch needs.
	 */
	printf("\tmovl\t");
	adrput(src);
	printf(",%s\n\tmovl\t%%eax,%s\n", "%eax", fpregaddr(1));
	printf("\tfildl\t%s\n", fpregaddr(1));
	printf("\tcmpl\t$0,%s\n", fpregaddr(1));
	printf("\tjge\tLLB%d\n", label2);
	printf("\tfadd%s\tLLB%d\n",
	    p->in.type == DOUBLE ? "l" : "s", label1);
	printf("LLB%d:\n", label2);
}

/*
 * Prlen() is a cheap prtype()...
 */
static char convtab[SZINT/SZCHAR + 1] = {
	'?', 'b', 'w', '?', 'l'
};
#define	prlen(len)	putchar(convtab[len])


/*
 * Generate code for integral scalar conversions.
 * Some of this code is designed to work around a tahoe misfeature
 *	that causes sign- and zero- extension to be defeated in
 *	certain circumstances.
 * Basically if the source operand of a CVT or MOVZ instruction is
 *	shorter than the destination, and the source is a register
 *	or an immediate constant, sign- and zero- extension are
 *	ignored and the high bits of the source are copied.  (Note
 *	that zero-extension is not a problem for immediate
 *	constants.)
 * Another problem -- condition codes for a conversion with a
 *	register source reflect the source rather than the destination.
 */
/*
 * Register numbers, as rnames[] has them:
 *
 *	0 %eax   1 %edx   2 %ecx   3 %ebx   4 %esi   5 %edi   6 %ebp   7 %esp
 *
 * R2NOTE is what R2UPK1 returns when a two-register operand has no base at
 * all -- "expr[%index]" with no register to put in parentheses.
 */
#define	R2NOTE		100

/*
 * regsused -- a bit per register a node's addressing or value occupies.
 *
 * An OREG's rval is either a plain register number or, with R2REGS, a
 * packed base and index.  Both halves have to be accounted for: a value
 * landing in the index register is as wrong as one landing in the base.
 *
 * The "no base" escape has to be handled before it is shifted by: 1<<100
 * is undefined, and on this compiler it produced a plausible-looking bit
 * for a register that was not in use at all.
 */
int
regsused(p)
	NODE *p;
{
	register int b, o;

	if (p == 0)
		return (0);
	if (p->in.op == OREG) {
		if (R2TEST(p->tn.rval)) {
			b = R2UPK1(p->tn.rval);
			o = R2UPK2(p->tn.rval);
			return ((b == R2NOTE ? 0 : 1 << b) | (1 << o));
		}
		if (p->tn.rval < 0 || p->tn.rval >= 8)
			return (0);
		return (1 << p->tn.rval);
	}
	if (p->in.op == REG && p->tn.rval >= 0 && p->tn.rval < 8)
		return (1 << p->tn.rval);
	return (0);
}

/*
 * widenick -- the name of a register at a given width.
 *
 * spare() hands back a full 32-bit name, because that is what the address
 * arithmetic wants.  A byte store needs %cl and not %ecx.  rnames[] order
 * is %eax %edx %ecx %ebx %esi %edi %ebp %esp, and only the first four
 * have byte forms.
 */
static char nbuf[8];

char *
widenick(name, len)
	char *name;
	int len;
{
	/*
	 *	The narrow name of a register, or `name` itself when there is
	 *	none.  A null byte column means "no such register exists".
	 *
	 *	%esi, %edi, %ebp and %esp have a 16-bit form but no 8-bit one:
	 *	the byte registers are only al, cl, dl and bl, plus ah, ch, dh
	 *	and bh, which are the *high* halves of the first four.  Saying
	 *	"%esi's byte form is %si" was wrong twice over: %si is 16 bits,
	 *	and the assembler encodes a byte operand by register number, so
	 *	register 6 becomes %dh -- the high byte of %edx.
	 *
	 *	That is how `p->p_usrpri = p' in setpri() came to store zero
	 *	while the caller read 51: `movb %si,20(%edi)' wrote %dh, and
	 *	the scheduler then saw a process at priority 0 that could not
	 *	be preempted.
	 */
	static struct { char *full, *word, *byte; } tab[] = {
		{ "%eax", "%ax", "%al" },
		{ "%edx", "%dx", "%dl" },
		{ "%ecx", "%cx", "%cl" },
		{ "%ebx", "%bx", "%bl" },
		{ "%esi", "%si", (char *)0 },
		{ "%edi", "%di", (char *)0 },
		{ "%ebp", "%bp", (char *)0 },
		{ "%esp", "%sp", (char *)0 },
	};
	register int i;
	register char *r;

	if (len != 1 && len != 2)
		return (name);
	/*
	 *	Compare the WHOLE name, terminator included.
	 *
	 *	This used to compare three characters -- '%', 'e', 'd' -- and
	 *	"%edx" and "%edi" share all three.  So widenick("%edi", 1)
	 *	matched the %edx row and answered "%dl": a byte store of a
	 *	value that was in %edi wrote the low byte of %edx instead.
	 *
	 *	The symptom was `conline[conpos++] = c' storing 0xd5 three
	 *	times, and sh's `lookup' being asked for an empty name
	 *	because pushstak's `*staktop++ = c' stored zero -- so $A
	 *	after A=AA expanded to nothing and the shell never printed a
	 *	prompt.  "%esi" and "%esp" share their first three characters
	 *	in the same way, and only escaped because their byte column
	 *	is null.
	 *
	 *	A comparison of three characters is not a comparison of a
	 *	name; the fourth is what tells "%edi" from "%edx".
	 */
	for (i = 0; i < sizeof tab / sizeof tab[0]; i++)
		if (name[0] == tab[i].full[0] && name[1] == tab[i].full[1] &&
		    name[2] == tab[i].full[2] && name[3] == tab[i].full[3] &&
		    name[4] == 0) {
			r = len == 1 ? tab[i].byte : tab[i].word;
			if (r == (char *)0) {
				/*
				 *	The register has no name at this width,
				 *	so hand back the full one and let the
				 *	assembler refuse it.  The comment is
				 *	there because that refusal names a line
				 *	number and nothing else: without it the
				 *	only way to find the emitter is to read
				 *	the compiler.  It appears in the .s
				 *	directly above the instruction it broke.
				 */
				printf("\n\t/* NOBYTE len=%d %s */\n\t", len, name);
				return (name);
				}
			strcpy(nbuf, r);
			return (nbuf);
		}
	return (name);
}

/*
 * regadr -- adrput(), but a register is named at the given width.
 *
 * "movb %eax,(%edx)" is not an instruction: a byte store names %al, and a
 * short store names %ax.  The assembler here does not reject the wider
 * name -- it encodes something else -- so the spelling has to be right.
 */
regadr(p, len)
	NODE *p;
	int len;
{

	if (p->in.op == REG && len != 4) {
		putstr(widenick(rname(p->tn.rval), len));
		return;
	}
	adrput(p);
}

/*
 * spare_at -- a staging register that can be named at width len.
 *
 * spare() prefers %ecx, %edx, %ebx, then the rest, which is right for a
 * 32-bit temporary.  It is not right for a narrow store: %esi and %edi
 * have no 8-bit form at all, so a byte store chooses from the four
 * registers that do.
 */
char *
spare_at(a, b, len)
	NODE *a;
	NODE *b;
	int len;
{
	register int used;
	static int order[4] = { 2, 1, 3, 0 };	/* %ecx %edx %ebx %eax */
	register int i;

	if (len == 4)
		return (spare(a, b));
	used = regsused(a) | regsused(b);
	for (i = 0; i < 4; i++)
		if ((used & (1 << order[i])) == 0)
			return (rnames[order[i]]);
	return (rnames[order[0]]);
}

/*
 * spare -- a register neither operand needs for its value or its address.
 *
 * Preference is %ecx, then %edx, then %ebx.  %eax is avoided when it can
 * be, because the integer multiply and divide paths use it as a fixed
 * workspace.
 */
char *spare(a, b)
	NODE *a;
	NODE *b;
{
	register int used;

	used = 0;
	used |= regsused(a);
	used |= regsused(b);
	if ((used & (1 << 2)) == 0)		/* %ecx */
		return ("%ecx");
	if ((used & (1 << 1)) == 0)		/* %edx */
		return ("%edx");
	if ((used & (1 << 3)) == 0)		/* %ebx */
		return ("%ebx");
	return ("%ecx");			/* nothing free: say so? */
}

sconv(p, forcc)
	NODE *p;
	int forcc;
{
	register NODE *src, *dst;
	register NODE *tmp;
	register int srclen, dstlen;
	int srctype, dsttype;
	int val;
	int neg = 0;

	if (p->in.op == ASSIGN) {
		src = p->in.right;
		dst = p->in.left;
		dstlen = tlen(dst);
		dsttype = dst->in.type;
	} else if (p->in.op == SCONV) {
		src = p->in.left;
		dst = resc;
		dstlen = tlen(p);
		dsttype = p->in.type;
	} else /* if (p->in.op == OPLEAF) */ {
		src = p;
		dst = resc;
		dstlen = SZINT/SZCHAR;
		dsttype = ISUNSIGNED(src->in.type) ? UNSIGNED : INT;
	}

	if (src->in.op == REG) {
		srclen = SZINT/SZCHAR;
		srctype = ISUNSIGNED(src->in.type) ? UNSIGNED : INT;
	} else {
		srclen = tlen(src);
		srctype = src->in.type;
	}

	if (src->in.op == ICON && src->tn.name[0] == '\0') {
		if (src->tn.lval == 0) {
			/*
			 *	Zero is the one constant that can go straight
			 *	to memory, but it has to go at the
			 *	destination's width.  "movl $0,22(%edi)" for
			 *	a char field clears the three bytes after it,
			 *	and "p_slptime = 0" -- a char at offset 26 --
			 *	cleared p_cursig and half of p_sig along with
			 *	it.  A register destination still takes the
			 *	full width: a register is four bytes wide by
			 *	definition and zero is zero.
			 */
			if (dst->in.op == REG) {
				putstr("movl	$0,");
			} else {
				putstr("mov");
				prlen(dstlen);
				putstr("	$0,");
			}
			putchar('\t');
			adrput(dst);
			return;
		}
		if (dstlen < srclen) {
			switch (dsttype) {
			case CHAR:
				src->tn.lval = (char) src->tn.lval;
				break;
			case UCHAR:
				src->tn.lval = (unsigned char) src->tn.lval;
				break;
			case SHORT:
				src->tn.lval = (short) src->tn.lval;
				break;
			case USHORT:
				src->tn.lval = (unsigned short) src->tn.lval;
				break;
			}
		}
		if (dst->in.op == REG) {
			dsttype = INT;
			dstlen = SZINT/SZCHAR;
		}
		srctype = dsttype;
		srclen = dstlen;
		val = -src->tn.lval & MASKFOR(dstlen * SZCHAR);
		if ((unsigned) val < 64) {
			src->tn.lval = val;
			++neg;		/* MNEGx may be shorter */
		}
	}

	if (srclen < dstlen) {
		if (srctype == CHAR && dsttype == USHORT && dst->in.op == REG) {
			/*
			 *	(unsigned short) c, where c is a signed char:
			 *	sign-extend to 32 bits, then keep the low 16.
			 *
			 *	This used to push the char and read it back at
			 *	2(%sp), which is the big-endian place for the
			 *	low half -- and it also emitted "-(sp)" and
			 *	"2(sp)", which this assembler rejects outright
			 *	("Autodecrement register must be SP").  So the
			 *	path had never assembled at all; it only showed
			 *	up once a kernel test asked for the conversion.
			 */
			putstr("movsbl\t");
			adrput(src);
			putchar(',');
			adrput(dst);
			putstr("\n\tmovzwl\t");
			adrput(dst);
			putchar(',');
			adrput(dst);
			if (forcc) {
				putstr("\n\tcmpl\t$0,");
				adrput(dst);
			}
			return;
		}
		genconv(ISUNSIGNED(srctype),
			srclen, dst->in.op == REG ? SZINT/SZCHAR : dstlen,
			src, dst, forcc);
		return;
	}

	if (srclen > dstlen && dst->in.op == REG) {
		/* if dst is a register, the result must look like an int */
		if (src->in.op == REG) {
			if (ISUNSIGNED(dsttype)) {
				val = MASKFOR(dstlen * SZCHAR);
				/*
				 *	i386 andl takes two operands, not three.
				 *	The code below used to emit
				 *
				 *		andl	$65535,%esi,%eax
				 *
				 *	which is Tahoe's three-operand form.  It
				 *	appeared whenever an int was assigned to an
				 *	unsigned short field -- "itab[i].i_nlink
				 *	= i" -- and the assembler encoded whatever
				 *	it made of it, which was not a mask.  The
				 *	loop that followed read the wrong values
				 *	and the machine trapped.
				 *
				 *	In place it is one instruction; otherwise
				 *	the move and the mask are two.
				 */
				if (src->tn.rval == dst->tn.rval)
					printf("andl\t$%ld,", val);
				else {
					putstr("movl\t");
					adrput(src);
					putchar(',');
					adrput(dst);
					printf("\n\tandl\t$%ld,", val);
				}
				adrput(dst);
				return;
			}
			/*
			 * Sign-extend a wider value into a 32-bit register.
			 *
			 * This used to push the source, convert in place
			 * with the VAX's "cvt" + length + "l" -- cvtwl for
			 * a short, cvtbl for a char -- and pop.  The
			 * instruction names are VAX mnemonics and the
			 * assembler rejected them, so the path had never
			 * assembled; the "%%esp" was a literal double
			 * percent from a putstr(), which does not process
			 * format escapes, so even the cleanup line was
			 * wrong.
			 *
			 * The i386 instruction that does this in one step
			 * is movs:l for char and movswl for short, reading
			 * the low half of the source register or the word
			 * at the source address.  The sibling case above,
			 * (unsigned short) of a signed char, already uses
			 * exactly that shape.
			 *
			 * The VAX needed the push because its short-to-long
			 * conversion writes to memory; there is nothing to
			 * stage here.
			 */
			/*
			 *	The source has to be named at the width being
			 *	read, and %esi and %edi have no 8-bit form:
			 *
			 *		movsbl	%esi,%eax
			 *
			 *	is not an instruction.  This is what compress.c
			 *	produced for putchar((char)finchar) -- narrow an
			 *	int to a char, then widen it back for the
			 *	argument.  The assembler refused it, correctly.
			 *
			 *	When the source register cannot be named at this
			 *	width, copy it to one that can and read the low
			 *	byte or word from there.  spare_at() at this
			 *	width only considers the four registers that
			 *	have byte names.
			 */
			{
			char *sfn, *stg;

			sfn = (char *)0;
			if (src->in.op == REG || src->in.op == OREG)
				if (src->tn.rval >= 0 && src->tn.rval < 8)
					sfn = rnames[src->tn.rval];
			if (sfn != (char *)0 &&
			    widenick(sfn, dstlen) == sfn) {
				stg = spare_at(src, dst, dstlen);
				printf("\tmovl\t%s,%s\n", sfn, stg);
				putstr(dstlen == 1 ? "movsbl\t" : "movswl\t");
				putstr(widenick(stg, dstlen));
			} else {
				putstr(dstlen == 1 ? "movsbl\t" : "movswl\t");
				adrput(src);
			}
			putchar(',');
			adrput(dst);
			}
			if (forcc) {
				putstr("\n\tcmpl\t$0,");
				adrput(dst);
			}
			return;
		}
		tmp = talloc();
		/*
		 *	Narrowing a value in memory: the small type is read
		 *	from the address of the larger one.  On a *big-endian*
		 *	machine the low-order half of a word is at +2, which
		 *	is where the VAX code this came from put it.  On the
		 *	i386 the low-order half is at +0, and adding the size
		 *	difference reads the *high* half instead: "int v" at
		 *	8(%ebp) assigned to an unsigned short field produced
		 *	movzwl	10(%ebp),%eax
		 *
		 *	so the field got zero every time.  The offset is zero
		 *	here, and the arithmetic is kept visible rather than
		 *	deleted so the reason survives.
		 */
		if ((src->in.op == NAME) ||
		    (src->in.op == UNARY MUL && src->in.left->in.op == ICON) ||
		    (src->in.op == OREG && !R2TEST(src->tn.rval))) {
			/* we can pun the source's address: low half first */
			*tmp = *src;
			tmp->tn.lval += 0;
		} else {
			/* we must store src's address */
			*tmp = *dst;
			/*
			 *	LEAL, AND NOT `prlen(srclen)' AFTER IT.
			 *
			 *	The VAX original was `putstr("mova")' followed
			 *	by prlen(srclen), giving movab/movaw/moval -- the
			 *	length suffix was the point.  When this became
			 *	i386 the string was changed to `leal', which
			 *	ALREADY ENDS IN THE SUFFIX, and the prlen call
			 *	was left in place.  So a 4-byte source emitted
			 *	`leall' and a 2-byte source `lealw', and neither
			 *	assembles: the assembler reads the mnemonic as a
			 *	name, wants a colon after it, and reports
			 *	"\"leall\" is not followed by a ':' for a label
			 *	definition".
			 *
			 *	It never assembled before, so nothing broke;
			 *	etc/arp.c is simply the first source in the tree
			 *	to reach this path, and it failed the whole
			 *	compile of a 1,400-line program for it.
			 *
			 *	LEA on x86 always computes a 32-bit address, so
			 *	there is no length suffix to emit at all -- the
			 *	size of the value being addressed does not
			 *	change the width of its address.
			 */
			putstr("leal");
			putchar('\t');
			adrput(src);
			putchar(',');
			adrput(tmp);
			putstr("\n\t");
			tmp->tn.op = OREG;
			tmp->tn.lval = 0;
		}
		genconv(ISUNSIGNED(dsttype), dstlen, SZINT/SZCHAR, tmp, dst, forcc);
		tmp->in.op = FREE;
		return;
	}

	genconv(neg ? -1 : ISUNSIGNED(dsttype),
		srclen, dst->in.op == REG ? SZINT/SZCHAR : dstlen,
		src, dst, forcc);
}

genconv(srcflag, srclen, dstlen, src, dst, forcc)
	int srcflag;
	register int srclen, dstlen;
	NODE *src, *dst;
	int forcc;
{
	int negate = 0;

	/*
	 *	A constant has no address, so a widening *load* of one is not
	 *	an instruction -- and this compiler emitted one anyway.
	 *
	 *		return g((unsigned char)' ');
	 *
	 *	became
	 *
	 *		movzbl	$32,%eax
	 *
	 *	which the assembler encoded as a read of linear address 0x20.
	 *	The widening fall-through at the end of this function tests
	 *	the operand's type ("is this narrower than the destination?")
	 *	and emits movzb/movzw, then calls adrput(), which renders a
	 *	constant as "$32" -- an immediate where an address belongs.
	 *
	 *	That is what made `echo hi there' print `hi"there': the space
	 *	became whatever byte happened to be at address 32, and the
	 *	byte is whatever the machine left there, so the same program
	 *	printed '"', '#' and 0x0b on different runs.  A silent wild
	 *	read of low memory, from a cast of a constant.
	 *
	 *	Fold instead: truncate the constant to the source width and
	 *	the widening has already happened, so the ordinary move at the
	 *	destination width is both correct and encodable.
	 *
	 *	Srcflag below zero means "negate" as well as "signed", and
	 *	that path wants its own handling; it is left alone.
	 */
	if (src->in.op == ICON && src->in.name[0] == '\0' &&
	    srclen < dstlen && srcflag >= 0) {
		register long v = src->tn.lval;

		switch (srclen) {
		case 1:
			v = (srcflag > 0) ? ((unsigned char)v) : ((char)v);
			break;
		case 2:
			v = (srcflag > 0) ? ((unsigned short)v) : ((short)v);
			break;
		}
		src->tn.lval = v;
		srclen = dstlen;
	}

	/*
	 *	i386 neg takes one operand, so a negating conversion is a
	 *	move followed by a negate.  A constant is folded here instead,
	 *	which also keeps the store the width it should be.
	 */
	if (srcflag < 0 && srclen == dstlen) {
		if (src->in.op == ICON) {
			src->tn.lval = -src->tn.lval;
			srcflag = 0;
		} else
			negate = 1;
	}
	/*
	 *	i386 has no memory-to-memory move, and a conversion between
	 *	a temporary slot and an automatic is exactly that.  Stage the
	 *	value through the FPU when it is floating point, and through
	 *	%eax otherwise.
	 */
	if (srclen == dstlen && ismem(src) && ismem(dst)) {
		if (dst->in.type == FLOAT || dst->in.type == DOUBLE) {
			char c = (dst->in.type == FLOAT) ? 's' : 'l';
			printf("\tfld%c\t", c);
			adrput(src);
			printf("\n\tfstp%c\t", c);
			adrput(dst);
			putchar('\n');
			return;
		}
		/*
		 *	The staging register must not be the destination's
		 *	base register.  "%eax" was used unconditionally, so
		 *
		 *		pnew->c_arg = arg;
		 *
		 *	with pnew's address already in %eax compiled to
		 *
		 *		movl	12(%ebp),%eax	; the value, clobbering pnew
		 *		movl	%eax,4(%eax)	; stores through the value
		 *
		 *	-- a store to an address computed from the value being
		 *	stored.  timeout() in kern_clock.c is written that way,
		 *	and its queue head was never linked.
		 *
		 *	%edx is safe when the destination uses %eax: the source
		 *	is read first, so even a source based on %edx is loaded
		 *	before %edx is overwritten.
		 */
		{
			char *stag = "%eax";

			/*
			 *	Not "rval == 0", which only catches a plain
			 *	base of %eax: with two-register addressing the
			 *	index may be %edx, and %edx is exactly what
			 *	this used to fall back to.
			 */
			if (dst->in.op == OREG &&
			    (regsused(dst) & (1 << 0)))
				stag = spare_at(src, dst, dstlen);
			/*
			 *	The width comes from dstlen.  This branch was
			 *	written for words and never told about smaller
			 *	ones, so "bp->b_dev = dev" -- a short field --
			 *	moved four bytes and wrote over the two after
			 *	it, which in struct buf are the low half of
			 *	b_un.b_addr.  The staging register is named at
			 *	the same width; "movb ...,%ecx" is not an
			 *	instruction.
			 */
			printf("\tmov");
			prlen(dstlen);
			printf("\t");
			adrput(src);
			printf(",%s\n\tmov", widenick(stag, dstlen));
			prlen(dstlen);
			printf("\t%s,", widenick(stag, dstlen));
			adrput(dst);
			putchar('\n');
		}
		if (forcc) {
			putstr("\tcmp");
			prlen(dstlen);
			putstr("\t$0,");
			adrput(dst);
			putchar('\n');
		}
		return;
	}

	/*
	 *	A widening conversion writes a register, never memory:
	 *	MOVSX and MOVZX take a register destination, because the
	 *	point of the instruction is to widen into something wider.
	 *	The code below assumed a general two-operand move, so
	 *	"c = *fmt++" with c an int produced
	 *
	 *		movsbl	(%eax),-16(%ebp)
	 *
	 *	which the assembler used to encode as "movsbl (%eax),%ebp"
	 *	-- it took the destination's base register for the ModR/M
	 *	reg field -- so the value was never stored and the local kept
	 *	whatever it held.  Every "int = char" in the system went
	 *	through this path.
	 *
	 *	Stage the widening through a register, the same way the
	 *	equal-length case above stages a memory-to-memory move -- and
	 *	with the same care about which register, which is the part
	 *	this was missing.
	 *
	 *	%eax was used unconditionally.  That is fine while the
	 *	destination's address is somewhere else, and wrong when it is
	 *	not:
	 *
	 *		*(int *)((char *)p + p->off) = (int)*q;
	 *
	 *	with p in %esi produced
	 *
	 *		movl	%esi,%eax	; %eax = p
	 *		addl	4(%esi),%eax	; %eax = the address
	 *		movswl	(%edi),%eax	; %eax = the value -- address gone
	 *		movl	%eax,(%eax)	; stored through itself
	 *
	 *	so the store went to the address that happens to equal the
	 *	value.  sys/uipc_socket.c hits this through mtod(), in the
	 *	socket-option stores, and the kernel's object check names it:
	 *	"a store never uses its own value register as an address".
	 *
	 *	spare_at() scans both operands and returns a register neither
	 *	names, which is exactly what is wanted.  It falls back to a
	 *	fixed register when every candidate is in use, so this cannot
	 *	fail to return something; in that case the earlier behaviour
	 *	comes back, and the check above still reports it.
	 */
	if (srclen < dstlen && ismem(dst)) {
		register char *stag;

		stag = spare_at(src, dst, dstlen);
		if (srcflag > 0)
			putstr("movz");
		else
			putstr("movs");
		prlen(srclen);
		prlen(dstlen);		/* movsbl / movswl, not movsb / movsw */
		putchar('\t');
		adrput(src);
		printf(",%s\n\tmov", widenick(stag, dstlen));
		prlen(dstlen);
		printf("\t%s,", widenick(stag, dstlen));
		adrput(dst);
		putchar('\n');
		if (negate) {
			putstr("\tneg");
			prlen(dstlen);
			putchar('\t');
			adrput(dst);
			putchar('\n');
		}
		if (forcc) {
			putstr("\tcmp");
			prlen(dstlen);
			putstr("\t$0,");
			adrput(dst);
			putchar('\n');
		}
		return;
	}

	/*
	 *	i386 has no memory-to-memory move, and an assignment between
	 *	two memory operands of the same width asks for one: "com[unit]
	 *	.c_port = port", where the parameter is on the stack and the
	 *	field is in the data segment, came out as
	 *
	 *		movw	8(%ebp),_com(%eax)
	 *
	 *	which the assembler accepted and encoded as a move from the
	 *	frame pointer, so the field read back as the low half of ebp.
	 *	Copy through a register instead, chosen so as not to be the
	 *	base or index of either operand.
	 */
	if ((src->in.op == OREG || src->in.op == NAME) &&
	    (dst->in.op == OREG || dst->in.op == NAME)) {
		register char *tmp;

		tmp = spare_at(src, dst, dstlen);
		putstr("mov");
		prlen(dstlen);
		putchar('\t');
		adrput(src);
		printf(",%s\n\tmov", widenick(tmp, dstlen));
		prlen(dstlen);
		printf("\t%s,", widenick(tmp, dstlen));
		adrput(dst);
		putchar('\n');
		if (forcc) {
			putstr("\tcmp");
			prlen(dstlen);
			putstr("\t$0,");
			adrput(dst);
			putchar('\n');
		}
		return;
	}

	/*
	 *	A store whose value is in a register the destination's address
	 *	also uses.  "lp_capture[lp_caplen++] = c" produced
	 *
	 *		movl	_lp_capture,%eax
	 *		movl	_lp_caplen,%edx
	 *		movl	12(%ebp),%eax
	 *		movl	%eax,b^(%eax)[%edx]
	 *
	 *	-- the base was in %eax, then the value was loaded into it, so
	 *	the store went to base=c.  The address and the value cannot
	 *	share a register; move the value aside first.
	 */
	if (src->in.op == REG && dst->in.op == OREG &&
	    (regsused(src) & regsused(dst))) {
		register char *tmp;

		tmp = spare_at(src, dst, dstlen);
		/*
		 *	The width matters twice: a bare "mov" is not an
		 *	instruction this assembler knows, and a "movl" for a
		 *	char store writes four bytes where one belongs.  The
		 *	temporary is named at the store's width too -- %cl for
		 *	a byte -- or the assembler rejects the operand.
		 */
		{
		char *sfn;

		/*
		 *	The staging move names the SOURCE too, and a source
		 *	register with no byte form cannot be named at the
		 *	store's width:
		 *
		 *		movb	%esi,%cl
		 *
		 *	is not an instruction.  This is egrep's
		 *	"cmap[i] = i" -- an int in %esi stored into a char
		 *	array at %esi, so the value and the address share the
		 *	register and this block has to move it aside.
		 *
		 *	Move the whole register instead.  Little-endian, so
		 *	the byte that matters is the low one, and the staging
		 *	register is scratch -- nothing reads its upper bytes
		 *	before the store.  The store still names it narrowly,
		 *	because that instruction really is a byte store.
		 */
		sfn = (char *)0;
		if (src->in.op == REG && src->tn.rval >= 0 && src->tn.rval < 8)
			sfn = rnames[src->tn.rval];
		if (sfn != (char *)0 && dstlen < 4 &&
		    widenick(sfn, dstlen) == sfn) {
			putstr("movl\t");
			adrput(src);
			putchar(',');
			putstr(tmp);
			putstr("\n\tmov");
			prlen(dstlen);
			putchar('\t');
			putstr(widenick(tmp, dstlen));
			putchar(',');
			adrput(dst);
			putchar('\n');
		} else {
		putstr("mov");
		prlen(dstlen);
		putchar('\t');
		adrput(src);
		putchar(',');
		putstr(widenick(tmp, dstlen));
		putstr("\n\tmov");
		prlen(dstlen);
		putchar('\t');
		putstr(widenick(tmp, dstlen));
		putchar(',');
		adrput(dst);
		putchar('\n');
		}
		}
		if (forcc) {
			putstr("\tcmp");
			prlen(dstlen);
			putstr("\t$0,");
			adrput(dst);
			putchar('\n');
		}
		return;
	}

	/*
	 *	A narrow store out of a register that has no narrow name.
	 *	%esi and %edi have no 8-bit form at all, so "movb %esi,x" is
	 *	not an instruction.  Stage through a register that can be
	 *	named at this width; little-endian, so the low byte is the
	 *	one a char value lives in.
	 */
	{
		char *full, *n;

		full = (src->in.op == REG) ? rname(src->tn.rval) : (char *)0;
		if (full != (char *)0 && dstlen < 4) {
			n = widenick(full, dstlen);
			if (n == full) {
				n = spare_at(src, dst, 4);
				printf("\tmovl\t%s,%s\n", full, n);
				n = widenick(n, dstlen);
			}
		} else
			n = (char *)0;
		if (n != (char *)0) {
			putstr("mov");
			prlen(dstlen);
			printf("\t%s,", n);
			adrput(dst);
			putchar('\n');
			if (forcc) {
				putstr("\tcmp");
				prlen(dstlen);
				putstr("\t$0,");
				adrput(dst);
				putchar('\n');
			}
			return;
		}
	}

	if (srclen != dstlen) {
		if (srcflag > 0 && srclen < dstlen) {
			putstr("movz");	/* zero-extend: smaller → larger */
			prlen(srclen);
		} else if (srclen < dstlen) {
			putstr("movs");	/* sign-extend: smaller → larger */
			prlen(srclen);
		} else {
			putstr("mov");	/* truncation: larger → smaller, no src suffix */
		}
	} else
		putstr("mov");
	prlen(dstlen);
	putchar('\t');
	regadr(src, srclen < dstlen ? srclen : dstlen);
	putchar(',');
	regadr(dst, dstlen);
	if (negate) {
		putstr("\n\tneg");
		prlen(dstlen);
		putchar('\t');
		regadr(dst, dstlen);
	}

	/*
	 * This hack is made necessary by architecture problems
	 *	described above
	 */
	/*
	 *	An assignment whose value is used as a condition has to test
	 *	what it stored.  This used to cover only a narrowing into a
	 *	register; a same-width assignment sets no flags at all, so
	 *
	 *		while ((p2 = p1->c_next) && p2->c_time < t)
	 *
	 *	compiled to a load and a branch with nothing in between --
	 *	the branch read whatever the previous comparison left.  That
	 *	is timeout() in kern_clock.c, and its queue was never walked.
	 */
	if (forcc && src->in.op == REG && srclen > dstlen) {
		putstr("\n\ttest");
		prlen(dstlen);
		putchar('\t');
		adrput(dst);
		putchar(',');
		adrput(dst);
	} else if (forcc && dst->in.op == REG) {
		putstr("\n\ttest");
		prlen(dstlen);
		putchar('\t');
		adrput(dst);
		putchar(',');
		adrput(dst);
	}

	/*
	 *	A store sets no flags on this machine.  When the value of an
	 *	assignment is used as a condition -- "while ((bp->m_size =
	 *	bp->m_size))" in rmalloc() is exactly that -- the branch has
	 *	to test the stored result, or it reads whatever the last
	 *	arithmetic left in EFLAGS.
	 *
	 *	The case above covers a narrowing into a register.  This one
	 *	covers a destination in memory, which is the common case for
	 *	an assignment: the store just happened and nothing has set
	 *	ZF since.
	 */
	if (forcc && ismem(dst)) {
		/*
		 *	Leading newline, not just a tab.  Without it this
		 *	appends to the instruction just emitted and the line
		 *	reads
		 *
		 *		movl	%eax,(%edx)	cmpl	$0,(%edx)
		 *
		 *	-- two mnemonics on one line.  The assembler is not
		 *	wrong to be confused, but what it did was worse than
		 *	failing: it took the second mnemonic and the first
		 *	one's operands and emitted "cmp %eax,(%edx)", so the
		 *	store vanished and the map never shrank.
		 */
		putstr("\n\tcmp");
		prlen(dstlen);
		putstr("\t$0,");
		adrput(dst);
		putchar('\n');
	}
}

rmove( rt, rs, t ) TWORD t; {
	/*
	 *	Both sides are register numbers, which for a float or double
	 *	mean frame slots; a plain movl of two memory operands is not
	 *	an instruction, so go through the FPU.
	 */
	if (t == FLOAT || t == DOUBLE) {
		printf( "	fld%c	%s\n	fstp%c	%s\n",
			t == FLOAT ? 's' : 'l', fpregaddr(rs),
			t == FLOAT ? 's' : 'l', fpregaddr(rt) );
		return;
	}
	printf( "	movl	%s,%s\n", rname(rs), rname(rt) );
	if(t==DOUBLE)
		printf( "	movl	%s,%s\n", rname(rs+1), rname(rt+1) );
	}

struct respref
respref[] = {
	INTAREG|INTBREG,	INTAREG|INTBREG,
	INAREG|INBREG,	INAREG|INBREG|SOREG|STARREG|STARNM|SNAME|SCON,
	INTEMP,	INTEMP,
	FORARG,	FORARG,
	INTEMP,	INTAREG|INAREG|INTBREG|INBREG|SOREG|STARREG|STARNM,
	0,	0 };

setregs(){ /* set up temporary registers */
	register int i, n;

	/*
	 *	A register variable gets its register number from pftn.c
	 *	directly -- p->offset = regvar--, counting down from
	 *	MAXRVAR -- and never goes through freereg().  Nothing marks
	 *	those registers busy either: reclaim() calls rbusy() for
	 *	nodes whose op is REG, and a register variable is a NAME
	 *	holding a fixed number.  So the only thing keeping a
	 *	temporary out of a register variable's register is that
	 *	rstatus[] withholds STAREG from it.
	 *
	 *	minrvar is the lowest number regvar reached in this
	 *	function, so after the declarations have been seen,
	 *	MINRVAR..minrvar are genuinely free and minrvar+1..MAXRVAR
	 *	are held by register variables.  Granting exactly the free
	 *	ones is safe; granting all of them is not, and
	 *	allchk() says so ("register allocation error") the moment a
	 *	function declares a register variable.
	 *
	 *	This matters because a byte-pointer address used to cost a
	 *	register per operand: "if (s[j] != s2[j])" needs two live
	 *	addresses, and three temporaries could not hold them.  See
	 *	MISCTODO.
	 */
#ifdef FORT
	/*
	 *	FORTRAN: withhold the registers that HOLD register variables.
	 *
	 *	`minrvar' is not the answer here.  pftn.c maintains it for the C
	 *	compiler, and f1 does not link xdefs.c -- order.c defines it for
	 *	the FORT build as the CONSTANT `MAXRVAR', so `i <= minrvar' is
	 *	true for every register and setregs() hands all of them out as
	 *	scratch.  A DO loop's control variable then shares a register
	 *	with a temporary:
	 *
	 *		movl	%edi,v.10	; the DO variable, saved
	 *		addl	(%eax),%edi	; and then used as the sum
	 *		movl	%edi,(%eax)	; R = R + I, but I is destroyed
	 *		incl	%edi		; I++ on the sum
	 *
	 *	so `DO 10 I = 1, 5' answers 1+2+4 = 7.  Measured.
	 *
	 *	The VAX never collided because its two sets are DISJOINT by
	 *	construction: setregs() frees r0-r5 and regnum[] puts register
	 *	variables in r6-r11.  On i386 both are drawn from the same three
	 *	callee-saved registers, and the port assigned regnum[] = {5,4,3}
	 *	-- the whole pool.
	 *
	 *	`maxtreg' is the channel pass 1 already has for this and that
	 *	nothing ever read: prhead() sends `ARGREG - highregvar' in the
	 *	FLBRAC token, fort.c stores it in maxtreg, and the VAX's own
	 *	reader sets it too.  With ARGREG 6 and `highregvar' registers
	 *	claimed, maxtreg is the LOWEST register still free, so the free
	 *	ones are MINRVAR..maxtreg-1 and the claimed ones sit at the top
	 *	of the pool -- exactly the VAX arrangement, with the boundary
	 *	where the register variables actually end.
	 *
	 *	C is untouched: it takes the #else path and keeps minrvar,
	 *	which its parser really does maintain.
	 */
	{
	extern int maxtreg;

	for( i = MINRVAR; i <= MAXRVAR; ++i )
		rstatus[i] = (i < maxtreg) ? (SAREG|STAREG) : SAREG;
	}
#else
	for( i = MINRVAR; i <= MAXRVAR; ++i )
		rstatus[i] = (i <= minrvar) ? (SAREG|STAREG) : SAREG;
#endif

	/* fregs is what sucomp() and store() use to decide on spilling,
	   so it has to be the number actually available, not a constant. */
	n = 0;
	for( i = 0; i <= MAXRVAR; ++i )
		if( rstatus[i] & STAREG )
			++n;
	fregs = n;
	}

#ifndef szty
szty(t) TWORD t;{ /* size, in registers, needed to hold thing of type t */
	return(t==DOUBLE ? 2 : 1 );
	}
#endif

/*ARGSUSED*/
rewfld( p ) NODE *p; {
	return(1);
	}

/*ARGSUSED*/
callreg(p) NODE *p; {
	return( R0 );
	}

base( p ) register NODE *p; {
	register int o = p->in.op;

	if( o==ICON && p->in.name[0] != '\0' ) return( 100 ); /* ie no base reg */
	if( o==REG ) return( p->tn.rval );
    if( (o==PLUS || o==MINUS) && p->in.left->in.op == REG && p->in.right->in.op==ICON)
		return( p->in.left->tn.rval );
    /*
     *	An OREG is a base register only if its register really holds the
     *	pointer.  When the variable was spilled, its OREG is STKREG-relative
     *	-- EBP plus a displacement -- and that is the *slot*, not the value
     *	in it.  Returning STKREG here made "q[j]" with a spilled q into
     *	"b^-16(%ebp)[%esi]": the frame slot used as an address base.
     *	Refusing it forces the pointer to be loaded into a real register,
     *	which is what the register-resident case already does by accident
     *	of allocation.
     */
    /*
     *	A register-held OREG is a base register only when it IS a register
     *	-- no displacement and no symbol.
     *
     *	An OREG means "the memory at (reg + disp)", so its VALUE is in
     *	memory.  Handing `reg' back as a base discards that fetch.  For a
     *	plain pointer the two coincide (disp 0, the value is in reg), which
     *	is why this arm existed at all; for anything with a displacement
     *	they do not.
     *
     *	Measured, with a register parameter:
     *
     *	    f(gp) register struct s *gp; { ... gp->p[i] = 0; }
     *
     *	`gp->p' folds to OREG{reg=edi, disp=8}, this arm answered "edi",
     *	and oreg2/makeor2 built a doubly indexed OREG whose base was the
     *	STRUCTURE rather than the member:
     *
     *	    movl $0, l^8(%edi)[%esi]      *(gp + 8 + i), not *(gp->p + i)
     *
     *	which writes into the structure.  Refusing it leaves the tree as
     *	UNARY MUL(PLUS(...)), which the normal paths generate by loading
     *	the pointer into a register -- one extra instruction, and correct.
     *	That is the same trade the NAME arm below already makes, and for
     *	the same reason.
     *
     *	The VAX's base() carries the identical arm and the identical bug;
     *	it is NOT fixed here, deliberately -- see CCOMPILER.md, "Open
     *	toolchain questions", which is where the VAX's copy of a fixed
     *	i386 rule is recorded rather than silently diverged.
     */
    if( o==OREG && !R2TEST(p->tn.rval) && p->tn.rval != STKREG &&
	p->tn.lval == 0 && p->in.name[0]=='\0' &&
	(p->in.type==INT || p->in.type==UNSIGNED || ISPTR(p->in.type)) )
		return( p->tn.rval + 0200*1 );
	/*
	 *	A NAME is NOT usable as an address base here, and this cost the
	 *	kernel its page tables.
	 *
	 *	On the VAX, `base()' answers 100 + 0200*1 for a NAME, and the
	 *	1 becomes R2UPK3's low bit, which adrput turns into a leading
	 *	'*':
	 *
	 *		int *gp;  gp[k]	->	movl	*_gp[r0],r0
	 *		int arr[]; arr[k] ->	movl	_arr[r0],r0
	 *
	 *	The difference is that `arr' arrives as an ICON with a name
	 *	(the first arm of this function, flags 0) while `gp' arrives as
	 *	a NAME (flags 1, meaning "dereference the symbol").  The VAX
	 *	can say that in one instruction.
	 *
	 *	AT&T syntax cannot: there is no '*' prefix on a memory operand,
	 *	so the port's adrput dropped the flag when it was rewritten and
	 *	the indirection went with it.  `gp[k]' then read at &gp + 4k --
	 *	the pointer variable's own address -- instead of through the
	 *	pointer.  The kernel read its page directory that way and got
	 *	zeroes; a boot check now asks the question directly.
	 *
	 *	Refusing the base leaves the tree as UNARY MUL(PLUS(...)), which
	 *	the normal paths generate by loading the pointer into a
	 *	register.  One extra instruction, and correct.
	 */
	if( o==NAME ) return( -1 );
	return( -1 );
	}

offset( p, tyl ) register NODE *p; int tyl; {

	if( tyl==1 &&
	    p->in.op==REG &&
	    (p->in.type==INT || p->in.type==UNSIGNED) )
		return( p->tn.rval );
	if( p->in.op==LS &&
	    p->in.left->in.op==REG &&
	    (p->in.left->in.type==INT || p->in.left->in.type==UNSIGNED) &&
	    p->in.right->in.op==ICON &&
	    p->in.right->in.name[0]=='\0' &&
	    (1<<p->in.right->tn.lval)==tyl)
		return( p->in.left->tn.rval );
	if( tyl==2 &&
	    p->in.op==PLUS &&
	    (p->in.left->in.type==INT || p->in.left->in.type==UNSIGNED) &&
	    p->in.left->in.op==REG &&
	    p->in.right->in.op==REG &&
	    p->in.left->tn.rval==p->in.right->tn.rval )
		return( p->in.left->tn.rval );
	return( -1 );
	}

makeor2( p, q, b, o) register NODE *p, *q; register int b, o; {
	register NODE *t;
	NODE *f;

	p->in.op = OREG;
	f = p->in.left; 	/* have to free this subtree later */

	/* init base */
	switch (q->in.op) {
		case ICON:
		case REG:
		case OREG:
		case NAME:
			t = q;
			break;

		case MINUS:
			q->in.right->tn.lval = -q->in.right->tn.lval;
		case PLUS:
			t = q->in.right;
			break;

		case UNARY MUL:
			t = q->in.left->in.left;
			break;

		default:
			cerror("illegal makeor2");
	}

	p->tn.lval = t->tn.lval;
#ifndef FLEXNAMES
	{
		register int i;
		for(i=0; i<NCHNAM; ++i)
			p->in.name[i] = t->in.name[i];
	}
#else
	p->in.name = t->in.name;
#endif

	/* init offset */
	p->tn.rval = R2PACK( (b & 0177), o, (b>>7) );

	tfree(f);
	return;
	}

canaddr( p ) NODE *p; {
	register int o = p->in.op;

	if( o==NAME || o==REG || o==ICON || o==OREG || (o==UNARY MUL && shumul(p->in.left)) ) return(1);
	return(0);
	}

#ifndef shltype
shltype( o, p ) register NODE *p; {
	return( o== REG || o == NAME || o == ICON || o == OREG || ( o==UNARY MUL && shumul(p->in.left)) );
	}
#endif

flshape( p ) NODE *p; {
	register int o = p->in.op;

	if( o==NAME || o==REG || o==ICON || o==OREG || (o==UNARY MUL && shumul(p->in.left)) ) return(1);
	return(0);
	}

/* INTEMP shapes must not contain any temporary registers */
shtemp( p ) register NODE *p; {
	int r;

	if( p->in.op == STARG ) p = p->in.left;

	switch (p->in.op) {
	case REG:
		return( !istreg(p->tn.rval) );
	case OREG:
		r = p->tn.rval;
		if( R2TEST(r) ) {
			if( istreg(R2UPK1(r)) )
				return(0);
			r = R2UPK2(r);
			}
		return( !istreg(r) );
	case UNARY MUL:
		p = p->in.left;
		return( p->in.op != UNARY MUL && shtemp(p) );
		}

	if( optype( p->in.op ) != LTYPE ) return(0);
	return(1);
	}

shumul( p ) register NODE *p; {
	register int o;
	extern int xdebug;

	if (xdebug) {
		 printf("\nshumul:op=%d,lop=%d,rop=%d", p->in.op, p->in.left->in.op, p->in.right->in.op);
		printf(" prname=%s,plty=%d, prlval=%D\n", p->in.right->in.name, p->in.left->in.type, p->in.right->tn.lval);
		}

	o = p->in.op;
	/*
	 *	A dereference is a single memory operand only when the
	 *	address is a literal: i386 cannot say "the word at the
	 *	address held in this memory word" in one operand, so a
	 *	pointer kept in a NAME or an OREG has to be loaded into a
	 *	register first and the node is not a simple memory shape.
	 */
	if( o == ICON && p->in.type != PTR+DOUBLE )
		return( STARNM );
	/*
	 *	... and an OREG is one dereference ALREADY.
	 *
	 *		OREG l^_names[%edi]  means  *(_names + 4k)
	 *
	 *	so it holds the value, not the address of the value.  Another
	 *	U* on top of it -- `names[k][0]' -- therefore needs the OREG
	 *	loaded into a register first, exactly like a pointer kept in a
	 *	NAME.  Without that, the outer dereference is emitted as the
	 *	OREG itself and the program reads the POINTER's own bytes:
	 *
	 *		char *names[5];
	 *		names[k][0]  ->  movsbl l^_names[%edi],%eax
	 *
	 *	which is the bug cgtest found.  `names[k]' on its own is
	 *	unaffected -- the rewrite of U*(_names + 4k) into the OREG
	 *	consumed that dereference, so no U* is left above it.
	 *
	 *	Upstream returns 0 here too; this branch was added by
	 *	005ec82a along with a dozen unrelated fixes and nothing in
	 *	that message asks for it.
	 */
	if( o == OREG && R2TEST(p->tn.rval) && p->in.type != PTR+DOUBLE )
		return( 0 );

	return( 0 );
	}

special( p, shape ) register NODE *p; {
	if( shape==SIREG && p->in.op == OREG && R2TEST(p->tn.rval) ) return(1);
	else return(0);
}

adrcon( val ) CONSZ val; {
	printf(ACONFMT, val);
	}

conput( p ) register NODE *p; {
	switch( p->in.op ){

	case ICON:
		acon( p );
		return;

	case REG:
		putstr(rname(p->tn.rval));
		return;

	default:
		cerror( "illegal conput" );
		}
	}

/*ARGSUSED*/
insput( p ) NODE *p; {
	cerror( "insput" );
	}

/*
 * Output the address of the second item in the
 * pair pointed to by p.
 */
upput(p, size)
	register NODE *p;
{
	CONSZ save;

	if (p->in.op == FLD)
		p = p->in.left;
	switch (p->in.op) {

	case NAME:
	case OREG:
		save = p->tn.lval;
		p->tn.lval += size/SZCHAR;
		adrput(p);
		p->tn.lval = save;
		break;

	case REG:
		/*
		 *	A float or double "in a register" is really the frame
		 *	slot adrput() names, so its upper half is the second
		 *	dword of that slot.  Answering rname(r+1) here is the
		 *	VAX register-pair model, and prints an integer register
		 *	that has nothing to do with the value -- see
		 *	fpregaddr_hi().
		 */
		if ((p->in.type == FLOAT || p->in.type == DOUBLE)
		    && size == SZLONG) {
			putstr(fpregaddr_hi(p->tn.rval));
			break;
		}
		if (size == SZLONG) {
			putstr(rname(p->tn.rval+1));
			break;
		}
		/* fall thru... */

	default:
		cerror("illegal upper address op %s size %d",
		    opst[p->tn.op], size);
		/*NOTREACHED*/
	}
}


/*
 *	Where a float or double "register" actually lives.
 *
 *	The x87 keeps values on its own stack, but PCC's model hands out
 *	integer register numbers.  Rather than simulate the x87 stack, every
 *	such register is given a fixed slot in the caller's frame; the
 *	machine code loads and stores through memory, which is exactly what
 *	x87 arithmetic instructions can address.
 *
 *	FPREG_BASE is below the automatics the prologue reserves and
 *	FPREG_MAX slots of 8 bytes each must fit in bfcode()'s frame.
 */
#define FPREG_BASE	64
#define FPREG_MAX	8

/*
 *	Is this operand a memory location rather than a register or an
 *	immediate?  i386 cannot move memory to memory, so a few places have
 *	to know.
 */
int
isfpnode(p)
	NODE *p;
{
	return (p && (p->in.type == FLOAT || p->in.type == DOUBLE));
}

/*
 *	The condition code to branch on, for a comparison that may be floating.
 *
 *	An x87 comparison reports through the x87 status word, and `fstsw' +
 *	`sahf' copy into CF, PF and ZF only -- SF becomes the x87 BUSY bit and
 *	OF is untouched.  So `jl'/`jle'/`jge'/`jg' are meaningless after one,
 *	and a float comparison must branch unsigned: `fstsw' sets CF when the
 *	first operand is less.  macdefs.h carries the long version.
 *
 *	TWO CALLERS, which is why this is a function and not a local rule.
 *	local2.c's template walker reaches it through 'P', and mip/reader.c's
 *	fast path for `x < 0' calls cbgen() directly -- so the walker's remap
 *	never ran for the most common floating comparison there is.
 */
int
ccfp(o, p)
	int o;
	NODE *p;
{
	if (p && (isfpnode(p->in.left) || isfpnode(p->in.right))) {
		switch (o) {
		case LT: return ULT;
		case LE: return ULE;
		case GT: return UGT;
		case GE: return UGE;
		}
	}
	return o;
}

ismem(p)
	NODE *p;
{
	switch (p->in.op) {
	case NAME:
	case OREG:
		return (1);
	case UNARY MUL:
		return (1);
	case REG:
		return (p->in.type == FLOAT || p->in.type == DOUBLE);
	}
	return (0);
}

char *
fpreg_cw()
{
	return ("-128(%ebp)");
}

char *fpregaddr(r) int r;
{
	static char buf[32];

	if (r < 0 || r >= FPREG_MAX)
		cerror("float register %d out of range", r);
	(void) sprintf(buf, "-%d(%%ebp)", FPREG_BASE + 8 * r);
	return (buf);
}

/*
 *	The UPPER half of a float or double register -- the second dword of
 *	the frame slot fpregaddr() names.
 *
 *	This exists because upput() used to answer "register r+1" for the
 *	upper half, which is the VAX's register-PAIR model: a double there
 *	lives in r0/r1, and the next register genuinely holds the high word.
 *	On this machine a double never lives in a register at all -- adrput()
 *	gives every float and double register a frame slot -- so r+1 named an
 *	unrelated INTEGER register and the upper half of a double argument
 *	was whatever happened to be in it.
 *
 *	Measured, in gstab:  d = gscale((double)b)  came out as
 *
 *		pushl	%edx		; "the upper half"
 *		pushl	-64(%ebp)	; the lower half, which was right
 *
 *	so gscale() built a double out of a live value and %edx, the test
 *	printed 0 where it wanted 2, and nothing else in the tree passed a
 *	double to a function often enough for anyone to see it.
 */
char *fpregaddr_hi(r) int r;
{
	static char buf[32];

	if (r < 0 || r >= FPREG_MAX)
		cerror("float register %d out of range", r);
	(void) sprintf(buf, "-%d(%%ebp)", FPREG_BASE + 8 * r - 4);
	return (buf);
}

adrput( p ) register NODE *p; {
	register int r;
	/* output an address, with offsets, from p */

	if( p->in.op == FLD ){
		p = p->in.left;
		}
	switch( p->in.op ){

	case NAME:
		acon( p );
		return;

	case ICON:
		/* addressable value of the constant */
		putchar('$');
		acon( p );
		return;

	case REG:
		/*
		 *	x87 instructions address memory, never the general
		 *	registers: "fstps %eax" is not an instruction.  So a
		 *	float or double that PCC has placed in a register is
		 *	given a frame slot instead, and the error says so if
		 *	we ever run off the end of the reserved area.
		 */
		if (p->in.type == FLOAT || p->in.type == DOUBLE) {
			putstr(fpregaddr(p->tn.rval));
			return;
		}
		putstr(rname(p->tn.rval));
		return;

	case OREG:
		r = p->tn.rval;
		if( R2TEST(r) ){ /* double indexing */
			/*
			 *	expr(%base)[%index].  The index register holds an
			 *	element number, not a byte offset, so the size
			 *	prefix tells the assembler how to scale it --
			 *	B^, W^ or L^.  The Tahoe '*' flag has no AT&T
			 *	equivalent and is not emitted.
			 */
			switch( p->in.type ){
			case CHAR:
			case UCHAR:	putstr("b^"); break;
			case SHORT:
			case USHORT:	putstr("w^"); break;
			default:	putstr("l^"); break;
			}
			if( p->tn.lval != 0 || p->in.name[0] != '\0' ) acon(p);
			if( R2UPK1(r) != 100) printf( "(%s)", rname(R2UPK1(r)) );
			printf( "[%s]", rname(R2UPK2(r)) );
			return;
			}
		/* offsets now FP-relative via STKREG=EBP in macdefs.h */

		if( p->tn.lval != 0 || p->in.name[0] != '\0') acon( p );
		printf( "(%s)", rname(r) );
		return;

	case UNARY MUL:
		/* STARNM or STARREG found.
		 *
		 * Tahoe writes "*(addr)" for an indirection; AT&T i386 has
		 * no such prefix -- a memory operand *is* the thing at that
		 * address.  A register on the other hand has to be wrapped
		 * in parentheses to mean the same thing. */
		switch( p->in.left->in.op ){
		case REG:		/* *r  ->  (%r) */
			putchar('(');
			adrput( p->in.left);
			putchar(')');
			break;
		case ICON:		/* *addr  ->  addr */
			acon( p->in.left );
			break;
		default:
			/*
			 *	The left side is already an address -- a
			 *	computed element address such as _a(,%eax,4),
			 *	or a pointer that pass 2 has materialised
			 *	into a register.  Either way the memory
			 *	operand is the value.
			 */
			adrput( p->in.left);
			break;
		}
		return;

	default:
		cerror( "illegal address, op %s(%d) type %d", opst[p->in.op],
		    p->in.op, p->in.type );
		return;

		}

	}

acon( p ) register NODE *p; { /* print out a constant */

	if( p->in.name[0] == '\0' )
		printf( CONFMT, p->tn.lval);
	else {
#ifndef FLEXNAMES
		printf( "%.8s", p->in.name );
#else
		putstr( p->in.name );
#endif
		if( p->tn.lval != 0 ) {
			putchar( '+' );
			printf( CONFMT, p->tn.lval );
			}
		}
	}

genscall( p, cookie ) register NODE *p; {
	/* structure valued call */
	return( gencall( p, cookie ) );
	}

genfcall( p, cookie ) register NODE *p; {
	register NODE *p1;
	register int m;
	static char *funcops[6] = {
		"sin", "cos", "sqrt", "exp", "log", "atan"
	};

	/* generate function opcodes */
	if(p->in.op==UNARY FORTCALL && p->in.type==FLOAT &&
	 (p1 = p->in.left)->in.op==ICON &&
	 p1->tn.lval==0 && p1->in.type==INCREF(FTN|FLOAT)) {
#ifdef FLEXNAMES
		p1->in.name++;
#else
		strcpy(p1->in.name, p1->in.name[1]);
#endif
		for(m=0; m<6; m++)
			if(!strcmp(p1->in.name, funcops[m]))
				break;
		if(m >= 6)
			uerror("no opcode for fortarn function %s", p1->in.name);
	} else
		uerror("illegal type of fortarn function");
	p1 = p->in.right;
	p->in.op = FORTCALL;
	if(!canaddr(p1))
		order( p1, INAREG|INBREG|SOREG|STARREG|STARNM );
	m = match( p, INTAREG|INTBREG );
	return(m != MDONE);
}

/* tbl */
int gc_numbytes;
/* tbl */

/*ARGSUSED*/
gencall( p, cookie ) register NODE *p; {
	/* generate the call given by p */
	register NODE *p1, *ptemp;
	register int temp, temp1;
	register int m;

	if( p->in.right ) temp = argsize( p->in.right );
	else temp = 0;

	/*
	 *	temp1 is the whole frame: the arguments, plus the space a
	 *	structure return needs if that is larger.
	 *
	 *	It has to start as temp.  The STCALL branch below used to be
	 *	the only assignment, so for a plain CALL -- which is most
	 *	calls -- temp1 was whatever the register held, and the
	 *	SETOFF() after it rounded that garbage.  Nothing noticed
	 *	because gc_numbytes took its value from temp instead, and
	 *	that is the second half of the same bug: see below.
	 */
	temp1 = temp;

	if( p->in.op == STCALL || p->in.op == UNARY STCALL ){
		/* set aside room for structure return */

		if( p->stn.stsize > temp ) temp1 = p->stn.stsize;
		}

	if( temp > maxargs ) maxargs = temp;
	SETOFF(temp1,4);

	if( p->in.right ){ /* make temp node, put offset in, and generate args */
		ptemp = talloc();
		ptemp->in.op = OREG;
		ptemp->tn.lval = -1;
		ptemp->tn.rval = SP;
#ifndef FLEXNAMES
		ptemp->in.name[0] = '\0';
#else
		ptemp->in.name = "";
#endif
		ptemp->in.rall = NOPREF;
		ptemp->in.su = 0;
		genargs( p->in.right, ptemp );
		ptemp->in.op = FREE;
		}

	p1 = p->in.left;
	if( p1->in.op != ICON ){
		if( p1->in.op != REG ){
			if( p1->in.op != OREG || R2TEST(p1->tn.rval) ){
				if( p1->in.op != NAME ){
					order( p1, INAREG );
					}
				}
			}
		}

/* tbl
	setup gc_numbytes so reference to ZC works */

	/*
	 *	How many bytes the caller pops after the call.
	 *
	 *	gc_numbytes is read by the 'K' case to emit
	 *	`addl $gc_numbytes,%esp` -- i386 is caller-clean, so this must
	 *	equal the bytes the argument sequence actually PUSHED.  Two
	 *	amounts are wrong here, and both were measured in awk:
	 *
	 *	- `temp & 0x3ff' truncated the size to ten bits, so a call with
	 *	  1024 bytes of arguments popped a number chosen by the low ten
	 *	  bits.  Nothing in the tree makes a call that large, which is
	 *	  why it survived.
	 *
	 *	- temp1, which is max(arguments, stsize) for a struct-returning
	 *	  call.  That was right for the VAX, where the caller reserves
	 *	  the return area in its own frame and pops it.  THIS PORT DOES
	 *	  NOT: a struct return arrives as a POINTER IN %eax, which the
	 *	  caller copies out of into a compiler temporary.  Nothing is
	 *	  pushed for the return area, so popping stsize bytes takes
	 *	  back bytes that were never taken.
	 *
	 *	The result is %esp climbing by 4 at every struct-returning
	 *	call -- execute() is one, and awk calls it per field.  A
	 *	function whose frame is fully used has %esp sitting exactly at
	 *	its lowest local, so the climb does not stay harmless: it
	 *	moves %esp ONTO the frame, and the next `pushl' writes its
	 *	argument over a local.  That is how awk's `print' came to
	 *	overwrite the first four bytes of its own output buffer with
	 *	the address of that buffer, and printed it.
	 *
	 *	temp is the argument bytes alone and argsize() keeps it a
	 *	multiple of 4, so it is exactly what was pushed.
	 */
	gc_numbytes = temp;

	p->in.op = UNARY CALL;
	m = match( p, INTAREG|INTBREG );

	return(m != MDONE);
	}

/* tbl */
char *
ccbranches[] = {
	"e",
	"ne",
	"le",
	"l",
	"ge",
	"g",
	"be",
	"b",
	"ae",
	"a",
	};
/* tbl */

/*ARGSUSED*/
cbgen( o, lab, mode ) { /*   printf conditional and unconditional branches */

	if( o != 0 && ( o < EQ || o > UGT ) )
		cerror( "bad conditional branch: %s", opst[o] );
#ifdef FORT
	/*
	 *	PORT: `L%d' for f1, `LLB%d' for ccom.
	 *
	 *	The VAX's cbgen emits `jbr L%d', and the VAX has ONE label
	 *	namespace because its compiler emits both halves.  This port's C
	 *	compiler needs LLB -- `int L1;' is a legal C declaration and the
	 *	label would collide with it -- but f1's labels are pass 1's, and
	 *	pass 1 says `L%d' in two places that f1 cannot change:
	 *
	 *		fort.h's label(n)   "L%d:"      FLABEL
	 *		i386.c:1207         "jmp	L%d"   literal prologue text
	 *
	 *	So a FORT build must speak L, or every jump f1 emits points at a
	 *	symbol nobody defines.  The label NUMBERS still come from pass 1
	 *	in the token stream (REST(x)), so the two agree on more than the
	 *	spelling -- they agree on which label.
	 */
	printf( "	j%s	L%d\n", o == 0 ? "mp" : ccbranches[o-EQ], lab );
#else
	printf( "	j%s	LLB%d\n", o == 0 ? "mp" : ccbranches[o-EQ], lab );
#endif
	}

nextcook( p, cookie ) NODE *p; {
	/* we have failed to match p with cookie; try another */
	if( cookie == FORREW ) return( 0 );  /* hopeless! */
	if( !(cookie&(INTAREG|INTBREG)) ) return( INTAREG|INTBREG );
	if( !(cookie&INTEMP) && asgop(p->in.op) ) return( INTEMP|INAREG|INTAREG|INTBREG|INBREG );
	return( FORREW );
	}

/*ARGSUSED*/
lastchance( p, cook ) NODE *p; {
	/* forget it! */
	return(0);
	}

optim2( p ) register NODE *p; {
	/* do local tree transformations and optimizations */

	int o;
	int i, mask;
	register NODE *l, *r;

	switch( o = p->in.op ) {

	case ASG PLUS:
	case ASG MINUS:
	case ASG MUL:
	case ASG OR:
		/* simple ASG OPSIMP -- reduce range of constant rhs */
		l = p->in.left;
		r = p->in.right;
		if( tlen(l) < SZINT/SZCHAR &&
		    r->in.op==ICON && r->in.name[0]==0 ){
			mask = MASKFOR(tlen(l) * SZCHAR);
			if( r->tn.lval & (mask & ~(mask >> 1)) )
				r->tn.lval |= ~mask;
			else
				r->tn.lval &= mask;
			}
		break;

	case AND:
	case ASG AND:
		r = p->in.right;
		if( r->in.op==ICON && r->in.name[0]==0 ) {
			/* check for degenerate operations */
			l = p->in.left;
			mask = MASKFOR(tlen(l) * SZCHAR);
			if( o == ASG AND || ISUNSIGNED(r->in.type) ) {
				i = r->tn.lval & mask;
				if( i == mask ) {
					/* redundant mask */
					r->in.op = FREE;
					ncopy(p, l);
					l->in.op = FREE;
					break;
					}
				else if( i == 0 )
					/* all bits masked off */
					goto zero;
				r->tn.lval = i;
				if( tlen(l) < SZINT/SZCHAR ){
					/* sign extend */
					if( r->tn.lval & (mask & ~(mask >> 1)) )
						r->tn.lval |= ~mask;
					else
						r->tn.lval &= mask;
					}
				}
			else if( r->tn.lval == mask &&
				 tlen(l) < SZINT/SZCHAR ) {
				/* use movz instead of and */
				r->in.op = SCONV;
				r->in.left = l;
				r->in.right = 0;
				r->in.type = ENUNSIGN(l->in.type);
				r->in.su = l->in.su > 1 ? l->in.su : 1;
				ncopy(p, r);
				p->in.left = r;
				p->in.type = INT;
				}
			}
		break;

	case SCONV:
		l = p->in.left;
		if( p->in.type == FLOAT || p->in.type == DOUBLE ||
		    l->in.type == FLOAT || l->in.type == DOUBLE )
			return;
		if( l->in.op == PCONV )
			return;
		if( (l->in.op == CALL || l->in.op == UNARY CALL) &&
		    l->in.type != INT && l->in.type != UNSIGNED )
			return;

		/* Only trust it to get it right if the size is the same */
		if( tlen(p) != tlen(l) )
			return;

		/* clobber conversion */
		if( l->in.op != FLD )
			l->in.type = p->in.type;
		ncopy( p, l );
		l->in.op = FREE;

		break;

	case ASSIGN:
		/*
		 * Conversions are equivalent to assignments;
		 * when the two operations are combined,
		 * we can sometimes zap the conversion.
		 */
		r = p->in.right;
		l = p->in.left;
		if ( r->in.op == SCONV &&
		     !mixtypes(l, r) &&
		     l->in.op != FLD &&
		     tlen(l) == tlen(r) ) {
				p->in.right = r->in.left;
				r->in.op = FREE;
			}
		break;

	case ULE:
	case ULT:
	case UGE:
	case UGT:
		p->in.op -= (UGE-GE);
		if( degenerate(p) )
			break;
		p->in.op += (UGE-GE);
		break;

	case EQ:
	case NE:
	case LE:
	case LT:
	case GE:
	case GT:
		if( p->in.left->in.op == SCONV &&
		    p->in.right->in.op == SCONV ) {
			l = p->in.left;
			r = p->in.right;
			if( l->in.type == DOUBLE &&
			    l->in.left->in.type == FLOAT &&
			    r->in.left->in.type == FLOAT ) {
				/* nuke the conversions */
				p->in.left = l->in.left;
				p->in.right = r->in.left;
				l->in.op = FREE;
				r->in.op = FREE;
				}
			/* more? */
			}
		(void) degenerate(p);
		break;

	case DIV:
		if( p->in.right->in.op == ICON &&
		    p->in.right->tn.name[0] == '\0' &&
		    ISUNSIGNED(p->in.right->in.type) &&
		    (unsigned) p->in.right->tn.lval >= 0x80000000 ) {
			/* easy to do here, harder to do in zzzcode() */
			p->in.op = UGE;
			break;
			}
	case MOD:
	case ASG DIV:
	case ASG MOD:
		/*
		 * optimize DIV and MOD
		 *
		 * basically we spot UCHAR and USHORT and try to do them
		 * as signed ints...  this may need tuning for the tahoe.
		 */
		if( degenerate(p) )
			break;
		l = p->in.left;
		r = p->in.right;
		if( !ISUNSIGNED(r->in.type) ||
		    tlen(l) >= SZINT/SZCHAR ||
		    !(tlen(r) < SZINT/SZCHAR ||
		      (r->in.op == ICON && r->tn.name[0] == '\0')) )
			break;
		if( r->in.op == ICON )
			r->tn.type = INT;
		else {
			NODE *t = talloc();
			t->in.left = r;
			r = t;
			r->in.op = SCONV;
			r->in.type = INT;
			r->in.right = 0;
			p->in.right = r;
			}
		if( o == DIV || o == MOD ) {
			NODE *t = talloc();
			t->in.left = l;
			l = t;
			l->in.op = SCONV;
			l->in.type = INT;
			l->in.right = 0;
			p->in.left = l;
			}
		/* handle asgops in table */
		break;

	case RS:
	case ASG RS:
	case LS:
	case ASG LS:
		/* pick up degenerate shifts */
		l = p->in.left;
		r = p->in.right;
		if( !(r->in.op == ICON && r->tn.name[0] == '\0') )
			break;
		i = r->tn.lval;
		if( i < 0 )
			/* front end 'fixes' this? */
			if( o == LS || o == ASG LS )
				o += (RS-LS);
			else
				o += (LS-RS);
		if( (o == RS || o == ASG RS) &&
		    !ISUNSIGNED(l->in.type) )
			/* can't optimize signed right shifts */
			break;
		if( o == LS ) {
			if( i < SZINT )
				break;
			}
		else {
			if( i < tlen(l) * SZCHAR )
				break;
			}
	zero:
		if( !asgop( o ) )
			if( tshape(l, SAREG|SNAME|SCON|SOREG|STARNM) ) {
				/* no side effects */
				tfree(l);
				ncopy(p, r);
				r->in.op = FREE;
				p->tn.lval = 0;
				}
			else {
				p->in.op = COMOP;
				r->tn.lval = 0;
				}
		else {
			p->in.op = ASSIGN;
			r->tn.lval = 0;
			}
		break;
		}
	}

degenerate(p) register NODE *p; {
	int o;
	int result, i;
	int lower, upper;
	register NODE *l, *r;

	/*
	 * try to keep degenerate comparisons with constants
	 * out of the table.
	 */
	r = p->in.right;
	l = p->in.left;
	if( r->in.op != ICON ||
	    r->tn.name[0] != '\0' ||
	    tlen(l) >= tlen(r) )
		return (0);
	switch( l->in.type ) {
	case CHAR:
		lower = -(1 << SZCHAR - 1);
		upper = (1 << SZCHAR - 1) - 1;
		break;
	case UCHAR:
		lower = 0;
		upper = (1 << SZCHAR) - 1;
		break;
	case SHORT:
		lower = -(1 << SZSHORT - 1);
		upper = (1 << SZSHORT - 1) - 1;
		break;
	case USHORT:
		lower = 0;
		upper = (1 << SZSHORT) - 1;
		break;
	default:
		cerror("unsupported type in degenerate()");
		}
	i = r->tn.lval;
	switch( o = p->in.op ) {
	case DIV:
	case ASG DIV:
	case MOD:
	case ASG MOD:
		/* DIV and MOD work like EQ */
	case EQ:
	case NE:
		if( lower == 0 && (unsigned) i > upper )
			result = o == NE;
		else if( i < lower || i > upper )
			result = o == NE;
		else
			return (0);
		break;
	case LT:
	case GE:
		if( lower == 0 && (unsigned) i > upper )
			result = o == LT;
		else if( i <= lower )
			result = o != LT;
		else if( i > upper )
			result = o == LT;
		else
			return (0);
		break;
	case LE:
	case GT:
		if( lower == 0 && (unsigned) i >= upper )
			result = o == LE;
		else if( i < lower )
			result = o != LE;
		else if( i >= upper )
			result = o == LE;
		else
			return (0);
		break;
	default:
		cerror("unknown op in degenerate()");
		}
		
	if( o == MOD || o == ASG MOD ) {
		r->in.op = FREE;
		ncopy(p, l);
		l->in.op = FREE;
		}
	else if( o != ASG DIV && tshape(l, SAREG|SNAME|SCON|SOREG|STARNM) ) {
		/* no side effects */
		tfree(l);
		ncopy(p, r);
		r->in.op = FREE;
		p->tn.lval = result;
		}
	else {
		if( o == ASG DIV )
			p->in.op = ASSIGN;
		else {
			p->in.op = COMOP;
			r->tn.type = INT;
			}
		r->tn.lval = result;
		}
	if( logop(o) )
		p->in.type = INT;

	return (1);
	}

struct functbl {
	int fop;
	TWORD ftype;
	char *func;
	} opfunc[] = {
	DIV,		TANY,	"udiv",
	MOD,		TANY,	"urem",
	ASG DIV,	TANY,	"audiv",
	ASG MOD,	TANY,	"aurem",
	0,	0,	0 };

hardops(p)  register NODE *p; {
	/* change hard to do operators into function calls.  */
	register NODE *q;
	register struct functbl *f;
	register o;
	NODE *old,*temp;

	o = p->in.op;
	if( ! (optype(o)==BITYPE &&
	       (ISUNSIGNED(p->in.left->in.type) ||
		ISUNSIGNED(p->in.right->in.type))) )
		return;

	for( f=opfunc; f->fop; f++ ) {
		if( o==f->fop ) goto convert;
		}
	return;

	convert:
	if( p->in.right->in.op == ICON && p->in.right->tn.name[0] == '\0' )
		/* 'J' in zzzcode() -- assumes DIV or MOD operations */
		/* save a subroutine call -- use at most 5 instructions */
		return;
	if( tlen(p->in.left) < SZINT/SZCHAR && tlen(p->in.right) < SZINT/SZCHAR )
		/* optim2() will modify the op into an ordinary int op */
		return;
	if( asgop( o ) ) {
		old = NIL;
		switch( p->in.left->in.op ){
		case FLD:
			q = p->in.left->in.left;
			/*
			 * rewrite (lval.fld /= rval); as
			 *  ((*temp).fld = udiv((*(temp = &lval)).fld,rval));
			 * else the compiler will evaluate lval twice.
			 */
			if( q->in.op == UNARY MUL ){
				/* first allocate a temp storage */
				temp = talloc();
				temp->in.op = OREG;
				temp->tn.rval = TMPREG;
				temp->tn.lval = BITOOR(freetemp(1));
				temp->in.type = INCREF(p->in.type);
#ifdef FLEXNAMES
				temp->in.name = "";
#else
				temp->in.name[0] = '\0';
#endif
				old = q->in.left;
				q->in.left = temp;
			}
			/* fall thru ... */

		case REG:
		case NAME:
		case OREG:
			/* change ASG OP to a simple OP */
			q = talloc();
			q->in.op = NOASG p->in.op;
			q->in.rall = NOPREF;
			q->in.type = p->in.type;
			q->in.left = tcopy(p->in.left);
			q->in.right = p->in.right;
			p->in.op = ASSIGN;
			p->in.right = q;
			p = q;
			f -= 2; /* Note: this depends on the table order */
			/* on the right side only - replace *temp with
			 *(temp = &lval), build the assignment node */
			if( old ){
				temp = q->in.left->in.left; /* the "*" node */
				q = talloc();
				q->in.op = ASSIGN;
				q->in.left = temp->in.left;
				q->in.right = old;
				q->in.type = old->in.type;
#ifdef FLEXNAMES
				q->in.name = "";
#else
				q->in.name[0] = '\0';
#endif
				temp->in.left = q;
			}
			break;

		case UNARY MUL:
			/* avoid doing side effects twice */
			q = p->in.left;
			p->in.left = q->in.left;
			q->in.op = FREE;
			break;

		default:
			cerror( "hardops: can't compute & LHS" );
			}
		}

	/* build comma op for args to function */
	q = talloc();
	q->in.op = CM;
	q->in.rall = NOPREF;
	q->in.type = INT;
	q->in.left = p->in.left;
	q->in.right = p->in.right;
	p->in.op = CALL;
	p->in.right = q;

	/* put function name in left node of call */
	p->in.left = q = talloc();
	q->in.op = ICON;
	q->in.rall = NOPREF;
	q->in.type = INCREF( FTN + p->in.type );
#ifndef FLEXNAMES
	strcpy( q->in.name, f->func );
#else
	q->in.name = f->func;
#endif
	q->tn.lval = 0;
	q->tn.rval = 0;

	}

zappost(p) NODE *p; {
	/* look for ++ and -- operators and remove them */

	register int o, ty;
	register NODE *q;
	o = p->in.op;
	ty = optype( o );

	switch( o ){

	case INCR:
	case DECR:
			q = p->in.left;
			p->in.right->in.op = FREE;  /* zap constant */
			ncopy( p, q );
			q->in.op = FREE;
			return;

		}

	if( ty == BITYPE ) zappost( p->in.right );
	if( ty != LTYPE ) zappost( p->in.left );
}

fixpre(p) NODE *p; {

	register int o, ty;
	o = p->in.op;
	ty = optype( o );

	switch( o ){

	case ASG PLUS:
			p->in.op = PLUS;
			break;
	case ASG MINUS:
			p->in.op = MINUS;
			break;
		}

	if( ty == BITYPE ) fixpre( p->in.right );
	if( ty != LTYPE ) fixpre( p->in.left );
}

/*ARGSUSED*/
NODE * addroreg(l) NODE *l;
				/* OREG was built in clocal()
				 * for an auto or formal parameter
				 * now its address is being taken
				 * local code must unwind it
				 * back to PLUS/MINUS REG ICON
				 * according to local conventions
				 */
{
	cerror("address of OREG taken");
	/*NOTREACHED*/
}

# ifndef ONEPASS
main( argc, argv ) char *argv[]; {
	return( mainp2( argc, argv ) );
	}
# endif

strip(p) register NODE *p; {
	NODE *q;

	/* strip nodes off the top when no side effects occur */
	for( ; ; ) {
		switch( p->in.op ) {
		case SCONV:			/* remove lint tidbits */
			q = p->in.left;
			ncopy( p, q );
			q->in.op = FREE;
			break;
		/* could probably add a few more here */
		default:
			return;
			}
		}
	}

myreader(p) register NODE *p; {
	strip( p );		/* strip off operations with no side effects */
	canon( p );		/* expands r-vals for fields */
	walkf( p, hardops );	/* convert ops to function calls */
	walkf( p, optim2 );
	}
