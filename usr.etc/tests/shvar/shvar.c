/*
 * shvar.c -- the primitives sh's assignment path is built from, through this
 * compiler.
 *
 * `A=AA' followed by `echo $A' prints nothing, and `set' prints nothing
 * either, while /bin/echo works and `$$' and `$0' expand correctly.  sh's own
 * sources are byte-identical to 4.3BSD's (diff says so), so the fault is in
 * what sh is built from -- this compiler, this libc -- and not in sh.
 *
 * The assignment path asks four things of those primitives:
 *
 *	letter(c)		is this a name character?
 *	alphanum(c)		is this a name character or a digit?
 *	cf(s1, s2)		are these the same name?  (lookup)
 *	wdset |= alpha		does this word look like name=value?
 *
 * Each is reproduced here in the shape sh uses it -- a global char table
 * indexed by a char, a macro over a bit test, a global int accumulated with
 * |= inside a loop over a string -- and each result is printed.  A zero in
 * the output is the bug, and the line it is on says which one.
 *
 * Nothing here is a redesign of the test: it is the same expressions, so a
 * difference from the VAX compiler is a difference in this compiler.
 */

/*
 * Typedefs, not macros, and that matters: sh's mode.h declares
 *	typedef char *STRING;
 * so `REG STRING s1, s2;' introduces two pointers.  Written as a macro,
 * `register char *s1, s2;' makes s2 a plain char and *s2 is illegal -- which
 * is exactly the error this file produced on its first build.
 */
typedef char	*STRING;
typedef char	CHAR;
typedef int	INT;
#include <stdio.h>
#define	REG	register

/*
 * The table values are sh's, for the characters that matter: T_IDC is 0100
 * (letter), T_DIG is 010 (digit), and a char with QUOTE (0200) set is a
 * quoted character and is not a name character.
 */
#define	T_SPC	04
#define	T_DIP	010
#define	T_DIG	010
#define	T_IDC	0100
#define	T_QOT	0100
#define	T_ESC	0200
#define	T_SHN	040
#define	T_FNG	020
#define	T_SET	0200
#define	T_SUB	01

#define	_TAB	(T_SPC)
#define	_SPC	(T_SPC)
#define	_UPC	(T_IDC)
#define	_LPC	(T_IDC)
#define	_DIG	(T_DIG)
#define	_DQU	(T_QOT)
#define	_DOL1	(T_SUB|T_ESC)
#define	_DOL2	(T_SHN)
#define	_NUM	(T_SHN)
#define	_PCS	(T_SHN)
#define	_AST	04
#define	_EQ	02
#define	_MIN	(02|040)
#define	_PLS	(02|0200)
#define	_AT	04

#define	_IDCH	(T_IDC|T_DIG)
#define	QUOTE	0200

CHAR	_ctype2[256];

#define	digit(c)	(((c)&QUOTE)==0 && _ctype2[c]&(T_DIG))
#define	fngchar(c)	(((c)&QUOTE)==0 && _ctype2[c]&(T_FNG))
#define	letter(c)	(((c)&QUOTE)==0 && _ctype2[c]&(T_IDC))
#define	alphanum(c)	(((c)&QUOTE)==0 && _ctype2[c]&(_IDCH))
#define	setchar(c)	(((c)&QUOTE)==0 && _ctype2[c]&(T_SET))

/* One decimal number and a newline; no stdio, so the failure is legible. */
putn(n)
	INT	n;
{
	CHAR	b[16];
	REG INT	i;
	REG unsigned u;

	i = 0;
	u = n;
	if (n < 0) {
		u = -n;
		b[i++] = '-';
	}
	{
		CHAR	d[12];
		REG INT	j;

		j = 0;
		do {
			d[j++] = '0' + (u % 10);
			u /= 10;
		} while (u);
		while (j > 0)
			b[i++] = d[--j];
	}
	b[i++] = '\n';
	write(1, b, i);
}

