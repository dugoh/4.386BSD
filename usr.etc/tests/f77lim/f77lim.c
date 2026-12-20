/*
 * f77lim -- does Fortran's constant folder know where each type ENDS?
 *
 *	WHY THIS EXISTS, AND WHY IT IS NOT f77const.
 *
 *	f77const proves the MANTISSA: 0.1 as a REAL is 0x3DCCCCCD and not the
 *	nearest VAX D-float.  It says nothing about the BOUNDS, and the bounds
 *	were a separate fault with a separate cause.
 *
 *	This port's f77pass1 was built with `-DHERE=VAX -DTARGET=I386` -- the
 *	cross pairing -- and conv.c puts its constant-fold limits under
 *	`#if HERE == VAX` as VAX D-float BIT PATTERNS:
 *
 *		dmaxword {0xfeff47ff,0xffffffff}    dminword {0x00ffc800,...}
 *		dmaxint  {0xffff4fff,0xfffffeff}    dminint  {0x0000d000,...}
 *		dmaxreal {0xffff7fff,0xffff7fff}    dminreal {0xffffffff,...}
 *
 *	Read as IEEE 754 doubles on this machine, ALL SIX ARE NaN.  Every
 *	`x.d >= *minp && x.d <= *maxp' test is therefore false, and the IEEE
 *	bounds the port wrote in the `#else' branch -- 32767, -32768,
 *	2147483647, 3.4028234663852886e38 -- had never been compiled, let
 *	alone used.
 *
 *	So this test is exactly the one whose absence let that survive: a
 *	value AT each type's limit, stored, compared BY BYTE.  A folder that
 *	compares against NaN either refuses these (a compile error) or stores
 *	something that is not the limit, and both show here.
 *
 *	WHAT IT DOES NOT DO: a value ONE STEP PAST each limit.  That is the
 *	other half -- it must be REFUSED -- and it cannot be checked from
 *	inside a program that has to compile.  It belongs in the harness, as
 *	a compile that is required to fail.
 *
 *	Expected bytes are little-endian, worked out by hand from the IEEE
 *	and two's-complement definitions, with the word in a comment.  They
 *	are not taken from the compiler under test.
 */

extern	int	write();
extern	void	exit();

void	ii2_(), in2_(), di2_(), ii4_(), in4_(), di4_(), rmx_(), rcv_();

static	char	out[1024];
/*
 *	NOT a bare `static char *p' -- see f77const, where that cost a page
 *	fault at address 0.  The pointer points at the buffer at compile time.
 */
static	char	*p = out;
static	int	bad;
static	int	ncase;

/*
 *	INTEGER*2: 32767 = 0x7FFF, -32768 = 0x8000.  Two bytes, because that
 *	is what the argument is.
 */
static	unsigned char	i2_32767[2]	= { 0xFF, 0x7F };
static	unsigned char	i2_m32768[2]	= { 0x00, 0x80 };

/*
 *	INTEGER*4: 2147483647 = 0x7FFFFFFF, -2147483648 = 0x80000000.
 */
static	unsigned char	i4_2147483647[4]	=
	{ 0xFF, 0xFF, 0xFF, 0x7F };
/*					   0x7FFFFFFF */
static	unsigned char	i4_m2147483648[4]	=
	{ 0x00, 0x00, 0x00, 0x80 };
/*					   0x80000000 */

/*
 *	REAL: the largest finite single, 0x7F7FFFFF -- the exact value, not
 *	the 3.4e38 that is usually written for it.  A bound one ULP loose
 *	would admit a literal that converts to an infinity.
 */
static	unsigned char	r_max[4]	= { 0xFF, 0xFF, 0x7F, 0x7F };
/*					   FLT_MAX = 0x7F7FFFFF */
static	unsigned char	r_1_5[4]	= { 0x00, 0x00, 0xC0, 0x3F };
/*					   1.5f    = 0x3FC00000 */

char	*
sputs(s, t)
	char	*s, *t;
{
	while (*t)
		*s++ = *t++;
	*s = '\0';
	return (s);
}

char	*
spnum(s, n)
	char	*s;
	int	n;
{
	char	tmp[12];
	int	i = 0;

	if (n < 0) {
		*s++ = '-';
		n = -n;
	}
	do {
		tmp[i++] = '0' + n % 10;
		n /= 10;
	} while (n);
	while (i)
		*s++ = tmp[--i];
	*s = '\0';
	return (s);
}

static	char	hexdig[] = "0123456789abcdef";

char	*
shx2(s, b)
	char		*s;
	unsigned char	b;
{
	*s++ = hexdig[(b >> 4) & 0xF];
	*s++ = hexdig[b & 0xF];
	*s = '\0';
	return (s);
}

int
chk(name, n, got, want)
	char		*name;
	int		n;
	unsigned char	*got;
	unsigned char	*want;
{
	int	i, ok = 1;

	ncase++;
	p = sputs(out, "F77LIM  ");
	p = sputs(p, name);
	p = sputs(p, " exp ");
	for (i = 0; i < n; i++)
		p = shx2(p, want[i]);
	p = sputs(p, " got ");
	for (i = 0; i < n; i++)
		p = shx2(p, got[i]);
	for (i = 0; i < n; i++)
		if (got[i] != want[i])
			ok = 0;
	p = sputs(p, ok ? " ok\n" : " BAD\n");
	write(1, out, p - out);
	if (!ok)
		bad++;
	return (ok);
}

main()
{
	char	w[8];

	ii2_(w);	chk("ii2  INTEGER*2  32767 ",   2, w, i2_32767);
	in2_(w);	chk("in2  INTEGER*2 -32768 ",   2, w, i2_m32768);
	di2_(w);	chk("di2  DATA*2   32767   ",   2, w, i2_32767);

	ii4_(w);	chk("ii4  INTEGER*4  2147483647", 4, w, i4_2147483647);
	in4_(w);	chk("in4  INTEGER*4 -2147483648", 4, w, i4_m2147483648);
	di4_(w);	chk("di4  DATA*4   min      ", 4, w, i4_m2147483648);

	rmx_(w);	chk("rmx  REAL FLT_MAX      ", 4, w, r_max);
	rcv_(w);	chk("rcv  REAL 1.5          ", 4, w, r_1_5);

	p = sputs(out, "F77LIM RESULT ");
	p = spnum(p, ncase - bad);
	p = sputs(p, "/");
	p = spnum(p, ncase);
	p = sputs(p, " ok\n");
	write(1, out, p - out);

	p = sputs(out, "F77LIM DONE\n");
	write(1, out, p - out);
	exit(bad ? 1 : 0);
}
