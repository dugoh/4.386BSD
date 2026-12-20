#ifndef lint
static char sccsid[] = "@(#)order.c	1.7 (Berkeley) 5/31/88";
#endif

# include "pass2.h"

int maxargs = { -1 };

/*ARGSUSED*/
stoasg( p, o ) NODE *p; {
	/* should the assignment op p be stored,
	   given that it lies as the right operand of o
	   (or the left, if o==UNARY MUL) */
	}

deltest( p ) register NODE *p; {
	/* should we delay the INCR or DECR operation p */
	p = p->in.left;
	return( p->in.op == REG || p->in.op == NAME || p->in.op == OREG );
	}

/*ARGSUSED*/
autoincr( p ) NODE *p; {

	return(0);
	}

mkadrs(p) register NODE *p; {
	register int o;

	o = p->in.op;

	if( asgop(o) ){
		if( p->in.left->in.su >= p->in.right->in.su ){
			if( p->in.left->in.op == UNARY MUL ){
				SETSTO( p->in.left->in.left, INTEMP );
				}
			else if( p->in.left->in.op == FLD && p->in.left->in.left->in.op == UNARY MUL ){
				SETSTO( p->in.left->in.left->in.left, INTEMP );
				}
			else { /* should be only structure assignment */
				SETSTO( p->in.left, INTEMP );
				}
			}
		else SETSTO( p->in.right, INTEMP );
		}
	else {
		if( p->in.left->in.su > p->in.right->in.su ){
			SETSTO( p->in.left, INTEMP );
			}
		else {
			SETSTO( p->in.right, INTEMP );
			}
		}
	}

/*ARGSUSED*/
notoff( t, r, off, cp) TWORD t; CONSZ off; char *cp; {
	/* is it legal to make an OREG or NAME entry which has an
	/* offset of off, (from a register of r), if the
	/* resulting thing had type t */

	return(0);  /* YES */
	}

# define max(x,y) ((x)<(y)?(y):(x))

sucomp( p ) register NODE *p; {

	/* set the su field in the node to the sethi-ullman
	   number, or local equivalent */

	register int o, ty, sul, sur, r;

	o = p->in.op;
	ty = optype( o );
	p->in.su = szty( p->in.type );   /* 2 for double, else 1 */;

	if( ty == LTYPE ){
		if( o == OREG ){
			r = p->tn.rval;
			/* oreg cost is (worst case) 1 + number of temp registers used */
			if( R2TEST(r) ){
				if( R2UPK1(r)!=100 && istreg(R2UPK1(r)) ) ++p->in.su;
				if( istreg(R2UPK2(r)) ) ++p->in.su;
				}
			else {
				if( istreg( r ) ) ++p->in.su;
				}
			}
		if( p->in.su == szty(p->in.type) &&
		   (p->in.op!=REG || !istreg(p->tn.rval)) &&
		   (p->in.type==INT ||
		    p->in.type==UNSIGNED ||
		    p->in.type==FLOAT ||
		    p->in.type==DOUBLE ||
		    ISPTR(p->in.type) ||
		    ISARY(p->in.type)) )
			p->in.su = 0;
		return;
		}

	else if( ty == UTYPE ){
		switch( o ) {
		case UNARY CALL:
		case UNARY STCALL:
			p->in.su = fregs;  /* all regs needed */
			return;

		default:
			p->in.su = p->in.left->in.su +
			(szty(p->in.type) >1 ? 2 : 0);
			return;
			}
		}


	/* If rhs needs n, lhs needs m, regular su computation */

	sul = p->in.left->in.su;
	sur = p->in.right->in.su;

	if( o == ASSIGN ){
		/* computed by doing right, then left (if not in mem), then doing it */
		p->in.su = max(sur,sul+1);
		return;
		}

	if( o == CALL || o == STCALL ){
		/* in effect, takes all free registers */
		p->in.su = fregs;
		return;
		}

	if( o == STASG ){
		/* right, then left */
		p->in.su = max( max( 1+sul, sur), fregs );
		return;
		}

	if( asgop(o) ){
		/* computed by doing right, doing left address, doing left, op, and store */
		if(optype(p->in.left->in.op) != LTYPE)
			sul++;
		/* ediv uses more regs */
		if(o==ASG DIV && p->in.left->in.type==UNSIGNED || o==ASG MOD){
			p->in.su = max(max(sul,(sul!=0)+2),sur+1);
			return;
			}
		p->in.su = max(sur,sul+1);
		return;
		}

	switch( o ){
	case ANDAND:
	case OROR:
	case QUEST:
	case COLON:
	case COMOP:
		p->in.su = max( max(sul,sur), 1);
		return;

	case PLUS:
	case MUL:
	case OR:
	case ER:
		/* commutative ops; put harder on left */
		if( p->in.right->in.su > p->in.left->in.su && !istnode(p->in.left) ){
			register NODE *temp;
			temp = p->in.left;
			p->in.left = p->in.right;
			p->in.right = temp;
			}
		break;
	case DIV:
		/* ediv uses more regs */
		if(p->in.left->in.type!=UNSIGNED)
			break;
	case MOD:
		p->in.su = max(max(sul,(sul!=0)+2),sur+1);
		return;
		}
	/* binary op, computed by left, then right, then do op */
	p->in.su = max(sul,szty(p->in.right->in.type)+sur);

	}

