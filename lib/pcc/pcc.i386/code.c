#ifndef lint
static char sccsid[] = "@(#)code.c	1.6 (Berkeley) 5/31/88";
#endif

# include "pass1.h"
# include <sys/types.h>
# include <a.out.h>
# include <stab.h>

int proflg = 0;	/* are we generating profiling code? */
int strftn = 0;  /* is the current function one which returns a value */
int gdebug;
int fdefflag;  /* are we within a function definition ? */
#ifndef STABDOT
char NULLNAME[8];
#endif
int labelno;

int ftlab1, ftlab2;

extern OFFSZ maxoff;	/* deepest automatic or temporary, in bits */

extern int regvar;
extern char *rnames[];

# define putstr(s)	fputs((s), stdout)

extern char *fpregaddr();

branch( n ){
	if( nerrors ) return;
	if( n == retlab && !strftn ){
		/*
		 *	A return statement.  An integer value is already in
		 *	EAX; a float or double is in the return slot and has
		 *	to be put on the x87 stack, where the i386 System V
		 *	ABI says a floating-point result comes back.  It
		 *	stays there across the epilogue, which only touches
		 *	the general registers and the stack.
		 *
		 *	retstat tells us whether there was a value at all:
		 *	"return;" in a float function sets NRETVAL, not
		 *	RETVAL, and must not load a slot that nothing wrote.
		 *
		 *	Then jump to the single epilogue that efcode() emits,
		 *	so that falling off the end of a function and
		 *	returning early both leave by the same door.  A void
		 *	function has no return statement at all, and used to
		 *	run straight into whatever function followed it.
		 */
		register TWORD t;

		if( retstat & RETVAL ){
			t = DECREF( stab[curftn].stype );
			if( t == FLOAT || t == DOUBLE )
				printf( "\tfld%c\t%s\n",
					t == FLOAT ? 's' : 'l',
					fpregaddr( 0 ) );
		}
	}
	printf( "\tjmp\tLLB%d\n", n );
}
int lastloc = -1;


defalign( n ) {
}

locctr( l ){
	register temp;

	/*
	 *	l is PROG, ADATA, DATA, STRNG, ISTRNG, or STAB.
	 *
	 *	The numbered data sections are not decoration.  getstr() in
	 *	mip emits a string literal with locctr(ISTRNG) specifically so
	 *	that the bytes land somewhere other than where the current
	 *	initializer is being written; the VAX assembler keeps .data 1
	 *	and .data 2 as separate locations and concatenates them at
	 *	the end.  This file used to send every one of them to plain
	 *	.data, so a string constant inside an initializer was written
	 *	*into the middle of the initializer list*: a table of
	 *	{ "wd", 0, 0x1f0, ... } began with the text "wd" instead of
	 *	a pointer to it.
	 */
	if( l == lastloc ) return(l);
	temp = lastloc;
	lastloc = l;
	if( nerrors ) return(temp);
	switch( l ){

	case PROG:
		putstr( "	.text\n" );
		break;

	case DATA:
	case ADATA:
		putstr( "	.data\n" );
		break;

	case STRNG:
		putstr( "	.data	1\n" );
		break;

	case ISTRNG:
		putstr( "	.data	2\n" );
		break;

	case STAB:
		putstr( "	.stab\n" );
		break;

	default:
		cerror( "illegal location counter" );
		}

	return( temp );
	}

deflab( n ){
	if (nerrors) return;
	printf( "LLB%d:\n", n );
}

int crslab = 10;

getlab(){
	/* return a number usable for a label */
	return( ++crslab );
	}

#ifdef ONEPASS
/*
 *	Machine-independent files include pass2.h, which pulls in
 *	manifest.h and onepass.h; with ONEPASS defined those rename
 *	'getlab' and 'deflab' to 'get2lab' and 'def2lab'.  This file
 *	includes pass1.h, which does not, so without these two wrappers
 *	the label machinery splits in half: half the compiler emits
 *	LLB<n> and half emits L<n>, from two separate counters.
 *
 *	order.c used to carry a second copy of both, in the Tahoe
 *	format.  It is gone; these wrappers keep a single counter and a
 *	single label spelling.
 */
get2lab(){
	return( getlab() );
	}

def2lab( n ){
	(void) deflab( n );
	}
#endif


