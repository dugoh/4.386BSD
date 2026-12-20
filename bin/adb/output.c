#ifndef lint
static	char sccsid[] = "@(#)output.c	4.7 6/1/88";
#endif
/*
 *
 *	UNIX debugger
 *
 */

#include "defs.h"
#include <stdio.h>


INT		mkfault;
INT		infile;
INT		outfile = 1;
L_INT		maxpos;
L_INT		maxoff;
INT		radix = 16;

CHAR		printbuf[MAXLIN];
CHAR		*printptr = printbuf;
CHAR		*digitptr;
MSG		TOODEEP;


eqstr(s1, s2)
	REG STRING	s1, s2;
{
	REG STRING	 es1;
	WHILE *s1++ == *s2
	DO IF *s2++ == 0
	   THEN return(1);
	   FI
	OD
	return(0);
}

length(s)
	REG STRING		s;
{
	INT		n = 0;
	WHILE *s++ DO n++; OD
	return(n);
}

printc(c)
	CHAR		c;
{
	CHAR		d;
	STRING		q;
	INT		posn, tabs, p;

	IF mkfault
	THEN	return;
	ELIF (*printptr=c)==EOR
	THEN tabs=0; posn=0; q=printbuf;
	     FOR p=0; p<printptr-printbuf; p++
	     DO d=printbuf[p];
		IF (p&7)==0 ANDF posn
		THEN tabs++; posn=0;
		FI
		IF d==SP
		THEN posn++;
		ELSE WHILE tabs>0 DO *q++=TB; tabs--; OD
		     WHILE posn>0 DO *q++=SP; posn--; OD
		     *q++=d;
		FI
	     OD
	     *q++=EOR;
#ifdef EDDT
		printptr=printbuf; do putchar(*printptr++); while (printptr<q);
#else
	     write(outfile,printbuf,q-printbuf);
#endif
	     printptr=printbuf;
	ELIF c==TB
	THEN *printptr++=SP;
	     WHILE (printptr-printbuf)&7 DO *printptr++=SP; OD
	ELIF c
	THEN printptr++;
	FI
	IF printptr >= &printbuf[MAXLIN-9] THEN
		write(outfile, printbuf, printptr - printbuf);
		printptr = printbuf;
	FI
}

charpos()
{	return(printptr-printbuf);
}

flushbuf()
{	IF printptr!=printbuf
	THEN printc(EOR);
	FI
}