int radebug = 0;

rallo( p, down ) NODE *p; {
	/* do register allocation */
	register int o, down1, down2, ty;

	if( radebug ) printf( "rallo( %o, %d )\n", p, down );

	down2 = NOPREF;
	p->in.rall = down;
	down1 = ( down &= ~MUSTDO );

	ty = optype( o = p->in.op );
	switch( o ) {
	case ASSIGN:	
		down1 = NOPREF;
		down2 = down;
		break;

	case CALL:
	case STASG:
	case EQ:
	case NE:
	case GT:
	case GE:
	case LT:
	case LE:
	case NOT:
	case ANDAND:
	case OROR:
		down1 = NOPREF;
		break;

	case FORCE:	
		/*
		 *	FORCE is how a return value is asked for: the value
		 *	must end up in a known place.  R0 is that place, and
		 *	for a float or double it is the right one -- in this
		 *	port a floating-point "register" N is the x87 frame
		 *	slot at fpregaddr(N), so R0 means slot 0, which is
		 *	where every float template leaves its result and
		 *	where branch() loads st(0) from on the way out.
		 *	MUSTDO makes reclaim() move the value there when the
		 *	expression produced it elsewhere.
		 *
		 *	On the VAX this is also how a double reaches r0:r1,
		 *	so the same cookie serves both ports.  The i386
		 *	difference is only what "register 0" denotes, and
		 *	the i386 System V ABI wants a returned double in
		 *	st(0) -- see X86ABI.md.  An integer return is
		 *	unaffected: %eax is the same register either way.
		 */
		down1 = R0|MUSTDO;
		break;

		}

	if( ty != LTYPE ) rallo( p->in.left, down1 );
	if( ty == BITYPE ) rallo( p->in.right, down2 );

	}

offstar( p ) register NODE *p; {
	if( p->in.op == PLUS ) {
		if( p->in.left->in.su == fregs ) {
			order( p->in.left, INTAREG|INAREG );
			return;
		} else if( p->in.right->in.su == fregs ) {
			order( p->in.right, INTAREG|INAREG );
			return;
		}
		if( p->in.left->in.op==LS && 
		  (p->in.left->in.left->in.op!=REG || tlen(p->in.left->in.left)!=SZINT/SZCHAR ) ) {
			order( p->in.left->in.left, INTAREG|INAREG );
			return;
		}
		if( p->in.right->in.op==LS &&
		  (p->in.right->in.left->in.op!=REG || tlen(p->in.right->in.left)!=SZINT/SZCHAR ) ) {
			order( p->in.right->in.left, INTAREG|INAREG );
			return;
		}
		/*
		 *	A byte pointer plus an unscaled index.  This used to
		 *	force *both* operands into registers before the final
		 *	order() computed the sum -- so "s + j" cost three
		 *	registers (base, index, sum) where
		 *
		 *		movl	_s,%eax
		 *		addl	_j,%eax
		 *
		 *	costs one, because a memory operand adds directly.
		 *	That mattered: "if (s[j] != s2[j])" needs two such
		 *	addresses live at once, and the port has only three
		 *	scratch registers, so the third-and-fourth request
		 *	failed in allo() and the compiler looped forever
		 *	(see HISTORY, and CCOMPILER.md).
		 *
		 *	Leaving an addressable operand alone is safe here
		 *	because the fallthrough order() below computes the
		 *	sum into a register, and adrput() can print a NAME
		 *	or OREG as the addend.  The scaled case is handled
		 *	by the LS branches above, which do load the shifted
		 *	index.
		 */
		if( p->in.type == (PTR|CHAR) || p->in.type == (PTR|UCHAR) ) {
			if( canaddr( p->in.left ) && canaddr( p->in.right ) )
				;	/* both are memory operands: add directly */
			else if( p->in.left->in.op!=REG || tlen(p->in.left)!=SZINT/SZCHAR ) {
				order( p->in.left, INTAREG|INAREG );
				return;
			}
			else if( p->in.right->in.op!=REG || tlen(p->in.right)!=SZINT/SZCHAR ) {
				order(p->in.right, INTAREG|INAREG);
				return;
			}
		}
	}
	if( p->in.op == PLUS || p->in.op == MINUS ){
		if( p->in.right->in.op == ICON ){
			p = p->in.left;
			order( p , INTAREG|INAREG);
			return;
			}
		}

	if( p->in.op == UNARY MUL && !canaddr(p) ) {
		offstar( p->in.left );
		return;
	}

	order( p, INTAREG|INAREG );
	}

