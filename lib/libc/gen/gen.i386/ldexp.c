/*
 * ldexp.c -- value * 2**exp.
 *
 * 4.3BSD keeps this in the machine's floating-point directory
 * (gen/gen.vax/ldexp.s, gen/gen.tahoe/ldexp.s) because scaling by a power of
 * two is a machine operation: on the VAX it is an exponent-field adjustment,
 * and on the i386 the x87 has FSCALE for exactly this.  Neither is reachable
 * from this compiler -- there is no inline assembly -- so this is the C
 * counterpart, in the same spirit as modf.c beside it.
 *
 * Binary exponentiation rather than a loop of single doublings: the exponent
 * is applied a bit at a time, so a magnitude of n takes log2(n) multiplies
 * instead of n.  That matters because atof() calls this with a decimal
 * exponent it has already folded in, and "1e300" would otherwise be three
 * hundred multiplies.
 *
 * No range checking.  The x87 double has an 11-bit exponent; a caller asking
 * for 2**100000 gets an infinity, which is what the hardware would give.  It
 * is not this function's business to second-guess that.
 */

double
ldexp(x, exp)
	double x;
	int exp;
{
	register double result, base;

	result = 1.0;

	/*
	 * A negative exponent is the reciprocal, built by multiplying by
	 * powers of 0.5 rather than dividing by powers of 2 -- same value,
	 * one operation per step instead of two.
	 */
	base = (exp < 0) ? 0.5 : 2.0;
	if (exp < 0)
		exp = -exp;

	while (exp != 0) {
		if (exp & 1)
			result *= base;
		exp >>= 1;
		if (exp != 0)
			base *= base;
	}
	return (x * result);
}
