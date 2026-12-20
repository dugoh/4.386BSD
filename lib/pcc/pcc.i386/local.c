#ifndef lint
static char sccsid[] = "@(#)local.c	1.10 (Berkeley) 12/10/87";
#endif

# include "pass1.h"

/*	this file contains code which is dependent on the target machine */

NODE *
clocal(p) register NODE *p; {

	/* this is called to do local transformations on
	   an expression tree preparitory to its being
	   written out in intermediate code.
	*/

	/* the major essential job is rewriting the
	   automatic variables and arguments in terms of
	   REG and OREG nodes */
	/* conversion ops which are not necessary are also clobbered here */
	/* in addition, any special features (such as rewriting
	   exclusive or) are easily handled here as well */

	register struct symtab *q;
	register NODE *r;
	register int o;
	register int m, ml;

	switch( o = p->in.op ){

	case NAME:
		if( p->tn.rval < 0 ) { /* already processed; ignore... */
			return(p);
			}
		q = &stab[p->tn.rval];
		switch( q->sclass ){

		case AUTO:
		case PARAM:
			/* fake up a structure reference */
			r = block( REG, NIL, NIL, PTR+STRTY, 0, 0 );
			r->tn.lval = 0;
			r->tn.rval = STKREG;
			p = stref( block( STREF, r, p, 0, 0, 0 ) );
			break;

		case ULABEL:
		case LABEL:
		case STATIC:
			if( q->slevel == 0 ) break;
			p->tn.lval = 0;
			p->tn.rval = -q->offset;
			break;

		case REGISTER:
			p->in.op = REG;
			p->tn.lval = 0;
			p->tn.rval = q->offset;
#ifdef REG_CHAR
			m = p->in.type;
			if( m==CHAR || m==SHORT )
				p->in.type = INT;
			else if( m==UCHAR || m==USHORT )
				p->in.type = UNSIGNED;
#endif
			break;

			}
		break;

	case LT:
	case LE:
	case GT:
	case GE:
		if( ISPTR( p->in.left->in.type ) || ISPTR( p->in.right->in.type ) ){
			p->in.op += (ULT-LT);
			}
		break;

	case PCONV:
		/* do pointer conversions for char and longs */
		ml = p->in.left->in.type;
		if( ( ml==CHAR || ml==UCHAR || ml==SHORT || ml==USHORT ) && p->in.left->in.op != ICON ) break;

		/* pointers all have the same representation; the type is inherited */

		p->in.left->in.type = p->in.type;
		p->in.left->fn.cdim = p->fn.cdim;
		p->in.left->fn.csiz = p->fn.csiz;
		p->in.op = FREE;
		return( p->in.left );

	case SCONV:
		m = p->in.type;
		ml = p->in.left->in.type;
		if(m == ml)
			goto clobber;
		o = p->in.left->in.op;
		if(m == FLOAT || m == DOUBLE) {
			if(o==SCONV &&
			 ml == DOUBLE &&
			 p->in.left->in.left->in.type==m) {
				p->in.op = p->in.left->in.op = FREE;
				return(p->in.left->in.left);
				}
			/* see makety() for constant conversions */
			break;
			}
		if(ml == FLOAT || ml == DOUBLE){
			if(o != FCON && o != DCON)
				break;
			ml = ISUNSIGNED(m) ? UNSIGNED : INT; /* LONG? */
			r = block( ICON, (NODE *)NULL, (NODE *)NULL, ml, 0, 0 );
			if( o == FCON )
				r->tn.lval = ml == INT ?
					(int) p->in.left->fpn.fval :
					(unsigned) p->in.left->fpn.fval;
			else
				r->tn.lval = ml == INT ?
					(int) p->in.left->dpn.dval :
					(unsigned) p->in.left->dpn.dval;
			r->tn.rval = NONAME;
			p->in.left->in.op = FREE;
			p->in.left = r;
			o = ICON;
			if( m == ml )
				goto clobber;
			}
		/* now, look for conversions downwards */

		if( o == ICON ){ /* simulate the conversion here */
			CONSZ val;
			val = p->in.left->tn.lval;
			switch( m ){
			case CHAR:
				p->in.left->tn.lval = (char) val;
				break;
			case UCHAR:
				p->in.left->tn.lval = val & 0XFF;
				break;
			case USHORT:
				p->in.left->tn.lval = val & 0XFFFFL;
				break;
			case SHORT:
				p->in.left->tn.lval = (short)val;
				break;
			case UNSIGNED:
				p->in.left->tn.lval = val & 0xFFFFFFFFL;
				break;
			case INT:
				p->in.left->tn.lval = (int)val;
				break;
				}
			p->in.left->in.type = m;
			}
		else
			break;

	clobber:
		p->in.op = FREE;
		return( p->in.left );  /* conversion gets clobbered */

	case PVCONV:
	case PMCONV:
		if( p->in.right->in.op != ICON ) cerror( "bad conversion", 0);
		p->in.op = FREE;
		return( buildtree( o==PMCONV?MUL:DIV, p->in.left, p->in.right ) );

	case FLD:
		/* make sure that the second pass does not make the
		   descendant of a FLD operator into a doubly indexed OREG */

		if( p->in.left->in.op == UNARY MUL
				&& (r=p->in.left->in.left)->in.op == PCONV)
			if( r->in.left->in.op == PLUS || r->in.left->in.op == MINUS ) 
				if( ISPTR(r->in.type) ) {
					if( ISUNSIGNED(p->in.left->in.type) )
						p->in.left->in.type = UNSIGNED;
					else
						p->in.left->in.type = INT;
				}
		break;
	case FORTCALL: /* arg must be FLOAT */
		if((r = p->in.right)->in.type != FLOAT)
			p->in.right = clocal(makety(r, FLOAT, 0, FLOAT));
		return(p);
	}

	return(p);
	}