printf(fmat,a1)
	STRING		fmat;
	STRING		*a1;
{
	STRING		fptr, s;
	L_INT		*dptr;
	L_REAL		*rptr;
	INT		width, prec;
	CHAR		c, adj;
	L_INT		x;
	INT		decpt, n;
	L_INT		lx;
	CHAR		digits[64];

	fptr = fmat; dptr = &a1;

	WHILE c = *fptr++
	DO  IF c!='%'
	    THEN printc(c);
	    ELSE IF *fptr=='-' THEN adj='l'; fptr++; ELSE adj='r'; FI
		 width=convert(&fptr);
		 IF *fptr=='.' THEN fptr++; prec=convert(&fptr); ELSE prec = -1; FI
		 digitptr=digits;
		 /*
		  *	One argument word per conversion, always four bytes.
		  *
		  *	This is the VAX arm's arithmetic, and it is the correct
		  *	one HERE because this machine's long, its pointers and
		  *	its argument slots are all four bytes -- the same
		  *	relation the VAX arm relies on.
		  *
		  *	Upstream's non-vax arm reads `x = *vptr++' where vptr is
		  *	INT* and INT is `short', so it advances two bytes per
		  *	conversion and then hands a TRUNCATED 16-bit pointer to
		  *	%s.  It was never compiled: adb on a non-VAX was not
		  *	built from this file.  Measured here as a segfault in
		  *	length(), reached from prints("variables\n").
		  */
		 rptr = dptr; x = lx = *dptr++;
		 s = 0;
		 switch (c = *fptr++) {

		    case 'd':
		    case 'u':
			printnum(x,c,10); break;
		    case 'o':
			printoct(0,x,0); break;
		    case 'q':
			printoct(lx,-1); break;
		    case 'x':
			printdbl(lx, 0, c, 16); break;
		    /*
		     *	%R AND %r TAKE ONE WORD, and that is the whole
		     *	fix for the garbage symbol offsets.
		     *
		     *	Both used to pass `*dptr' as a second word, as though
		     *	the value were 64 bits wide and had been pushed as
		     *	two.  Nothing ever passes two: `+%R' in valpr(), and
		     *	`printf("%R", get(...))' in the backtrace, both give
		     *	one.  So the second word was whatever followed the
		     *	argument -- stack garbage -- and printdbl() took it
		     *	for the high half of a 64-bit value.
		     *
		     *	Measured: a core's pc printed correctly as
		     *	`_mark+1' and the very next line, for the same
		     *	value, printed `_mark+1600000001' -- which is
		     *	"%lx%08lx" of (0x16, 1), i.e. a stray 0x16 in the
		     *	high word.
		     *
		     *	dptr still advances: the argument has to be consumed
		     *	from the variable list either way.
		     */
		    case 'r':
			lx = x; printdbl(lx, 0, c, radix); dptr++; break;
		    case 'R':
			printdbl(lx, 0, c, radix); dptr++; break;
		    case 'Y':
			printdate(lx); dptr++; break;
		    case 'D':
		    case 'U':
			printdbl(lx, *dptr, c, 10); dptr++; break;
		    case 'O':
			printoct(lx, 0); dptr++; break;
		    case 'Q':
			printoct(lx, -1); dptr++; break;
		    case 'X':
			printdbl(lx, *dptr, 'x', 16); dptr++; break;
		    case 'c':
			printc(x); break;
		    case 's':
			s = (STRING)lx; break;
#ifndef EDDT
		    case 'f':
		    case 'F':
			/*
			 *	Upstream has two arms here: the VAX one formats
			 *	the double with sprintf("%+.16e"), the other
			 *	calls ecvt().  THIS PORT HAS NO ecvt -- it is
			 *	not in this libc -- and the sprintf form is both
			 *	upstream's and available, so it is the one used.
			 *	The libc's own %e does the float conversion,
			 *	which is where float formatting belongs.
			 */
			dptr++;
			(void)sprintf(s=digits,"%+.16e",*rptr); prec= -1; break;
#endif
		    case 'm':
			dptr--; break;	/* consumes no argument */
		    case 'M':
			width=x; break;
		    case 'T':
		    case 't':
			IF c=='T'
			THEN width=x;
			ELSE dptr--;	/* consumes no argument */
			FI
			IF width
			THEN width -= charpos()%width;
			FI
			break;
		    default:
			printc(c); dptr--;	/* unknown conversion */
		}

		IF s==0
		THEN *digitptr=0; s=digits;
		FI
		n=length(s);
		n=(prec<n ANDF prec>=0 ? prec : n);
		width -= n;
		IF adj=='r'
		THEN WHILE width-- > 0
		     DO printc(SP); OD
		FI
		WHILE n-- DO printc(*s++); OD
		WHILE width-- > 0 DO printc(SP); OD
		digitptr=digits;
	    FI
	OD
}

printdate(tvec)
	L_INT		tvec;
{
	REG INT		i;
	REG STRING	timeptr;
#ifndef EDDT
	timeptr = ctime(&tvec);
#else
	timeptr="????????????????????????";
#endif
	FOR i=20; i<24; i++ DO *digitptr++ = *(timeptr+i); OD
	FOR i=3; i<19; i++ DO *digitptr++ = *(timeptr+i); OD
} /*printdate*/

prints(s)
char *s;
{	printf("%s",s);
}

newline()
{
	printc(EOR);
}

convert(cp)
REG STRING	*cp;
{
	REG CHAR	c;
	INT		n;
	n=0;
	WHILE ((c = *(*cp)++)>='0') ANDF (c<='9') DO n=n*10+c-'0'; OD
	(*cp)--;
	return(n);
}