efcode(){
	register struct symtab *sp;
	register TWORD st;
	register int ind, sz, nlong, nbyte;

	/*
	 *	A function whose result is a structure.
	 *
	 *	The value being returned is in %eax as the *address* of the
	 *	structure; the caller expects exactly that, and copies out of
	 *	(%eax) as soon as the call comes back.  So the callee has to
	 *	leave behind a copy that outlives its own frame.  A per-function
	 *	static area is what 4.3BSD's VAX compiler uses (code_tahoe.c's
	 *	efcode), and it is right for the same reason here.
	 *
	 *	This whole path was missing from the i386 rewrite: efcode()
	 *	emitted the return label and then, because strftn was set,
	 *	skipped the epilogue as well -- so a structure-returning
	 *	function fell straight through into the next function in the
	 *	file.  The machine took an invalid-opcode trap at whatever
	 *	address the fall-through reached.  "struct vec vmake(...)"
	 *	was enough to crash the kernel.
	 */
	if( strftn ){
		sp = &stab[curftn];
		st = DECREF(sp->stype);
		sz = tsize(st, sp->dimoff, sp->sizoff) / SZCHAR;
		if (sz <= 0)
			sz = 4;
		nlong = sz / (SZLONG / SZCHAR);
		nbyte = sz % (SZLONG / SZCHAR);
		ind = getlab();
		printf("\t.lcomm\tLLD%d,%d\n", ind, sz);
	}
	deflab( retlab );
	if( strftn ){
		/*
		 *	%esi and %edi are the callee's own saved registers and
		 *	are restored by the epilogue below, so borrowing them
		 *	here costs nothing.
		 */
		putstr("\tmovl\t%eax,%esi\n");
		printf("\tmovl\t$LLD%d,%%edi\n", ind);
		putstr("\tcld\n");
		if (nlong > 0)
			printf("\tmovl\t$%d,%%ecx\n\trep\n\tmovsl\n", nlong);
		if (nbyte > 0)
			printf("\tmovl\t$%d,%%ecx\n\trep\n\tmovsb\n", nbyte);
		printf("\tmovl\t$LLD%d,%%eax\n", ind);
	}
	{
		/*
		 *	The epilogue: undo the prologue in bfcode(), which is
		 *	push ebp; mov esp,ebp; push ebx; push esi; push edi;
		 *	sub $<framesize>,esp.  leave discards the frame, so
		 *	the three saved registers come off first -- but esp
		 *	still points past the automatics at this point, so it
		 *	has to be brought back to the first saved register
		 *	(-12(%ebp)) or the pops read the bottom of the local
		 *	frame instead and the caller's %ebx, %esi and %edi
		 *	are replaced with whatever was there.  The caller then
		 *	finds its own register variables clobbered by a call,
		 *	which shows up as a recursive function with a
		 *	register parameter passing garbage on the second call.
		 */
		printf( "\tleal\t-12(%%ebp),%%esp\n");
		printf( "\tpopl\t%%edi\n");
		printf( "\tpopl\t%%esi\n");
		printf( "\tpopl\t%%ebx\n");
		printf( "\tleave\n");
		printf( "\tret\n");
	}
	/*
	 * The deferred frame adjustment, reached only by the jump in the
	 * prologue.  spoff is maxoff less the 12 bytes already taken by the
	 * saved registers: maxoff is in bits and %esp sits at -12(%ebp)
	 * when it is applied.
	 *
	 * The floor is the x87 register slots: fpregaddr() in local2.c
	 * addresses -64 through -120(%ebp) and fpreg_cw() -128(%ebp), and
	 * neither is in maxoff because PCC hands them out by register number
	 * rather than through the temporary allocator.  Without the floor
	 * those stores would land below %esp.
	 */
	{
		OFFSZ spoff;

		spoff = maxoff;
		if( spoff >= AUTOINIT ) spoff -= AUTOINIT;
		spoff /= SZCHAR;
		SETOFF( spoff, 4 );
		if( spoff < FPREG_FLOOR ) spoff = FPREG_FLOOR;
		printf( "LLB%d:\n", ftlab1 );
		printf( "\tsubl\t$%d,%%esp\n", (int)spoff );
		printf( "\tjmp\tLLB%d\n", ftlab2 );
	}
	p2bend();
	fdefflag = 0;
}