/*ARGSUSED*/
andable( p ) NODE *p; {
	return(1);  /* all names can have & taken on them */
	}

cendarg(){ /* at the end of the arguments of a ftn, set the automatic offset */
	autooff = AUTOINIT;
	}

cisreg( t ) TWORD t; { /* is an automatic variable of type t OK for a register variable */

	if( t==INT || t==UNSIGNED || t==LONG || t==ULONG	/* tbl */
#ifdef REG_CHAR
		|| t==CHAR || t==UCHAR || t==SHORT || t==USHORT		/* tbl */
#endif
		|| ISPTR(t) || t == FLOAT) return (1);		/* wnj */
	return(0);
	}

/*ARGSUSED*/
NODE *
offcon( off, t, d, s ) OFFSZ off; TWORD t; {

	/* return a node, for structure references, which is suitable for
	   being added to a pointer of type t, in order to be off bits offset
	   into a structure */

	register NODE *p;

	/* t, d, and s are the type, dimension offset, and sizeoffset */
	/* in general they  are necessary for offcon, but not on Tahoe */

	p = bcon(0);
	p->tn.lval = off/SZCHAR;
	return(p);

	}


static inwd	/* current bit offsed in word */;
static CONSZ word	/* word being built from fields */;

incode( p, sz ) register NODE *p; {

	/* generate initialization code for assigning a constant c
		to a field of width sz */
	/* we assume that the proper alignment has been obtained */
	/* inoff is updated to have the proper final value */
	/* we also assume sz  < SZINT */

	if(nerrors) return;
	/*
	 *	The word is built least-significant byte first, because i386
	 *	is little-endian like the VAX and unlike the Tahoe: the first
	 *	byte of a string has to land at the lowest address.  The
	 *	Tahoe version packed from the top, which on a little-endian
	 *	machine reverses every group of four characters.
	 */
	if((sz+inwd) > SZINT) cerror("incode: field > int");
	word |= ((unsigned)(p->tn.lval<<(32-sz))) >> (32-sz-inwd);
	inwd += sz;
	inoff += sz;
	if(inoff%SZINT == 0) {
		printf( "	.byte	0x%x,0x%x,0x%x,0x%x\n",
			word & 0xFF, (word >> 8) & 0xFF,
			(word >> 16) & 0xFF, (word >> 24) & 0xFF);
		word = inwd = 0;
		}
	}

