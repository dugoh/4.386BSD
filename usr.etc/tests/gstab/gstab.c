/*
 * gstab -- does a program compiled with debug information still work?
 *
 *	cc -g asks the compiler for .stabs/.stabn/.stabd records (pcc's
 *	stab.c) and asks the assembler to keep them.  Those records are
 *	interleaved with the instructions, and the .stabn/.stabd forms carry
 *	the address of the instruction they describe -- so an assembler that
 *	stores them wrongly, or one that lets a stab record disturb the text
 *	or data location counter, produces a program that either will not
 *	link or runs the wrong code.  "It assembles" is therefore half the
 *	claim; this is the other half.
 *
 *	The shapes below are chosen for the stab records they provoke, not
 *	for the arithmetic: a global (N_GSYM), a function (N_FUN), locals
 *	(N_LSYM with offsets), a loop and a block (N_LBRAC/N_RBRAC), source
 *	lines (N_SLINE as .stabn, and control flow so the addresses differ),
 *	and a call (so the text is not one straight line).
 *
 *	The answer is printed, so a wrong one is visible rather than implied.
 */

int gv;

gsum(n)
	int n;
{
	int i, s;

	s = 0;
	for (i = 1; i <= n; i++) {
		if (i & 1)
			s += i;
		else
			s -= i;
	}
	return (s);
}

double gscale(x)
	double x;
{
	return (x * 2.0);
}

main()
{
	int a, b;
	double d;

	gv = 7;
	a = gsum(10);			/* 1-2+3-4+5-6+7-8+9-10 = -5 */
	b = a + gv + gsum(2);		/* -5 + 7 + (1-2) = 1 */
	d = gscale((double)b);		/* 2.0 */

	printf("GSTAB SUM %d B %d GV %d\n", a, b, gv);
	printf("GSTAB SCALED %ld\n", (long)d);
	/*
	 *	SCALED is part of the assertion, not decoration.  It was the
	 *	only thing wrong when this test was first written: passing a
	 *	double ARGUMENT pushed an integer register for the high half,
	 *	so gscale() received garbage and returned 0.  A test that only
	 *	checked the integer results would have passed and said nothing.
	 */
	if (a == -5 && b == 1 && gv == 7 && (long)d == 2)
		printf("GSTAB OK\n");
	else
		printf("GSTAB WRONG\n");
	exit(0);
}