bfcode( a, n ) int a[]; {
	register i;
	register temp;
	register struct symtab *p;
	int off;
	char *rname();

	if( nerrors ) return;
	(void) locctr( PROG );
	p = &stab[curftn];
	defnam( p );
	temp = p->stype;
	temp = DECREF(temp);
	strftn = (temp==STRTY) || (temp==UNIONTY);
	retlab = getlab();
	if( proflg ) {
		/*
		 *	i386 profiling entry, emitted before the function's own
		 *	frame.  The block was Tahoe's callf $8,mcount; callf
		 *	is not an i386 instruction, so -p/-pg assembly could
		 *	never have been assembled.
		 *
		 *	The pushed counter word is what mon.c (-p) counts
		 *	through; gmon.c (-pg) ignores it and reads selfpc and
		 *	frompc from the stack as described in gmon.c.  The
		 *	argument is popped after the call: this compiler is
		 *	caller-clean throughout.
		 */
		i = getlab();
		printf("\tpushl\t$LLB%d\n", i);
		putstr("\tcall\t_mcount\n");
		putstr("\taddl\t$4,%esp\n");
		putstr("\t.data\n");
		putstr("\t.align\t2\n");
		printf("LLB%d:\t.long\t0\n", i);
		putstr("\t.text\n");
		psline();
	}
	printf( "\tpushl\t%%ebp\n");
	printf( "\tmovl\t%%esp,%%ebp\n");
	printf( "\tpushl\t%%ebx\n");
	printf( "	pushl	%%esi\n");
	printf( "	pushl	%%edi\n");
	/*
	 * The frame is the one thing a one-pass compiler cannot size here:
	 * maxoff -- the deepest automatic or temporary in the function -- is
	 * not final until the function's last block has been read.
	 *
	 * 4.3BSD's VAX back end handles this by deferring the frame
	 * adjustment: bfcode() emits "jbr L<ftlab1>" over it, and eobl2()
	 * emits the adjustment once maxoff is known (see pcc.vax/local2.c).
	 * The port replaced that with a hardcoded 128 bytes.
	 *
	 * 128 is only 52 bytes more than the 12 taken by the three saved
	 * registers, so any function with more than 52 bytes of automatics
	 * addressed its locals below %esp -- that is, in its caller's frame.
	 * itrunc() declares "struct inode tip" (176 bytes) and stores to it
	 * at -196(%ebp); the overflow corrupted its caller and surfaced as a
	 * divide error in syncip() with fs_bsize 0.
	 *
	 * So: jump over the frame adjustment now, and emit it at the end of
	 * the function (see the epilogue below) where maxoff is final.  The
	 * block goes after the epilogue's ret so that falling off the end of
	 * a function reaches the epilogue and not the adjustment.
	 */
	ftlab1 = getlab();
	ftlab2 = getlab();
	printf( "\tjmp\tLLB%d\n", ftlab1 );
	printf( "LLB%d:\n", ftlab2 );
	off = ARGINIT;
	for( i=0; i<n; ++i ){
		p = &stab[a[i]];
		if( p->sclass == REGISTER ){
			temp = p->offset;
			p->sclass = PARAM;
			p->offset = NOOFFSET;
			(void) oalloc( p, &off );
			putstr("\tmovl");
			printf( "\t%d(%%ebp),%s\n", p->offset/SZCHAR, rname(temp) );
			p->offset = temp;
			p->sclass = REGISTER;
		}
		else if( p->stype == STRTY || p->stype == UNIONTY ) {
			p->offset = NOOFFSET;
			if( oalloc( p, &off ) ) cerror( "bad argument" );
			SETOFF( off, ALSTACK );
		}
		else {
			if( oalloc( p, &off ) ) cerror( "bad argument" );
		}
	}
	if (gdebug && !nerrors) {
#ifdef STABDOT
		pstabdot(N_SLINE, lineno);
#else
		pstab(NULLNAME, N_SLINE);
		printf("0,%d,LLB%d\n", lineno, labelno);
		printf("LLB%d:\n", labelno++);
#endif
	}
	fdefflag = 1;
}
bccode(){ /* called just before the first executable statment */
		/* by now, the automatics and register variables are allocated */
	SETOFF( autooff, SZINT );
	/* set aside store area offset */
	p2bbeg( autooff, regvar );
	}

/*ARGSUSED*/
ejobcode( flag ){
	/* called just before final exit */
	/* flag is 1 if errors, 0 if none */
	}

#ifndef aobeg
aobeg(){
	/* called before removing automatics from stab */
	}
#endif aobeg

#ifndef aocode
/*ARGSUSED*/
aocode(p) struct symtab *p; {
	/* called when automatic p removed from stab */
	}
