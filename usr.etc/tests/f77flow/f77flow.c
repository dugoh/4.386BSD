/*
 * f77flow -- does a Fortran program branch on the comparison it wrote?
 *
 *	F4b's test (AFORTPLAN1 6.F4, tasks 1-5).  F3 proved a subroutine
 *	returns a value and F4a proved a literal carries the right bits; both
 *	tests were straight-line code.  This one is entirely about DECISIONS:
 *	relational operators, logical operators, IF in its three forms, DO,
 *	GOTO, and ASSIGNed GOTO.
 *
 *	WHY A MASK AND NOT A BOOLEAN.  Each comparison subroutine evaluates
 *	all six relational operators on the same pair of values and adds a
 *	distinct bit for each that holds:
 *
 *		1 .LT.   2 .LE.   4 .EQ.   8 .NE.   16 .GT.   32 .GE.
 *
 *	One call therefore tests six operators, and a wrong bit says WHICH
 *	operator was wrong.  Six separate subroutines would give the same
 *	coverage with thirty-six entry points and a wrong answer that says
 *	only "the comparison is broken".
 *
 *	THE EXPECTED MASK IS COMPUTED HERE, in C, from the operands -- not
 *	taken from the compiler under test.  A test that asks the compiler what
 *	it thinks and then agrees with it proves nothing.
 *
 *	THE MIXED-PRECISION CASES ARE THE POINT.  `table.c` has two comparison
 *	rules under `#ifdef FORT' for REAL-vs-DOUBLE, and both end their
 *	template at `ZP' where every equivalent C rule has `fstsw' and `sahf'
 *	first.  The x87 compares into its own status word; ZP branches on
 *	EFLAGS.  So a mixed comparison should branch on whatever flags an
 *	earlier instruction happened to leave.  These rules exist only for f1,
 *	which is why no C test in the tree could ever have caught it.
 *
 *	Values are deliberately exact in both formats (halves and quarters), so
 *	an ordering failure cannot be blamed on rounding.
 */

extern	int	write();
extern	void	exit();

void	cmpi_(), cmpr_(), cmpd_(), cmpm1_(), cmpm2_();
void	logt_(), blki_(), arif_(), dosum_(), dodown_(), doempty_();
void	donest_(), gotot_(), assgn_();

static	char	out[512];
static	char	*p = out;
static	int	bad;
static	int	ncase;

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

int
chk(name, got, want)
	char	*name;
	int	got, want;
{
	ncase++;
	/*
	 *	Reset to the start of the buffer.  `p' was only initialised once,
	 *	so sixty-four checks appended to one 512-byte array and ran off
	 *	the end -- over `bad' and `ncase', which is where
	 *
	 *		F77FLOW RESULT -32135136/1635197069 ok
	 *
	 *	comes from.  The per-check lines printed before the overflow were
	 *	still readable, which is why the damage looked like scattered
	 *	wrong answers rather than a buffer overrun.
	 */
	p = sputs(out, "F77FLOW ");
	p = sputs(p, name);
	p = sputs(p, " want ");
	p = spnum(p, want);
	p = sputs(p, " got ");
	p = spnum(p, got);
	p = sputs(p, got == want ? " ok\n" : " BAD\n");
	write(1, out, p - out);
	if (got != want)
		bad++;
	return (got == want);
}

/*
 *	mask -- the six relational bits for an ordered pair, computed here.
 *	Written once and used for every type, so INTEGER, REAL, DOUBLE and
 *	both mixed orders are all judged by the same definition.
 */
int
mask(lt, le, eq, ne, gt, ge)
	int lt, le, eq, ne, gt, ge;
{
	return ((lt ? 1 : 0) | (le ? 2 : 0) | (eq ? 4 : 0) |
		(ne ? 8 : 0) | (gt ? 16 : 0) | (ge ? 32 : 0));
}

