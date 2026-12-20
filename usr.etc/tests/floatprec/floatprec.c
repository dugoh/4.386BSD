/*
 * floatprec -- in what precision does this compiler compute a float
 * expression?
 *
 *	K&R C is explicit about this: a float operand is converted to
 *	double, and an arithmetic result is computed in double.  The value
 *	below is chosen so the two behaviours cannot be confused: 2^24 is
 *	the largest single-precision integer whose successor it can also
 *	represent, so in SINGLE precision
 *
 *		16777216.0 + 1.0 == 16777216.0		(the 1 is lost)
 *
 *	and in DOUBLE precision it is 16777217.0.  Both operands are float
 *	variables and the sum is assigned to a double, so this is exactly
 *	the "intermediate result" the language talks about -- nothing here
 *	is constant-folded, since a and b are variables.
 *
 *	The gate asserts the value, and TODAY the answer is 16777216: this
 *	compiler defines SPRECC, so float intermediates are single
 *	precision.  That is a documented deviation from the language, not a
 *	pass -- it is asserted so that it cannot change silently, and so
 *	that the day the widening lands this file and its check say so.
 *
 *		SPRECC defined (today)     FLOATPREC VALUE 16777216 DIFF 0
 *		widening implemented       FLOATPREC VALUE 16777217 DIFF 1
 *
 *	The reason it cannot be turned off yet, and the exact loop that
 *	happens when it is, are recorded beside the define in
 *	pcc.i386/macdefs.h.
 *
 *	No "L" suffix on the literals: this compiler is K&R, the constants
 *	fit in an int, and the comparison is done in long arithmetic after
 *	the promotion.
 */

main()
{
	float a, b;
	double d;
	long l;

	a = 16777216.0;
	b = 1.0;
	d = a + b;
	l = d;
	printf("FLOATPREC VALUE %ld DIFF %ld\n", l, l - 16777216);
	if (l == 16777217)
		printf("FLOATPREC double\n");
	else if (l == 16777216)
		printf("FLOATPREC single\n");
	else
		printf("FLOATPREC other\n");
	exit(0);
}
