/*
 * f77frame -- can a double expression overwrite a stack automatic?
 *
 *	The x87 scratch slots live at -64 through -128(%ebp).  fpregaddr()
 *	and fpreg_cw() hand them out by register number, so they are not in
 *	maxoff and the allocator had no reason to avoid them -- while C
 *	automatics were handed out from AUTOINIT, twelve bytes below %ebp,
 *	straight down through that band.
 *
 *	The defect was found once, in libm's drem: px lived at -64(%ebp), a
 *	magnitude constant was built there, and the next *px faulted -- which
 *	surfaced as sin(0.0) failing, because sin calls drem.  The repair was
 *	to move the arithmetic into another function.  This replaces it.
 *
 *	The shape: sixteen int automatics, which fill the band, then one
 *	double multiply, then all sixteen read back and summed.  The values
 *	come from the argument so nothing folds away.
 */

extern	int	write();
extern	void	exit();

static	char	out[256];
static	char	*p = out;
static	int	bad;

char *
sputs(s, t)
	char	*s, *t;
{
	while (*t)
		*s++ = *t++;
	*s = '\0';
	return (s);
}

char *
spnum(s, n)
	char	*s;
	int	n;
{
	char	tmp[12];
	int	i = 0;
	int	neg = 0;

	if (n < 0) {
		neg = 1;
		n = -n;
	}
	do {
		tmp[i++] = '0' + n % 10;
		n /= 10;
	} while (n);
	while (i)
		*s++ = tmp[--i];
	*s = neg ? '-' : '\0';
	return (s);
}

/*
 *	haz -- the frame under test.  Returns the product; the sum of every
 *	automatic read AFTER the double arithmetic comes back through *sum.
 */
double
haz(r, sum)
	int	r;
	int	*sum;
{
	int	a1, a2, a3, a4, a5, a6, a7, a8;
	int	a9, a10, a11, a12, a13, a14, a15, a16;
	double	d;

	a1  = r + 1;
	a2  = r + 2;
	a3  = r + 3;
	a4  = r + 4;
	a5  = r + 5;
	a6  = r + 6;
	a7  = r + 7;
	a8  = r + 8;
	a9  = r + 9;
	a10 = r + 10;
	a11 = r + 11;
	a12 = r + 12;
	a13 = r + 13;
	a14 = r + 14;
	a15 = r + 15;
	a16 = r + 16;

	d = (double)a1;
	d = d * 3.0;

	*sum = a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8
	     + a9 + a10 + a11 + a12 + a13 + a14 + a15 + a16;
	return (d);
}

main()
{
	double	d;
	int	r, sum;

	r = 0;
	sum = 0;
	d = haz(r, &sum);

	p = sputs(out, "F77FRAME sum exp 136 got ");
	p = spnum(p, sum);
	p = sputs(p, sum == 16 * r + 136 ? " ok\n" : " BAD\n");
	write(1, out, p - out);
	if (sum != 16 * r + 136)
		bad++;

	p = sputs(out, "F77FRAME DONE\n");
	write(1, out, p - out);
	exit(bad ? 1 : 0);
}
