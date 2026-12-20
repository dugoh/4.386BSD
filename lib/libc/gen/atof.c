/*
 * atof.c -- ascii to double.
 *
 * 4.3BSD ships this only as machine assembly (lib/libc/gen/gen.vax/atof.s,
 * gen.tahoe/atof.s), so there is no portable file to take.  This is V7's
 * usr/src/libc/gen/atof.c, unmodified, which is the C implementation those
 * assembly versions were written from: same algorithm, same floating-point
 * model, and it takes ldexp() from libc the way it always did.
 *
 * Provenance: 4.3BSD-Quasijarus has no C atof; reference/v7x86-0.8a-all/
 * releases/usr/src/libc/gen/atof.c is the source of this copy.
 */

/* UNIX V7 source code: see /COPYRIGHT or www.tuhs.org for details. */

/*
	C library - ascii to floating
*/

#include <math.h>
#include <ctype.h>

/*
 * V7's math.h defined LOGHUGE (39) and 4.3BSD's does not -- the value the
 * VAX conversion code uses for its own range checks, and nothing else in the
 * system reads it.  Defined here, at V7's value, rather than edited out of
 * the algorithm below: the check it feeds is a guard against computing a
 * power that would underflow to zero the long way round, and removing it
 * would change the arithmetic on the extreme inputs it exists for.
 */
#ifndef LOGHUGE
#define LOGHUGE	39
#endif

double
atof(p)
register char *p;
{
	register c;
	double fl, flexp, exp5;
	double big = 72057594037927936.;  /*2^56*/
	double ldexp();
	int nd;
	register eexp, exp, neg, negexp, bexp;

	neg = 1;
	while((c = *p++) == ' ')
		;
	if (c == '-')
		neg = -1;
	else if (c=='+')
		;
	else
		--p;

	exp = 0;
	fl = 0;
	nd = 0;
	while ((c = *p++), isdigit(c)) {
		if (fl<big)
			fl = 10*fl + (c-'0');
		else
			exp++;
		nd++;
	}

	if (c == '.') {
		while ((c = *p++), isdigit(c)) {
			if (fl<big) {
				fl = 10*fl + (c-'0');
				exp--;
			}
		nd++;
		}
	}

	negexp = 1;
	eexp = 0;
	if ((c == 'E') || (c == 'e')) {
		if ((c= *p++) == '+')
			;
		else if (c=='-')
			negexp = -1;
		else
			--p;

		while ((c = *p++), isdigit(c)) {
			eexp = 10*eexp+(c-'0');
		}
		if (negexp<0)
			eexp = -eexp;
		exp = exp + eexp;
	}

	negexp = 1;
	if (exp<0) {
		negexp = -1;
		exp = -exp;
	}


	if((nd+exp*negexp) < -LOGHUGE){
		fl = 0;
		exp = 0;
	}
	flexp = 1;
	exp5 = 5;
	bexp = exp;
	for (;;) {
		if (exp&01)
			flexp *= exp5;
		exp >>= 1;
		if (exp==0)
			break;
		exp5 *= exp5;
	}
	if (negexp<0)
		fl /= flexp;
	else
		fl *= flexp;
	fl = ldexp(fl, negexp*bexp);
	if (neg<0)
		fl = -fl;
	return(fl);
}