setincr( p ) register NODE *p; {
	p = p->in.left;
	if( p->in.op == UNARY MUL ){
		offstar( p->in.left );
		return( 1 );
		}
	return( 0 );
	}

setbin( p ) register NODE *p; {
	register int ro, rt;

	rt = p->in.right->in.type;
	ro = p->in.right->in.op;

	if( canaddr( p->in.left ) && !canaddr( p->in.right ) ) { /* address rhs */
		if( ro == UNARY MUL ) {
			offstar( p->in.right->in.left );
			return(1);
		} else {
			order( p->in.right, INAREG|INTAREG|SOREG );
			return(1);
		}
	}
	if( !istnode( p->in.left) ) { /* try putting LHS into a reg */
		order( p->in.left, INAREG|INTAREG|INBREG|INTBREG|SOREG );
		return(1);
		}
	else if( ro == UNARY MUL && rt != CHAR && rt != UCHAR ){
		offstar( p->in.right->in.left );
		return(1);
		}
	else if( rt == CHAR || rt == UCHAR || rt == SHORT || rt == USHORT || (ro != REG &&
			ro != NAME && ro != OREG && ro != ICON ) ){
		order( p->in.right, INAREG|INBREG );
		return(1);
		}
	return(0);
	}

/* VARARGS1 */
setstr( p ) register NODE *p; { /* structure assignment */
	register NODE *l, *r;

	/*
	 *	The destination is ordered before the source.  The VAX's copy
	 *	of this function does it the other way round, and on the VAX
	 *	either order works: fifteen registers, and ediv divides a pair
	 *	it names, so a source address left in r0 survives whatever the
	 *	destination's arithmetic does to the rest.
	 *
	 *	Here the destination address may need a division -- mkfs has
	 *	"buf[ino % INOPB(&fsun)] = ip->i_ic", and its iput() is where
	 *	this fault showed -- and divl divides EDX:EAX and nothing
	 *	else.  With the source ordered first it was materialised into
	 *	%eax, the destination's remainder took %eax and %edx for the
	 *	divide, and the copy then read the quotient as the source
	 *	address: rep movsl copied 128 bytes from address 0 and the
	 *	kernel trapped.  Ordering the destination first means the
	 *	division is over before the source address is computed.
	 */
	l = p->in.left;
	r = p->in.right;

	/*
	 *	A structure returned by a function is the one case that has to
	 *	be expanded before the destination.  The call wants a temporary
	 *	for its result and holds registers across it, so with the
	 *	destination already claiming one the allocator cannot find a
	 *	second: ifconfig's ns_addr() and route's inet_makeaddr() both
	 *	stopped the compiler with "register allocation error" when the
	 *	order below was applied to them unconditionally.
	 */
	if( r->in.op != REG &&
	    ( r->in.op == STCALL || r->in.op == UNARY STCALL ) ){
		order( r, INTAREG );
		return( 1 );
		}
	if( l->in.op != NAME && l->in.op != OREG ){
		if( l->in.op != UNARY MUL ) cerror( "bad setstr" );
		order( l->in.left, INTAREG );
		return( 1 );
		}
	if( r->in.op != REG ){
		order( r, INTAREG );
		return(1);
		}
	return( 0 );
	}