/*
 *	host_ieee -- is this compiler running where `double' is already IEEE?
 *
 *	fincode() reads the HOST's in-memory representation of a constant and
 *	writes it out as a `.byte' list for this machine's assembler.  On the
 *	VAX the host representation is VAX D-float and has to be converted to
 *	IEEE; on the i386 it is already IEEE and has to be emitted unchanged.
 *
 *	Converting an IEEE double as though it were VAX D is not a rounding
 *	error, it is a total loss.  A VAX D exponent lives in bits 14..7 of
 *	the first word; an IEEE exponent does not, so an IEEE 8.0 read as a
 *	VAX D has exponent 0 and fincode emitted eight zero bytes:
 *
 *		.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00  # .double 8
 *
 *	Every float and double LITERAL compiled by a ccom running on this
 *	machine therefore came out as 0 -- and that broke atof(), because
 *	atof() guards its digit loop with `if (fl < big)' and `big' is itself
 *	a literal.  So no float literal anywhere on the target worked, which
 *	is what a Fortran port would have hit on its first day.
 *
 *	Asked of the machine, not of a compile-time macro.  The question is
 *	about where the code is RUNNING, and a build that happened to pass the
 *	wrong -D would otherwise yield a compiler that silently miscompiles
 *	every constant it ever sees.  IEEE 1.0 is 3FF0000000000000, so its
 *	last byte is 0x3F; VAX D 1.0 is 0x0000000000004080, so its first byte
 *	is 0x80.
 */
host_ieee()
{
	double one;
	register unsigned char *b;

	one = 1.0;
	b = (unsigned char *)&one;
	return (b[0] == 0x00 && b[7] == 0x3f);
}