puts9(s)
	STRING	s;
{
	REG STRING	p;
	REG INT	n;

	for (p = s, n = 0; *p++; n++)
		;
	write(1, s, n);
}

INT	cf(s1, s2)
	REG STRING s1, s2;
{
	while (*s1++ == *s2)
		if (*s2++ == 0)
			return(0);
	return(*--s1 - *s2);
}

/*
 * The table, filled the way ctype.c's initialiser fills it.  Written as
 * assignments rather than an initialiser so that a wrong initialiser on this
 * compiler cannot be mistaken for a wrong bit test.
 */
setup()
{
	REG INT	i;

	for (i = 0; i < 256; i++)
		_ctype2[i] = 0;
	_ctype2['A'] = _UPC;
	_ctype2['Z'] = _UPC;
	_ctype2['a'] = _LPC;
	_ctype2['z'] = _LPC;
	_ctype2['_'] = _UPC;
	/*
	 * Every digit, not just the ends.  The first version of this test
	 * set '0' and '9' and then asked about '5', whose slot it had never
	 * filled -- and reported a compiler bug that did not exist.  A test
	 * whose own setup is wrong accuses the compiler.
	 */
	for (i = '0'; i <= '9'; i++)
		_ctype2[i] = _DIG;
	_ctype2['='] = _EQ;
	_ctype2['!'] = _PCS;
	_ctype2['$'] = _DOL2;
	_ctype2['@'] = _AT;
	_ctype2['*'] = _AST;
	_ctype2['+'] = _PLS;
	_ctype2['-'] = _MIN;
}

/*
 * word()'s classification loop, in its own shape: a local CHAR walked over a
 * string, alpha cleared on the first non-alphanumeric, wdset accumulated with
 * |= when an '=' has been seen.
 */
INT	wdset;

classify(s)
	STRING	s;
{
	REG CHAR	c;
	INT		alpha = 1;

	wdset = 0;
	while ((c = *s++) != 0) {
		if (c == '=')
			wdset |= alpha;
		if (!alphanum(c))
			alpha = 0;
	}
	return(wdset);
}

/*
 * onebyte -- _flsbuf's unbuffered write, in the same shapes: an unsigned
 * char parameter, a char local, the local's address handed to write().
 */
onebyte(c)
	unsigned char c;
{
	char c1;

	c1 = c;
	write(1, &c1, 1);
}

