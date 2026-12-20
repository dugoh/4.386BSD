/*	@(#)macdefs.h	1.6	(Berkeley)	5/22/88	*/

#if defined(pdp11) || defined(vax)
#define makecc(val,i)  lastcon |= val<<(8*i);  /* pdp-11 womp next char  */
#else
#define makecc(val,i)	lastcon = i ? (val<<8)|lastcon : val
#endif

# define  ARGINIT 288 /* initial offset for arguments */
# define  AUTOINIT 0   /* initial automatic offset */

/*
 *	FPREG_RESERVE -- ZERO, AND THAT IS THE HONEST VALUE HERE.
 *
 *	lib/mip/pftn.c uses it to keep automatics out of the band of frame
 *	that the i386 back end reserves for x87 scratch:
 *
 *		if( autooff < FPREG_RESERVE ) autooff = FPREG_RESERVE;
 *		...
 *		autooff = FPREG_RESERVE;
 *
 *	That is a CODE GENERATION concern.  lint generates no code and
 *	allocates no frame: its autooff is a number in a symbol table and
 *	nothing reads it back.  So the value is meaningless to lint, and
 *	zero is the one that changes nothing -- it is exactly lint's own
 *	AUTOINIT above, so pftn.c's offsets are what they were before this
 *	port touched that file for the i386.
 *
 *	WHY NOT COPY pcc.i386's VALUE.  lib/pcc/pcc.i386/macdefs.h has
 *
 *		#define FPREG_RESERVE	(128*SZCHAR)
 *
 *	and that number belongs there, where a frame is really laid out.
 *	lint's macdefs.h is a deliberately reduced stub -- the size and
 *	alignment names above are `extern int' variables, and locctr(),
 *	getlab(), bccode() and econvert() are stubbed to nothing "for
 *	functions irrelevant to lint" -- and this file is authoritative for
 *	lint's build.  Mirroring an architecture-specific constant into it
 *	would couple lint to the i386 back end's register allocation and
 *	drift silently whenever that changes.
 *
 *	The one name lint genuinely cannot do without is this one, because
 *	pftn.c names it unconditionally -- every other machine-dependent
 *	identifier it touches is inside an #ifdef (BACKAUTO, LCOMM,
 *	RTOLBYTES, SPRECC, ADDROREG, ENUMSIZE, PRTDCON).  Measured: with
 *	this define added, `make' in usr.bin/lint compiles pftn.c and links
 *	lpass1.
 */
# define  FPREG_RESERVE 0
extern int  SZCHAR;
extern int  SZINT;
extern int  SZFLOAT;
extern int  SZDOUBLE;
extern int  SZLONG;
extern int  SZSHORT;
extern int SZPOINT;
extern int ALCHAR;
extern int ALINT;
extern int ALFLOAT;
extern int ALDOUBLE;
extern int ALLONG;
extern int ALSHORT;
extern int ALPOINT;
extern int ALSTRUCT;
# define SAVEADJUST 0 /* bits of adjustment required for stackframe */


/* type (INT OR LONG) big enough to hold pointers */


/*	size in which constants are converted */
/*	should be long if feasable */

# define CONSZ long
# define U_CONSZ unsigned long
# define CONFMT "%Ld"
# define CONOFMT "%Lo"
# define LABFMT	"L%d"

/*	size in which offsets are kept
/*	should be large enough to cover address space in bits
*/

# define OFFSZ long

/* 	character set macro */

# define  CCTRANS(x) x

/*	register cookie for stack pointer */

# define STKREG 9

/*	maximum and minimum register variable values */

# define MAXRVAR 1000
# define MINRVAR 1

/* macros carried over from the PCC */
# define ncopy(q, p)	((q)->in = (p)->in)

/* many macro definitions for functions irrelevant to lint */

# define locctr(n) 0
# define getlab() 10
# define genswitch( x,y)
# define bccode()
# define cendarg()
# define incode(a,s) (inoff += (s))
# define fincode(a,s) (inoff += (s) )
# define vfdzero(n) (inoff += (n))
# define aobeg()
# define aoend()
# define econvert(p)

# ifndef unix
# define NOFORTRAN  {extern int pflag; if(pflag) werror( "fortran keyword nonportable" );}
# else
# define NOFORTRAN { werror( "fortran keyword nonportable" ); }
# endif

# define LINT
