/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)fabs.c	-- i386
 */

/*
 *	fabs -- the absolute value of a double.
 *
 *	WHY THIS FILE EXISTS AT ALL.  In 4.3BSD fabs is not portable C and not
 *	in libm; it lives in lib/libc/gen/gen.${MACHINE}/fabs.s, one assembly
 *	file per machine, because a VAX has `bicpsw'-style sign clearing and
 *	the 4.2BSD libm README says so in as many words: "Bessel functions,
 *	floor, and fabs passed over from 4.2BSD without change" -- passed
 *	over, not included.
 *
 *	This port has lib/libc/gen/gen.i386/ with abs, alloca, bcopy, ldexp,
 *	modf and setjmp, and no fabs.  So `_fabs' is undefined at link time
 *	for every program that uses it, and pass B found one:
 *
 *		cd graph; make -k
 *		cc -o graph -O graph.c -lplot -lm
 *		Undefined:
 *		_fabs
 *		*** Exit 1
 *
 *	graph links -lm, so this is not the missing libplot.a: the arithmetic
 *	library was there and simply has no fabs, because in 4.3BSD it never
 *	did.
 *
 *	WHY C AND NOT .s.  The operation is "clear the sign bit", and this
 *	machine can say that in one C statement over the high word of the
 *	double.  An assembly version would be four instructions and would
 *	need to be tested against a bit pattern anyway; the C version is the
 *	bit pattern.
 *
 *	WORD ORDER, and this is the part that must not be guessed.  On a
 *	little-endian IEEE machine 1.0 is
 *
 *		0000 0000 0000 3ff0
 *
 *	so the sign and exponent are in the SECOND 32-bit word, and clearing
 *	the sign is `high &= 0x7fffffff'.  Reading word 0 instead -- which is
 *	exactly the mistake libm/ieee/support.c records for scalb, where it
 *	made a normal number look denormal and recursed for ever -- would
 *	mask the low half of the mantissa and leave the sign in place, so
 *	fabs(-1.0) would return -1.0 with a corrupted mantissa.
 *
 *	The check for this is tools/check_objects.py::check_fabs, which
 *	compares against the arithmetic definition over a table of values
 *	including negative zero and the denormal boundary, on the host.
 */

/*
 *	`unsigned' AND NOT `unsigned long' -- THEY DIFFER IN WIDTH HERE.
 *
 *	On this target long and unsigned are both 32 bits, so either would
 *	work; on a 64-bit host they do not, and the point of using the 32-bit
 *	one is that the file then COMPILES AND RUNS ON THE HOST, where the
 *	check that verifies this mask actually lives.  A union of two
 *	`unsigned long' would be 16 bytes against the double's 8 and would
 *	read the wrong memory entirely.
 *
 *	Bare `unsigned' rather than `unsigned int' is this tree's spelling --
 *	libc uses `unsigned' eighteen times and `unsigned int' never.
 */
union	fabsbits {
	double		d;
	unsigned	w[2];
};

double
fabs(x)
	double	x;
{
	union fabsbits	u;
	unsigned	mask;

	/*
	 *	THE MASK IS ASSIGNED, NOT WRITTEN AS A SUFFIXED LITERAL.
	 *
	 *	This compiler's lexer accepts only `L' or `l' after a number
	 *	(mip/scan.c, the `islong' label); a `U' is pushed back and
	 *	becomes a separate token, so `0x7fffffffU' is a syntax error at
	 *	assembly time -- measured on the target, not guessed.
	 *
	 *	Assigning a plain literal converts it, and the `&=' then has
	 *	unsigned on both sides rather than a mixed long/unsigned
	 *	expression whose usual-arithmetic conversion is worth not
	 *	relying on in a K&R compiler.
	 */
	mask = 0x7fffffff;

	u.d = x;
	/*
	 *	w[1] is the high word on this machine -- see the word-order
	 *	note above.  w[0] would be wrong and would corrupt the
	 *	mantissa while leaving the sign set.
	 */
	u.w[1] &= mask;
	return (u.d);
}