fincode( d, sz ) double d; register int sz; {
	/*
	 * output code to initialize space of size sz to the value d
	 * the proper alignment has been obtained
	 * inoff is updated to have the proper final value.
	 */

	long *ip;
	int exp, v0, v1, v2, v3, v4, v5, v6, v7;
	int ie0, ie1, ie2, ie3, ie4, ie5, ie6, ie7;
	float f;

	if (nerrors) return;
	if(sz == SZFLOAT) {	/* force rounding */
		f = d;
		d = f;
	}

	/*
	 *	An IEEE host already holds the bytes the assembler wants, so
	 *	emit them and stop.  Running them through the VAX conversion
	 *	below would produce zeros -- see host_ieee() for the whole
	 *	story, and for why this is asked at run time.
	 */
	if (host_ieee()) {
		register unsigned char *b;
		register int i;

		b = (unsigned char *)(sz == SZFLOAT ? (char *)&f : (char *)&d);
		fputs("	.byte	", stdout);
		for (i = 0; i < sz / SZCHAR; i++) {
			if (i)
				putchar(',');
			printf("0x%02x", b[i]);
		}
		fputs(sz == SZFLOAT ? " # .float " : " # .double ", stdout);
		printf("%.17g\n", d);
		inoff += sz;
		return;
	}

	if (sz == SZFLOAT) {
		/* Convert VAX F-float to IEEE single */
		ip = (long *)&f;
		v0 = *ip & 0xFF; v1 = (*ip >> 8) & 0xFF;
		v2 = (*ip >> 16) & 0xFF; v3 = (*ip >> 24) & 0xFF;
		/* VAX[0,1,2,3] → IEEE[2,3,0,1]. Decrement v1 for exponent bias 129→127 */
		v1--;
		/*
		 *	`& 0xFF` because v1 is an int: a byte that decremented
		 *	past zero printed as 0xffffffff rather than 0xff.  The
		 *	assembler takes the low byte so nothing was miscompiled,
		 *	but the listing was unreadable at exactly the moment
		 *	someone needed to read it.
		 */
		printf("	.byte	0x%02x,0x%02x,0x%02x,0x%02x",
			v2 & 0xFF, v3 & 0xFF, v0 & 0xFF, v1 & 0xFF);
		printf(" # .float %.8g\n", d);
	} else {
		/*
		 *	VAX D-float to IEEE double.
		 *
		 *	D-float is four little-endian words: word 0 holds the
		 *	sign in bit 15 and an excess-128 exponent in bits 14..7,
		 *	followed by 55 mantissa bits.  The value is 0.1<mantissa>
		 *	times 2**(exp-128); IEEE is 1.<mantissa> times
		 *	2**(e-1023), so the exponent moves by 894 and the mantissa
		 *	shifts right by three bits.  The previous code assumed a
		 *	big-endian layout, which produced plausible-looking but
		 *	wrong constants.
		 */
		{
		unsigned long w0, w1, w2, w3, hi, lo;
		int e, sign;

		ip = (long *)&d;
		w0 = ((unsigned long)ip[0]) & 0xFFFFL;
		w1 = (((unsigned long)ip[0]) >> 16) & 0xFFFFL;
		w2 = ((unsigned long)ip[1]) & 0xFFFFL;
		w3 = (((unsigned long)ip[1]) >> 16) & 0xFFFFL;

		sign = (w0 >> 15) & 1;
		e = (w0 >> 7) & 0xFF;

		if (e == 0) {
			hi = lo = 0;
		} else {
			lo = ((w1 & 7) << 29) | (w2 << 13) | (w3 >> 3);
			hi = ((unsigned long)sign << 31)
			   | (((unsigned long)(e + 894) & 0x7FF) << 20)
			   | ((((w0 & 0x7F) << 13) | (w1 >> 3)) & 0xFFFFF);

			/*
			 *	ROUND, don't truncate.
			 *
			 *	D-float has 56 bits of mantissa and IEEE double has
			 *	53, so three bits are dropped and the result is
			 *	nearest-or-below rather than nearest.  Measured:
			 *
			 *		0.1   truncated 0x3FB9999999999999,
			 *		      IEEE      0x3FB999999999999A
			 *		1./3  truncated 0x3FD5555555555554,
			 *		      IEEE      0x3FD5555555555555
			 *
			 *	-- one unit in the last place, on every value that
			 *	is not exactly representable.  Round half to even,
			 *	which is what IEEE arithmetic does and what
			 *	AFORTPLAN1 5.5 asks for: round up when the dropped
			 *	bits are more than half, or exactly half and the
			 *	kept mantissa is odd.
			 */
			if ((w3 & 7) > 4 || ((w3 & 7) == 4 && (lo & 1))) {
				lo++;
				if (lo == 0)
					hi++;	/* carry into the mantissa */
			}
		}
		v0 = lo & 0xFF; v1 = (lo >> 8) & 0xFF;
		v2 = (lo >> 16) & 0xFF; v3 = (lo >> 24) & 0xFF;
		v4 = hi & 0xFF; v5 = (hi >> 8) & 0xFF;
		v6 = (hi >> 16) & 0xFF; v7 = (hi >> 24) & 0xFF;
		printf("	.byte	0x%02x,0x%02x,0x%02x,0x%02x,0x%02x,0x%02x,0x%02x,0x%02x",
			v0, v1, v2, v3, v4, v5, v6, v7);
		}
		printf(" # .double %.17g\n", d);
	}
	inoff += sz;
	}

cinit( p, sz ) NODE *p; {
	NODE *l;

	/*
	 * as a favor (?) to people who want to write
	 *     int i = 9600/134.5;
	 * we will, under the proper circumstances, do
	 * a coercion here.
	 */
	switch (p->in.type) {
	case INT:
	case UNSIGNED:
		l = p->in.left;
		if (l->in.op != SCONV ||
		    (l->in.left->tn.op != DCON && l->in.left->tn.op != FCON))
			break;
		l->in.op = FREE;
		l = l->in.left;
		l->tn.lval = l->tn.op == DCON ? (long)(l->dpn.dval) :
			(long)(l->fpn.fval);
		l->tn.rval = NONAME;
		l->tn.op = ICON;
		l->tn.type = INT;
		p->in.left = l;
		break;
	}
	/* arrange for the initialization of p into a space of size sz */
	/* the proper alignment has been opbtained */
	/* inoff is updated to have the proper final value */
	ecode( p );
	inoff += sz;
	}

