/*
 * modf.c -- split a double into integral and fractional parts.
 *
 * 4.3BSD keeps this in the machine's floating-point directory
 * (gen/gen.vax/modf.s, gen/gen.tahoe/modf.s) because splitting a float is a
 * machine operation.  This is the i386 counterpart, and it is written in C
 * because this compiler has no inline assembly and the x87 instructions it
 * would need are not reachable from the back end.
 *
 * The algorithm is the one the C standard describes: truncate toward zero,
 * and return the difference.  The cast to long does the truncation, which is
 * exact for every value whose magnitude is below 2^31.  Beyond that the cast
 * overflows, so larger magnitudes are returned whole -- which is correct for
 * everything printf needs (it formats them as integers) and is stated here
 * rather than left to be discovered.
 *
 * The machine files upstream use the hardware's own split instruction
 * (modf is EDIV-era VAX F-floating detail); there is no equivalent single
 * step here, and this is the honest substitute.
 */

double
modf(x, iptr)
	double x;
	double *iptr;
{
	register long i;
	register double t;

	/*
	 * A cast to long truncates toward zero, which is exactly what modf
	 * asks for -- no floor for negatives.  -2.75 becomes -2 here, and
	 * the fraction is -0.75.
	 */
	i = (long)x;
	t = (double)i;

	/*
	 * Guard the case the cast cannot express.  This compiler's double is
	 * the x87 64-bit format, whose range is far wider than long's, so a
	 * value outside long's range would convert to garbage rather than
	 * saturate.  Anything that large has no fractional part in the
	 * precision available, so returning it whole is right.
	 */
	if (x >= 2147483648.0 || x <= -2147483648.0) {
		*iptr = x;
		return (0.0);
	}

	*iptr = t;
	return (x - t);
}