setasg( p ) register NODE *p; {
	/* setup for assignment operator */

	if( !canaddr(p->in.right) ) {
		if( p->in.right->in.op == UNARY MUL )
			offstar(p->in.right->in.left);
		else
			order( p->in.right, INAREG|INBREG|SOREG );
		return(1);
		}
	if( p->in.left->in.op == UNARY MUL ) {
		offstar( p->in.left->in.left );
		return(1);
		}
	if( p->in.left->in.op == FLD && p->in.left->in.left->in.op == UNARY MUL ){
		offstar( p->in.left->in.left->in.left );
		return(1);
		}
/* FLD patch */
	if( p->in.left->in.op == FLD && !(p->in.right->in.type==INT || p->in.right->in.type==UNSIGNED)) {
		order( p->in.right, INAREG);
		return(1);
		}
/* end of FLD patch */
	return(0);
	}

setasop( p ) register NODE *p; {
	/* setup for =ops */
	register int rt, ro;

	rt = p->in.right->in.type;
	ro = p->in.right->in.op;

	if( ro == UNARY MUL && rt != CHAR ){
		offstar( p->in.right->in.left );
		return(1);
		}
	if( ( rt == CHAR || rt == SHORT || rt == UCHAR || rt == USHORT ||
			( ro != REG && ro != ICON && ro != NAME && ro != OREG ) ) ){
		order( p->in.right, INAREG|INBREG );
		return(1);
		}


	p = p->in.left;
	if( p->in.op == FLD ) p = p->in.left;

	switch( p->in.op ){

	case REG:
	case ICON:
	case NAME:
	case OREG:
		return(0);

	case UNARY MUL:
		if( p->in.left->in.op==OREG )
			return(0);
		else
			offstar( p->in.left );
		return(1);

		}
	cerror( "illegal setasop" );
	/*NOTREACHED*/
	}

genargs( p, ptemp ) register NODE *p, *ptemp; {
	register NODE *pasg;
	register int align;
	register int size;

	/* generate code for the arguments */

	/*  first, do the arguments on the right */
	while( p->in.op == CM ){
		genargs( p->in.right, ptemp );
		p->in.op = FREE;
		p = p->in.left;
		}

	if( p->in.op == STARG ){ /* structure valued argument */

		size = p->stn.stsize;
		align = p->stn.stalign;
		if( p->in.left->in.op == ICON ){
			p->in.op = FREE;
			p= p->in.left;
			}
		else {
			/* make it look beautiful... */
			p->in.op = UNARY MUL;
			canon( p );  /* turn it into an oreg */
			if( p->in.op != OREG ){
				offstar( p->in.left );
				canon( p );
				if( p->in.op != OREG ){
					offstar( p->in.left );
					canon( p );
					if( p->in.op != OREG ) cerror( "stuck starg" );
					}
				}
			}


 		ptemp->tn.lval = 0;	/* all moves to (sp) */

		pasg = talloc();
		pasg->in.op = STASG;
		pasg->stn.stsize = size;
		pasg->stn.stalign = align;
		pasg->in.right = p;
		pasg->in.left = tcopy( ptemp );

		/* the following line is done only with the knowledge
		that it will be undone by the STASG node, with the
		offset (lval) field retained */

		if( p->in.op == OREG ) p->in.op = REG;  /* only for temporaries */

 		order( pasg, FORARG );
		ptemp->tn.lval += size;
		return;
		}

	/* ordinary case */

	order( p, FORARG );
	}

argsize( p ) register NODE *p; {
	register int t;
	t = 0;
	if( p->in.op == CM ){
		t = argsize( p->in.left );
		p = p->in.right;
		}
	if( p->in.type == DOUBLE || p->in.type == FLOAT ){
		SETOFF( t, 4 );
		return( t+8 );
		}
	else if( p->in.op == STARG ){
 		SETOFF( t, 4 );  /* alignment */
 		return( t + ((p->stn.stsize+3)/4)*4 );  /* size */
		}
	else {
		SETOFF( t, 4 );
		return( t+4 );
		}
	}