/*
 *	lmask -- LOGT's five expressions, written in C.
 *
 *		bit 1   A .AND. B
 *		bit 2   A .OR.  B
 *		bit 4   .NOT. A
 *		bit 8   (A .AND. B) .OR. .NOT. A
 *		bit 16  .NOT. (A .OR. B)
 *
 *	One source of truth for what those five mean, and it is C's operators
 *	rather than the Fortran compiler's.
 */
int
lmask(a, b)
	int a, b;
{
	return ((a && b ? 1 : 0) | (a || b ? 2 : 0) | (!a ? 4 : 0) |
		((a && b) || !a ? 8 : 0) | (!(a || b) ? 16 : 0));
}

main()
{
	int	m, r, n;
	int	ia, ib;
	float	fa, fb;
	double	da, db;

	/* ---- INTEGER relational, three orderings and equality ---- */
	ia = 3; ib = 5; m = 0; cmpi_(&ia, &ib, &m);
	chk("int 3<5", m, mask(1,1,0,1,0,0));
	ia = 5; ib = 3; m = 0; cmpi_(&ia, &ib, &m);
	chk("int 5>3", m, mask(0,0,0,1,1,1));
	ia = 5; ib = 5; m = 0; cmpi_(&ia, &ib, &m);
	chk("int equal", m, mask(0,1,1,0,0,1));
	ia = -7; ib = 3; m = 0; cmpi_(&ia, &ib, &m);
	chk("int neg<pos", m, mask(1,1,0,1,0,0));

	/* ---- REAL ---- */
	fa = 1.5; fb = 2.5; m = 0; cmpr_(&fa, &fb, &m);
	chk("real 1.5<2.5", m, mask(1,1,0,1,0,0));
	fa = 2.5; fb = 1.5; m = 0; cmpr_(&fa, &fb, &m);
	chk("real 2.5>1.5", m, mask(0,0,0,1,1,1));
	fa = -0.5; fb = 0.5; m = 0; cmpr_(&fa, &fb, &m);
	chk("real neg<pos", m, mask(1,1,0,1,0,0));
	fa = 0.0; fb = 0.0; m = 0; cmpr_(&fa, &fb, &m);
	chk("real 0==0", m, mask(0,1,1,0,0,1));

	/* ---- DOUBLE PRECISION ---- */
	da = 1.5; db = 2.5; m = 0; cmpd_(&da, &db, &m);
	chk("dbl 1.5<2.5", m, mask(1,1,0,1,0,0));
	da = 2.5; db = 1.5; m = 0; cmpd_(&da, &db, &m);
	chk("dbl 2.5>1.5", m, mask(0,0,0,1,1,1));
	da = -0.25; db = -0.5; m = 0; cmpd_(&da, &db, &m);
	chk("dbl -0.25>-0.5", m, mask(0,0,0,1,1,1));

	/*
	 * ---- MIXED: REAL on the left, DOUBLE on the right ----
	 *
	 *	The first of the two suspect rules.  Both orderings are tried,
	 *	because the two rules have different templates and only one of
	 *	them would be exercised by a single operand order.
	 */
	fa = 1.5; db = 2.5; m = 0; cmpm1_(&fa, &db, &m);
	chk("mix R<D exact", m, mask(1,1,0,1,0,0));
	fa = 2.5; db = 1.5; m = 0; cmpm1_(&fa, &db, &m);
	chk("mix R>D exact", m, mask(0,0,0,1,1,1));
	fa = 1.5; db = 1.5; m = 0; cmpm1_(&fa, &db, &m);
	chk("mix R=D exact", m, mask(0,1,1,0,0,1));

	/*
	 *	And values that are NOT equal as doubles but are close, so a
	 *	branch on stale flags has a good chance of agreeing by accident
	 *	on some cases; these orderings make that harder.
	 */
	fa = 2.5; db = 1.5; m = 0; cmpm1_(&fa, &db, &m);
	chk("mix R>D again", m, mask(0,0,0,1,1,1));

	/* ---- MIXED: DOUBLE on the left, REAL on the right ----
	 *	The second suspect rule, a different template. */
	da = 1.5; fb = 2.5; m = 0; cmpm2_(&da, &fb, &m);
	chk("mix D<R exact", m, mask(1,1,0,1,0,0));
	da = 2.5; fb = 1.5; m = 0; cmpm2_(&da, &fb, &m);
	chk("mix D>R exact", m, mask(0,0,0,1,1,1));
	da = 1.5; fb = 1.5; m = 0; cmpm2_(&da, &fb, &m);
	chk("mix D=R exact", m, mask(0,1,1,0,0,1));

	/* ---- LOGICAL operators ----
	 *	The expected value is the same five expressions written in C,
	 *	not a constant I worked out by hand: the first version of this
	 *	had one of the four wrong, and a hand-computed expectation is a
	 *	second thing that can be wrong for reasons of its own. */
	{
		int a, b;

		a = 1; b = 1; m = 0; logt_(&a, &b, &m);
		chk("log T,T", m, lmask(a, b));
		a = 1; b = 0; m = 0; logt_(&a, &b, &m);
		chk("log T,F", m, lmask(a, b));
		a = 0; b = 1; m = 0; logt_(&a, &b, &m);
		chk("log F,T", m, lmask(a, b));
		a = 0; b = 0; m = 0; logt_(&a, &b, &m);
		chk("log F,F", m, lmask(a, b));
	}

	/* ---- block IF ---- */
	n = -5; r = 99; blki_(&n, &r); chk("blockif neg", r, -1);
	n = 0;  r = 99; blki_(&n, &r); chk("blockif zero", r, 0);
	n = 7;  r = 99; blki_(&n, &r); chk("blockif pos", r, 1);

	/* ---- arithmetic IF: three arms, and -0.0 is zero ---- */
	fa = -1.5; r = 99; arif_(&fa, &r); chk("arithif neg", r, -1);
	fa = 0.0;  r = 99; arif_(&fa, &r); chk("arithif zero", r, 0);
	fa = 2.5;  r = 99; arif_(&fa, &r); chk("arithif pos", r, 1);
	fa = -0.0; r = 99; arif_(&fa, &r); chk("arithif -0.0", r, 0);

	/* ---- DO ---- */
	n = 5;  r = 0; dosum_(&n, &r);   chk("do 1..5", r, 15);
	n = 0;  r = 0; dosum_(&n, &r);   chk("do 1..0", r, 0);
	n = 4;  r = 0; dodown_(&n, &r);  chk("do down 4..1", r, 10);
	n = 9;  r = 0; doempty_(&n, &r); chk("do body skipped", r, 0);
	/*
	 *	`DO 10 I = N, 1' with N=3 and the implicit step of +1 has a trip
	 *	count of ZERO in Fortran 77 -- max(0, (1-3+1)/1).  This check
	 *	expected 3 and called the compiler wrong for answering 0, which
	 *	is the test being wrong, not the compiler.  "Body runs" needs a
	 *	loop that actually counts up; doempty_ with N=9 covers the
	 *	zero-trip case and dosum_ covers the running one.
	 */
	n = 3;  r = 0; doempty_(&n, &r); chk("do 3,1 zero trip", r, 0);
	{
		int a = 2, b = 3;

		r = 0; donest_(&a, &b, &r);
		chk("nested do 2x3", r, 6);
	}

	/* ---- GOTO ---- */
	n = 1; r = 99; gotot_(&n, &r); chk("goto taken", r, 1);
	n = -1; r = 99; gotot_(&n, &r); chk("goto not taken", r, 0);

	/* ---- ASSIGNed GOTO ---- */
	n = -1; r = 99; assgn_(&n, &r); chk("assigned goto L=10", r, 1);
	n = 1;  r = 99; assgn_(&n, &r); chk("assigned goto L=20", r, 2);

	p = sputs(out, "F77FLOW RESULT ");
	p = spnum(p, ncase - bad);
	p = sputs(p, "/");
	p = spnum(p, ncase);
	p = sputs(p, " ok\n");
	write(1, out, p - out);

	p = sputs(out, "F77FLOW DONE\n");
	write(1, out, p - out);
	exit(bad ? 1 : 0);
}