main()
{
	REG INT	r;

	setup();

	puts9("ctype2[A]&IDC=");
	putn(_ctype2['A'] & T_IDC);
	puts9("ctype2[a]&IDC=");
	putn(_ctype2['a'] & T_IDC);
	puts9("ctype2[5]&DIG=");
	putn(_ctype2['5'] & T_DIG);
	puts9("ctype2[_]&IDC=");
	putn(_ctype2['_'] & T_IDC);

	puts9("letter(A)=");
	putn(letter('A') != 0);
	puts9("letter(a)=");
	putn(letter('a') != 0);
	puts9("letter(_)=");
	putn(letter('_') != 0);
	puts9("alphanum(5)=");
	putn(alphanum('5') != 0);
	puts9("digit(5)=");
	putn(digit('5') != 0);

	/*
	 * The digit case failed while the letter case passed.  These say
	 * whether the table holds the value, whether the mask is the number
	 * it should be, or whether the AND is losing it.
	 */
	puts9("T_DIG=");
	putn(T_DIG);
	puts9("T_IDC=");
	putn(T_IDC);
	puts9("raw5=");
	putn(_ctype2['5']);
	puts9("raw65=");
	putn(_ctype2['A']);
	puts9("raw200=");
	putn(_ctype2[200]);
	_ctype2[200] = 8;
	puts9("store8read=");
	putn(_ctype2[200]);
	_ctype2[201] = 64;
	puts9("store64read=");
	putn(_ctype2[201]);
	{
		INT	v;

		v = _ctype2['5'];
		puts9("and5=");
		putn(v & 8);
		puts9("and8lit=");
		putn(8 & 8);
		putn(64 & 8);
	}

	/*
	 * What is a character constant worth?  If `_ctype2['5'] = 8' stores
	 * somewhere other than `_ctype2['5']' reads, the constant is being
	 * evaluated differently in the two places -- and '5' printing
	 * anything but 53 says which.
	 */
	puts9("cc5=");
	putn('5');
	puts9("ccA=");
	putn('A');
	puts9("cc0=");
	putn('0');
	_ctype2['x'] = 8;
	puts9("x8=");
	putn(_ctype2['x']);
	_ctype2[121] = _DIG;
	puts9("121dig=");
	putn(_ctype2[121]);
	_ctype2['5'] = _DIG;
	puts9("5dig=");
	putn(_ctype2['5']);

	puts9("classify(A=AA)=");
	putn(classify("A=AA"));
	puts9("classify(AA)=");
	putn(classify("AA"));

	r = cf("A", "A");
	puts9("cf(A,A)=");
	putn(r);
	r = cf("A", "B");
	puts9("cf(A,B)=");
	putn(r < 0 ? -1 : (r > 0 ? 1 : 0));

	/* The `|=` that decides it, in isolation. */
	{
		INT	w;
		INT	alpha;

		w = 0; alpha = 1;
		w |= alpha;
		puts9("orassign=");
		putn(w);
	}

	/*
	 * stdio, in one line, as a standing record of a bug that is NOT the
	 * primitive checker's business but is worth keeping visible: a file
	 * stream's buffer pointer.
	 *
	 * Measured at a live shell and here: fputs() arrives intact, but
	 * putchar(' ') through the same stream produces garbage, `_ptr' never
	 * advances (it stays equal to `_base'), and `_base' is NULL -- which
	 * is why `echo hi there' prints `hi"there' and why dereferencing the
	 * buffer faults.  sizeof(struct _iobuf) is 20 and stdout is &_iob[1],
	 * both correct, and every replica of putc's exact shape -- struct
	 * member postincrement, cast, constant, variable, the ternary with
	 * two side effects -- works on a local buffer.
	 *
	 * So the fault is in _flsbuf's slow path or in the stream's setup,
	 * not in the code putc compiles to.  This was open when the probe was
	 * written; it now passes (HISTORY.md, "A char store still writes four
	 * bytes"), so the probe is kept as the regression test rather than as
	 * a report.
	 */
	puts9("bufptr=");
	putn((char *)stdout->_ptr - (char *)stdout->_base);
	/*
	 * Which path does _flsbuf take?  _iob[1] is initialised to
	 * `{0, NULL, NULL, 0, _IOWRT, 1}', so _base is NULL and the first
	 * putc must take the buffer-allocation path -- and if malloc()
	 * fails, the _IONBF path, which is `c1 = c; write(1, &c1, 1)'.
	 * These numbers say which.
	 */
	puts9("flag=");
	putn(stdout->_flag);
	puts9("file=");
	putn(stdout->_file);
	puts9("cnt=");
	putn(stdout->_cnt);
	puts9("bufsiz=");
	putn(stdout->_bufsiz);
	puts9("base0=");
	putn(stdout->_base == 0);
	/* force the unbuffered path the way _flsbuf's malloc failure does */
	stdout->_flag = _IOWRT | _IONBF;
	{
		REG INT	k;

		for (k = 'A'; k <= 'H'; k++)
			putc(k, stdout);
		putc('\n', stdout);
	}
	puts9("after-nbf\n");
	/*
	 * The same shapes as _flsbuf's unbuffered path, written by hand: an
	 * unsigned char parameter, a char local, the local's address given
	 * to write().  These come out CORRECT, which is what locates the
	 * fault inside _flsbuf rather than in the code such a path compiles
	 * to.
	 */
	{
		REG INT	k;

		for (k = 0; k < 4; k++)
			onebyte(k == 0 ? 'Q' : (k == 1 ? 10 : (k == 2 ? 'R' : '*')));
	}
	puts9("\n");

	puts9("ok\n");
	puts9("SHVAR-DONE\n");
	return (0);
}