#ifdef FORT
/*
 *	The Fortran code generator, f1, does not link code.c -- the VAX
 *	and Tahoe Makefiles build it from order.c, table.c, local2.c and
 *	the shared mip files, and take the label machinery from here.
 *	This port moved getlab()/deflab() into code.c to keep one label
 *	counter and one spelling, and removed the copies that used to be
 *	here; that left f1 with no definition of either and it could not
 *	link at all.
 *
 *	Defining them here for the FORT build only keeps both properties:
 *	the C compiler still has exactly one counter, in code.c, with
 *	nothing duplicated in the link, and f1 gets the same one-counter,
 *	one-spelling arrangement that code.c gives the C compiler.
 */
/*
 *	FORTRAN: f1's own label numbers must not collide with pass 1's.
 *
 *	Pass 1 spells its labels `L%d' (fort.h's label(), which is the VAX
 *	convention and what f1's deflab prints), and f1 spells ITS OWN labels
 *	`L%d' too -- cbgen() runs `j%s L%d'.  Those are two independent
 *	counters in one namespace: pass 1's newlabel() and this one, which
 *	starts at 10 and therefore hands out 11, 12, 13, ...
 *
 *	Measured on the Fortran control-flow test: `L11:', `L12:' and `L13:'
 *	are each defined TWICE in the assembly, so `jmp L12' resolves to
 *	whichever definition the assembler saw last.  cmpi's retlabel is L12,
 *	and its six comparison blocks were followed by a jump 0x4b2 bytes
 *	away into cmpm2's `M = M + 8' block -- which then added 8 to the same
 *	dummy argument.  Every cmpi answer came out exactly +8, and it took
 *	disassembling the shipped binary to see it: the assembly TEXT reads
 *	consistently, because each function's `jmp L12' and `L12:' are
 *	adjacent; only the resolved address is wrong.
 *
 *	Starting well above pass 1's numbering separates them without
 *	changing either spelling, so pass 1's labels still resolve and f1's
 *	stay distinct.  Pass 1 never reaches 200000 labels in a function.
 */
int crslab = 200000;

/*
 *	minrvar -- how low regvar got in the function being compiled.
 *
 *	Defined in xdefs.c for the C compiler, which links it.  f1 does not
 *	link xdefs.c, so the FORT build had no definition at all:
 *
 *		Undefined:
 *		_minrvar
 *
 *	and it went unnoticed because the gate ran `make f1 | tail -3' and
 *	then asked only whether the file existed, so a link that failed
 *	passed as long as an older f1 was lying there.  AFORTPLAN2 2.1 named
 *	this exact symbol; the only new part is that the check now reads the
 *	link's exit status and says so.
 *
 *	MAXRVAR is the right value for Fortran and it is not a placeholder:
 *	setregs() grants STAREG to MINRVAR..minrvar and withholds it above,
 *	because a register variable gets its number from pftn.c as it parses
 *	a `register' declaration and nothing else marks that register busy.
 *	Fortran has no such declaration, so regvar never moves, and every
 *	register in the range is genuinely free -- which is exactly
 *	minrvar == MAXRVAR.
 */
int minrvar = MAXRVAR;

getlab(){
	/* return a number usable for a label */
	return( ++crslab );
	}

/*
 *	PORT: `L%d:', not `LLB%d:'.
 *
 *	The VAX's deflab is `printf("L%d:\n", l)' -- one L.  This port changed
 *	it to LLB for the C compiler, because a C program may declare
 *	`int L1;' and the label would then collide with a user identifier.
 *	C needs the longer spelling; Fortran does not, and Fortran must not
 *	have it, because f1's own labels come from two other places that say
 *	`L%d':
 *
 *		fort.h  label(n)  prints "L%d:"   -- FLABEL, i.e. every label
 *			                          pass 1 names
 *		pass 1  i386.c    prints "jmp L%d" as literal text
 *
 *	A jump to LLB12 and a definition of L12 are different symbols, and the
 *	link says so:
 *
 *		Undefined:
 *		LLB12
 *		LLB17
 *
 *	one per function, which is what a RETURN looks like once the epilogue
 *	label is spelled differently from the jump to it.
 */
deflab( n ){
	if (nerrors) return;
	printf( "L%d:\n", n );
	}
#endif