#endif aocode

#ifndef aoend
aoend(){
	/* called after removing all automatics from stab */
	}
#endif aoend

defnam( p ) register struct symtab *p; {
	/* define the current location as the name p->sname */

	if( p->sclass == EXTDEF ){
		printf( "	.globl	%s\n", exname( p->sname ) );
		}
	if( p->sclass == STATIC && p->slevel>1 ) deflab( p->offset );
	else printf( "%s:\n", exname( p->sname ) );

	}

bycode( t, i ){
#ifdef ASSTRINGS
static	int	lastoctal = 0;
#endif

	/* put byte i+1 in a string */

	if ( nerrors ) return;
#ifdef ASSTRINGS

	i &= 077;
	if ( t < 0 ){
		if ( i != 0 )	putstr( "\"\n" );
	} else {
		if ( i == 0 ) putstr("\t.ascii\t\"");
		if ( t == '\\' || t == '"'){
			lastoctal = 0;
			printf("\\%c", t);
		}
		else if ( t < 040 || t >= 0177 ){
			lastoctal++;
			printf("\\%o",t);
		}
		else if ( lastoctal && '0' <= t && t <= '9' ){
			lastoctal = 0;
			printf("\"\n\t.ascii\t\"%c", t );
		}
		else
		{	
			lastoctal = 0;
			putchar(t);
		}
		if ( i == 077 ) putstr("\"\n");
	}
#else

	i &= 07;
	if( t < 0 ){ /* end of the string */
		if( i != 0 ) putchar( '\n' );
		}

	else { /* stash byte t into string */
		if( i == 0 ) putstr( "	.byte	" );
		else putchar( ',' );
		printf( "0x%x", t );
		if( i == 07 ) putchar( '\n' );
		}
#endif
	}

zecode( n ){
	/* n integer words of zeros */
	OFFSZ temp;
	if( n <= 0 ) return;
	printf( "	.space	%d\n", (SZINT/SZCHAR)*n );
	temp = n;
	inoff += temp*SZINT;
	}

/*ARGSUSED*/
fldal( t ) unsigned t; { /* return the alignment of field of type t */
	uerror( "illegal field type" );
	return( ALINT );
	}

/*ARGSUSED*/
fldty( p ) struct symtab *p; { /* fix up type of field p */
	;
	}

/*ARGSUSED*/
where(c){ /* print location of error  */
	/* c is either 'u', 'c', or 'w' */
	/* GCOS version */
	fprintf( stderr, "%s, line %d: ", ftitle, lineno );
	}


#ifdef REG_CHAR
/* tbl - toreg() returns a pointer to a char string
		  which is the correct  "register move" for the passed type 
 */
struct type_move {TWORD fromtype; char tostrng[8];} toreg_strs[] =
	{
	CHAR, "movsbl",
	SHORT, "movswl",
	UCHAR,	"movzbl",
	USHORT,	"movzwl",
	0, "movl"
	};

char
*toreg(type)
	TWORD type;
{
	struct type_move *p;

	for ( p=toreg_strs; p->fromtype != 0; p++)
		if (p->fromtype == type) return(p->tostrng);

	/* type not found, must be a word type */
	return(p->tostrng);
}
/* tbl */
#endif


main( argc, argv ) char *argv[]; {
#ifdef BUFSTDERR
	char errbuf[BUFSIZ];
	setbuf(stderr, errbuf);
#endif
	return(mainp1( argc, argv ));
	}

struct sw heapsw[SWITSZ];	/* heap for switches */