printnum(n,fmat,base)
	REG L_INT	n;
{
	REG CHAR	k;
	REG INT		*dptr;
	INT		digs[15];
	dptr=digs;
	IF n<0 ANDF fmat=='d' THEN n = -n; *digitptr++ = '-'; FI
	n &= 0xffff;
	WHILE n
	DO  *dptr++ = ((POS)(n&0xffff))%base;
	    n=((POS)(n&0xffff))/base;
	OD
	IF dptr==digs THEN *dptr++=0; FI
	WHILE dptr!=digs
	DO  k = *--dptr;
	    *digitptr++ = (k+(k<=9 ? '0' : 'a'-10));
	OD
}

printoct(o,s)
	L_INT		o;
	INT		s;
{
	INT		i;
	L_INT		po = o;
	CHAR		digs[12];

	IF s
	THEN IF po<0
	     THEN po = -po; *digitptr++='-';
	     ELSE IF s>0 THEN *digitptr++='+'; FI
	     FI
	FI
	FOR i=0;i<=11;i++
	DO digs[i] = po&7; po >>= 3; OD
	digs[10] &= 03; digs[11]=0;
	FOR i=11;i>=0;i--
	DO IF digs[i] THEN break; FI OD
	FOR i++;i>=0;i--
	DO *digitptr++=digs[i]+'0'; OD
}

/*
 *	printdbl -- print a value that may be 64 bits wide.
 *
 *	4.3BSD's adb has this twice: a vax version taking one 64-bit long, and
 *	a non-vax version taking two 32-bit halves.  THE NON-VAX ARM WAS NEVER
 *	COMPILED -- its body refers to `lxy', which only the vax signature
 *	declares, and its call sites disagree about arity.  So there is nothing
 *	to port, only something to write.
 *
 *	What it prints: if the high word is only sign extension (0 or -1), the
 *	value fits in 32 bits and is printed compactly -- which is what %x and
 *	%R are for and what every caller actually wants.  Otherwise the full
 *	64 bits are printed as hex, because this compiler has no 64-bit
 *	arithmetic and a WRONG decimal is worse than an exact hex.  A debugger
 *	that shows 0x3ff0000000000000 for 1.0 has told the truth.
 *
 *	`a' is the word at the LOWER address: on this little-endian machine,
 *	the low half.
 */
printdbl(a, b, fmat, base)
	L_INT a, b;
	char fmat;
	int base;
{
	register char *cp1;
	char	dbuf[40];

	if (b == 0 || b == -1) {
		(void)sprintf(dbuf, base == 16 ? "%x" : "%ld", a);
	} else {
		/*
		 *	A real 64-bit value.  This compiler has no 64-bit
		 *	division, so the exact form is hex: a wrong decimal is
		 *	worse than an exact hex.
		 */
		(void)sprintf(dbuf, "%lx%08lx", b, a);
	}
	/*
	 *	Digit by digit into adb's own buffer, advancing as it goes --
	 *	the shape upstream's printnum uses, because `digitptr' is the
	 *	shared cursor the width/padding code reads afterwards.
	 */
	for (cp1 = dbuf; *cp1; )
		*digitptr++ = *cp1++;
}

#define	MAXIFD	5
struct {
	int	fd;
	int	r9;
} istack[MAXIFD];
int	ifiledepth;

iclose(stack, err)
{
	IF err
	THEN	IF infile
		THEN	close(infile); infile=0;
		FI
		WHILE --ifiledepth >= 0
		DO	IF istack[ifiledepth].fd
			THEN	close(istack[ifiledepth].fd);
			FI
		OD
		ifiledepth = 0;
	ELIF stack == 0
	THEN	IF infile
		THEN	close(infile); infile=0;
		FI
	ELIF stack > 0
	THEN	IF ifiledepth >= MAXIFD
		THEN	error(TOODEEP);
		FI
		istack[ifiledepth].fd = infile;
		istack[ifiledepth].r9 = var[9];
		ifiledepth++;
		infile = 0;
	ELSE	IF infile
		THEN	close(infile); infile=0;
		FI
		IF ifiledepth > 0
		THEN	infile = istack[--ifiledepth].fd;
			var[9] = istack[ifiledepth].r9;
		FI
	FI
}

oclose()
{
	IF outfile!=1
	THEN	flushbuf(); close(outfile); outfile=1;
	FI
}

endline()
{

	if (maxpos <= charpos())
		printf("\n");
}
