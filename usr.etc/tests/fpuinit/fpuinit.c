/*
 * fpuinit -- does exec give the new image a clean x87?
 *
 *	A program that selects a rounding mode is entitled to it for as long
 *	as it runs, and to have it forgotten when it is replaced.  exec did
 *	not forget: u_fpsaved rode across the boundary, so the successor
 *	inherited the predecessor's control word -- and with it the rounding
 *	mode, the exception masks and, if the predecessor left anything on
 *	the x87 stack, its registers too.
 *
 *	The measurement is the control word, because it survives both ways
 *	the state can reach the new image.  If the predecessor's FPU was
 *	still live, its hardware control word is what the successor's first
 *	x87 instruction sees; if it was saved instead, fpu_nm() reloads the
 *	saved control word from u_fpsave.  Either way an exec that does not
 *	reset shows 0x0f7f (round toward zero) and one that resets shows the
 *	default 0x037f.
 *
 *	So the test sets round-toward-zero, checks it stuck, and execs
 *	itself with "-c".  The child reads and reports its own control word.
 *	Using the same binary twice means there is nothing extra to install
 *	and nothing to guess about the medium's layout.
 */

#include <stdio.h>

extern	void	fpucwget();	/* fpuinit.s: fnstcw into the pointed-to int */
extern	void	fpucwset();	/* fpuinit.s: fldcw from the pointed-to int */
extern	int	execv();
extern	void	exit();

#define	DEFCW	0x037f		/* round to nearest, all exceptions masked */
#define	RTZCW	0x0f7f		/* the same with RC=11: round toward zero */

int	cw;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	long n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

putch(c)
	char c;
{

	write(1, &c, 1);
}

/*
 * puth -- the control word reads better in hex; it is a bit field, not a
 *	quantity.
 */
puth(n)
	int n;
{
	char *d = "0123456789abcdef";
	int i, sh;

	put("0x");
	for (i = 3; i >= 0; i--) {
		sh = (i * 4);
		putch(d[(n >> sh) & 0xf]);
	}
}

main(argc, argv)
	int argc;
	char **argv;
{
	int want;
	char *av[3];

	if (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'c') {
		cw = 0;
		fpucwget(&cw);
		cw &= 0xffff;
		put("FPUINIT CHILD-CW ");
		puth(cw);
		put("\n");
		if (cw == DEFCW)
			put("FPUINIT CLEAN\n");
		else
			put("FPUINIT INHERITED\n");
		put("FPUINIT DONE\n");
		exit(0);
	}

	put("FPUINIT START\n");

	cw = 0;
	fpucwget(&cw);
	put("FPUINIT START-CW ");
	puth(cw & 0xffff);
	put("\n");

	want = RTZCW;
	fpucwset(&want);
	cw = 0;
	fpucwget(&cw);
	cw &= 0xffff;
	put("FPUINIT SET-CW ");
	puth(cw);
	put("\n");
	if (cw != RTZCW) {
		put("FPUINIT SET-FAIL\n");
		put("FPUINIT DONE\n");
		exit(1);
	}

	/*
	 *	Replace ourselves.  The path is /etc/init because that is where the
	 *	gate plants the program it names in INITPROG -- a test program
	 *	is not in the /usr/bin list the medium installs, and a wrong
	 *	path here reads as "exec is broken" rather than "the test asked
	 *	for a file that is not there".  Measured once already.
	 */
	av[0] = "/etc/init";
	av[1] = "-c";
	av[2] = (char *)0;
	(void)execv("/etc/init", av);

	put("FPUINIT EXEC-FAIL\n");
	put("FPUINIT DONE\n");
	exit(1);
}