genswitch(p,n) register struct sw *p;{
	/*	p points to an array of structures, each consisting
		of a constant value and a label.
		The first is >=0 if there is a default label;
		its value is the label number
		The entries p[1] to p[n] are the nontrivial cases
		*/
	register i;
	register CONSZ j;
	register CONSZ unsigned range;
	register dlab, swlab;

	if( nerrors ) return;
	range = p[n].sval-p[1].sval;

	if( range <= 3*n && n>=4 ){ /* implement a direct switch */

		swlab = getlab();
		dlab = p->slab >= 0 ? p->slab : getlab();

		/*
		 *	Direct switch.  The value is already in %eax.
		 *
		 *	VAX spells this "casel r0,$lo,$range", which
		 *	bounds-checks and indexes a table of .word
		 *	offsets.  Tahoe has the same instruction.  i386
		 *	has nothing like it, so the same algorithm is
		 *	written out: subtract the lowest case, bounds
		 *	check unsigned (one "ja" covers both ends,
		 *	because a negative difference is huge
		 *	unsigned), scale to a byte index, add the table
		 *	base, and jump through the register.
		 *
		 *	Entries are absolute .long addresses.  The
		 *	original emitted self-relative .word offsets
		 *	because VAX casel wants them; that saves space
		 *	but needs a relocation the i386 assembler does
		 *	not do inside a table.  This a.out is not
		 *	position independent, so absolute is correct.
		 */
		if( p[1].sval != 0 ){
			putstr( "	subl	$" );
			printf( CONFMT, p[1].sval );
			putstr( ",%eax\n" );
			}
		putstr( "	cmpl	$" );
		printf( CONFMT, range );
		printf( ",%%eax\n	ja	LLB%d\n", dlab );
		/*
		 *	Two steps, not one: the add leaves %eax holding the
		 *	*address* of the table entry, and "jmp *%eax" jumps to
		 *	the address in the register.  The entry has to be
		 *	loaded first or the jump lands in the table itself.
		 */
		printf( "	shll	$2,%%eax\n	addl	$LLB%d,%%eax\n", swlab );
		putstr( "	movl	(%eax),%eax\n	jmp	*%eax\n" );
		printf( "	.align 2\nLLB%d:\n", swlab );
		for( i=1,j=p[1].sval; i<=n; j++) {
			if( j == p[i].sval )
				printf("	.long	LLB%d\n", p[i++].slab);
			else
				printf("	.long	LLB%d\n", dlab);
			}

		if( p->slab >= 0 ) branch( dlab );
		else printf("LLB%d:\n", dlab);
		return;

		}

	if( n>8 ) {	/* heap switch */

		heapsw[0].slab = dlab = p->slab >= 0 ? p->slab : getlab();
		makeheap(p, n, 1);	/* build heap */

		walkheap(1, n);	/* produce code */

		if( p->slab >= 0 )
			branch( dlab );
		else
			printf("LLB%d:\n", dlab);
		return;
	}

	/* debugging code */

	/* out for the moment
	if( n >= 4 ) werror( "inefficient switch: %d, %d", n, (int) (range/n) );
	*/

	/* simple switch code */

	for( i=1; i<=n; ++i ){
		/* already in r0 */

		/* AT&T: the immediate is the source operand. */
		putstr( "	cmpl	$" );
		printf( CONFMT, p[i].sval );
		printf( ",%%eax\n	je	LLB%d\n", p[i].slab );
		}

	if( p->slab>=0 ) branch( p->slab );
	}

makeheap(p, m, n)
register struct sw *p;
{
	register int q;

	q = selectheap(m);
	heapsw[n] = p[q];
	if( q>1 ) makeheap(p, q-1, 2*n);
	if( q<m ) makeheap(p+q, m-q, 2*n+1);
}

selectheap(m) {
	register int l,i,k;

	for(i=1; ; i*=2)
		if( (i-1) > m ) break;
	l = ((k = i/2 - 1) + 1)/2;
	return( l + (m-k < l ? m-k : l));
}

walkheap(start, limit)
{
	int label;


	if( start > limit ) return;
	putstr( "	cmpl	$" );
	printf( CONFMT, heapsw[start].sval);
	printf(",%%eax\n	je	LLB%d\n", heapsw[start].slab);
	if( (2*start) > limit ) {
		printf("	jmp	LLB%d\n", heapsw[0].slab);
		return;
	}
	if( (2*start+1) <= limit ) {
		label = getlab();
		printf("	jg	LLB%d\n", label);
	} else
		printf("	jg	LLB%d\n", heapsw[0].slab);
	walkheap( 2*start, limit);
	if( (2*start+1) <= limit ) {
		/*
		 *	The branch above says LLB<label>; this has to define
		 *	the same name.  It said L<label>, so every switch with
		 *	more than eight cases emitted a jump to a symbol that
		 *	was never defined -- and the assembler, not being
		 *	asked, left it undefined.
		 *
		 *	The failure mode is worth knowing: an undefined symbol
		 *	in the object sets rflag in the linker, which then
		 *	skips allocating common storage, so the linked image
		 *	reported a_bss = 0 and every bss variable landed on
		 *	top of every other.  One wrong character here cost an
		 *	afternoon and looked like a memory-management bug.
		 */
		printf("LLB%d:\n", label);
		walkheap( 2*start+1, limit);
	}
}