vfdzero( n ){ /* define n bits of zeros in a vfd */

	if( n <= 0 ) return;

	if (nerrors) return;
	inwd += n;
	inoff += n;
	if( inoff%ALINT ==0 ) {
		printf( "	.byte	0x%x,0x%x,0x%x,0x%x\n",
			word & 0xFF, (word >> 8) & 0xFF,
			(word >> 16) & 0xFF, (word >> 24) & 0xFF);
		word = inwd = 0;
		}
	}

char *
exname( p ) char *p; {
	/* make a name look like an external name in the local machine */

#ifndef FLEXNAMES
	static char text[NCHNAM+1];
#else
	static char text[BUFSIZ+1];
#endif

	register int i;

	text[0] = '_';
#ifndef FLEXNAMES
	for( i=1; *p&&i<NCHNAM; ++i )
#else
	for( i=1; *p; ++i )
#endif
		text[i] = *p++;

	text[i] = '\0';
#ifndef FLEXNAMES
	text[NCHNAM] = '\0';  /* truncate */
#endif

	return( text );
	}

ctype( type ) TWORD type;
	{ /* map types which are not defined on the local machine */
	switch( BTYPE(type) ){

	case LONG:
		MODTYPE(type,INT);
		break;

	case ULONG:
		MODTYPE(type,UNSIGNED);
		}
	return( type );
	}

noinit() { /* curid is a variable which is defined but
	is not initialized (and not a function );
	This routine returns the stroage class for an uninitialized declaration */

	return(EXTERN);

	}

commdec( id ){ /* make a common declaration for id, if reasonable */
	register struct symtab *q;
	OFFSZ off, tsize();

	if (nerrors) return;
	q = &stab[id];
	printf( "	.comm	%s,", exname( q->sname ) );
	off = tsize( q->stype, q->dimoff, q->sizoff );
	printf( "%d\n" /*CONFMT*/, off/SZCHAR );
	}

prtdcon(p)
	register NODE *p;
{
	register int o = p->in.op;
	int i;

	if (o != DCON && o != FCON)
		return;
	/*
	 * Clobber constants of value zero so
	 * we can generate more efficient code.
	 */
	if ((o == DCON && p->dpn.dval == 0) ||
	    (o == FCON && p->fpn.fval == 0)) {
		p->in.op = ICON;
		p->tn.rval = NONAME;
		return;
	}
	locctr(DATA);
	defalign(o == DCON ? ALDOUBLE : ALFLOAT);
	deflab(i = getlab());
	if (o == FCON) {
		/*
		 *	A local double, not `fincode(p->fpn.fval, ...)'.
		 *
		 *	fincode's first parameter is a double, and K&R passes a
		 *	float argument to a double parameter by PROMOTING it.
		 *	This compiler does not promote: fixargs() in
		 *	mip/trees.c widens an argument only when it is an FCON
		 *	CONSTANT, so a float STRUCT MEMBER -- which is what
		 *	p->fpn.fval is -- went through unpromoted.  The callee
		 *	then read eight bytes made of a zero half and the
		 *	float's raw bits, which is 8.4e-315 for 8.0f, and
		 *	converting that to single precision gives 0.
		 *
		 *	The effect was that EVERY single-precision constant was
		 *	emitted as four zero bytes -- but only when ccom was
		 *	built by this compiler.  The guest's ccom is built by
		 *	the VAX cc, which promotes correctly, which is why the
		 *	cross build's constants are right and the target's own
		 *	compiler emitted zeros.
		 *
		 *	Assigning through a double here asks for the conversion
		 *	explicitly, which the compiler does get right.  The
		 *	general defect is recorded in MISCTODO rather than
		 *	fixed here: widening fixargs() would also require the
		 *	callee to convert a double back down to a float
		 *	parameter, and fixarg() in local.c does no such thing.
		 */
		double fd;

		fd = p->fpn.fval;
		fincode(fd, SZFLOAT);
	} else
		fincode(p->dpn.dval, SZDOUBLE);
	p->tn.lval = 0;
	p->tn.rval = -i;
	p->in.type = (o == DCON ? DOUBLE : FLOAT);
	p->in.op = NAME;
}

ecode( p ) NODE *p; {

	/* walk the tree and write out the nodes.. */

	if( nerrors ) return;
	p2tree( p );
	p2compile( p );
	}

#ifndef ONEPASS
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
#endif
