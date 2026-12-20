/*
 * f77const -- does a Fortran floating literal carry the words IEEE 754
 * defines?
 *
 *	F4a's test (AFORTPLAN1 6.F4, the constants).  F3 proved a Fortran
 *	SUBROUTINE called from C returns the right value; every value it used
 *	arrived from C.  A literal written in Fortran source is the next thing
 *	that has to work, and the only check that settles it compares BYTES:
 *	a constant rounded to six significant digits still prints as "0.1", so
 *	a test that printed decimals would pass on a wrong answer.
 *
 *	WHAT IS COMPARED.  Each Fortran subroutine assigns one literal to its
 *	output argument and returns.  The expected bytes below are IEEE 754,
 *	computed independently -- as Python struct.pack -- and written out
 *	here with the arithmetic in a comment, the same discipline chkas uses.
 *	They are NOT taken from the compiler under test.
 *
 *	TWO SHAPES PER PRECISION, and both matter:
 *
 *	  CRn / DRn   `OUT = <literal>'          the assignment form
 *	  CAn / DAn   `DATA C /<literal>/'       the pooled-constant form,
 *	                                         which is the one that goes
 *	                                         through prconr() into .data
 *
 *	A one-pass compiler may fold the assignment into an immediate, in
 *	which case the two shapes exercise different code and a defect can
 *	live in one and not the other.  Reporting both is how the difference
 *	gets seen rather than guessed at.
 *
 *	THE DISCRIMINATING VALUES.
 *
 *	  1.5        survives almost any bug -- it is exact in every format.
 *	  0.1        needs 24 bits of mantissa as a single (0x3DCCCCCD) and
 *	             53 as a double (0x3FB999999999999A); a VAX D-float
 *	             conversion does not produce either.
 *	  1.2345678  / 1.2345678901234567 differ from their six-significant-
 *	             digit decimal printout, so they are the cases that show
 *	             the `%e' format.
 *
 *	A literal that is right for the wrong reason is worse than a failure,
 *	so the cases that only check 1.5 are listed separately from those that
 *	check the low bits.
 *
 *	Always prints F77CONST DONE, even when it fails: the boot stage waits
 *	for that marker, and a correct diagnosis that times out at 300 seconds
 *	reads like a hang instead of a result.
 */

extern	int	write();
extern	void	exit();

void	cr1_(), cr2_(), cr3_(), cr4_(), ca1_(), ca3_();
void	dr1_(), dr2_(), dr3_(), dr4_(), da1_(), da3_();

static	char	out[1024];
/*
 *	NOT a bare `static char *p'.  It is NULL until something sets it, and
 *	chk()'s first act is `p = sputs(p, ...)' -- so the very first call
 *	stored through address 0:
 *
 *		page fault ... address 0, pid 6 (init) killed
 *		code: 88 02            <- mov %al,(%edx)
 *
 *	which is the same shape as the BSS bug F3 fixed (`movl v.3,%edx' then
 *	a store through it): a pointer that nothing initialised, used as an
 *	address.  Pointing it at the buffer at compile time is the fix.
 */
static	char	*p = out;
static	int	bad;
static	int	ncase;

/*
 *	Expected bytes, little-endian, low byte first.  The comment on each
 *	gives the 32-bit (or two 32-bit) word it spells out, so a reader can
 *	check it against the IEEE arithmetic without running anything.
 */
static	unsigned char	w_1_5[4]	= { 0x00, 0x00, 0xC0, 0x3F };
/*					   1.5f        = 0x3FC00000 */
static	unsigned char	w_0_1[4]	= { 0xCD, 0xCC, 0xCC, 0x3D };
/*					   0.1f        = 0x3DCCCCCD */
static	unsigned char	w_12345678[4]	= { 0x51, 0x06, 0x9E, 0x3F };
/*					   1.2345678f  = 0x3F9E0651 */
static	unsigned char	w_m2_25[4]	= { 0x00, 0x00, 0x10, 0xC0 };
/*					   -2.25f      = 0xC0100000 */

static	unsigned char	d_1_5[8]	=
	{ 0x00,0x00,0x00,0x00, 0x00,0x00,0xF8,0x3F };
/*					   1.5         = 0x3FF8000000000000 */
static	unsigned char	d_0_1[8]	=
	{ 0x9A,0x99,0x99,0x99, 0x99,0x99,0xB9,0x3F };
/*					   0.1         = 0x3FB999999999999A */
static	unsigned char	d_third[8]	=
	{ 0x55,0x55,0x55,0x55, 0x55,0x55,0xD5,0x3F };
/*					   0.3333333333333333
					               = 0x3FD5555555555555 */
static	unsigned char	d_1234568901234567[8] =
	{ 0xFB,0x59,0x8C,0x42, 0xCA,0xC0,0xF3,0x3F };
/*					   1.2345678901234567
					               = 0x3FF3C0CA428C59FB */

/*
 *	No printf in this tree yet, and a boot stage that used it would be
 *	testing stdio instead of the constants.  sputs/spnum/shx2 are ours
 *	and deliberately not libc names: a same-named definition in this
 *	object would silently satisfy a libc reference to it.
 */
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

/*
 *	chk -- compare n bytes against want, print name, expected and actual.
 *
 *	Prints both sides always.  A check that reports only "wrong" makes the
 *	next reader run the test again to find out what was wrong, and this
 *	program may only be runnable under an emulator boot.
 */
int
chk(name, n, got, want)
	char		*name;
	int		n;
	unsigned char	*got;
	unsigned char	*want;
{
	int	i, ok = 1;

	ncase++;
	/*
	 *	Reset to the start of the buffer.  Same latent overrun as
	 *	f77flow had: `p' was appended to without being reset, and this
	 *	one only survived because twelve checks fit in 1024 bytes.  The
	 *	thirteenth would not have.
	 */
	p = sputs(out, "F77CONST ");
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

	cr1_(w);	chk("cr1  REAL 1.5   ",            4, w, w_1_5);
	cr2_(w);	chk("cr2  REAL 0.1   ",            4, w, w_0_1);
	cr3_(w);	chk("cr3  REAL 1.2345678",         4, w, w_12345678);
	cr4_(w);	chk("cr4  REAL -2.25 ",            4, w, w_m2_25);
	ca1_(w);	chk("ca1  DATA REAL 1.5",         4, w, w_1_5);
	ca3_(w);	chk("ca3  DATA REAL 1.2345678",   4, w, w_12345678);

	dr1_(w);	chk("dr1  DOUBLE 1.5",            8, w, d_1_5);
	dr2_(w);	chk("dr2  DOUBLE 0.1",            8, w, d_0_1);
	dr3_(w);	chk("dr3  DOUBLE 1/3",            8, w, d_third);
	dr4_(w);	chk("dr4  DOUBLE 1.2345678901234567",
						  8, w, d_1234568901234567);
	da1_(w);	chk("da1  DATA DOUBLE 1.5",       8, w, d_1_5);
	da3_(w);	chk("da3  DATA DOUBLE 1/3",       8, w, d_third);

	p = sputs(out, "F77CONST RESULT ");
	p = spnum(p, ncase - bad);
	p = sputs(p, "/");
	p = spnum(p, ncase);
	p = sputs(p, " ok\n");
	write(1, out, p - out);

	p = sputs(out, "F77CONST DONE\n");
	write(1, out, p - out);
	exit(bad ? 1 : 0);
}
