/*
 * f77call -- does a Fortran SUBROUTINE, compiled by this port's own f77,
 * return the right value to an i386 C caller?
 *
 *	This is F3's closing test (AFORTPLAN1 6.F3).  Everything before it
 *	proved shapes: that the front end emits a prologue, that the frame
 *	symbol resolves, that the registers it names are not x87 stack
 *	registers.  None of that is the question.  The question is whether a
 *	Fortran callee and a C caller agree on the machine, and only running
 *	one against the other answers it.
 *
 *	WHAT IT EXERCISES, and why each case is here:
 *
 *	F77ADD  -- REAL arguments.  A Fortran REAL parameter is passed BY
 *	           ADDRESS, so the frame is `movl 8(%ebp),%eax' for the first
 *	           dummy.  If ARGOFFSET is wrong this reads the return address
 *	           and the result is garbage or a fault.  The arithmetic is
 *	           x87 (flds/faddp/fstps), so it also proves the float path.
 *
 *	F77LOC  -- INTEGER arithmetic through two named locals.  The locals go
 *	           to BSS (`v.N'), addressed absolutely; this is the case that
 *	           was emitting `v.2-v.1(%st(3))' before the register numbers
 *	           were fixed, and it is the reason that was caught at all.
 *
 *	Both are called with the same C code that calls a C function, because
 *	that is the claim: F77ABI.md says a Fortran frame and a C frame are
 *	interchangeable, and libF77 is C.
 *
 *	Printed rather than merely asserted, so the boot log shows the numbers
 *	and a wrong answer is distinguishable from a failure to build.
 */

extern	int	write();
extern	void	exit();

void	f77add_();
void	f77loc_();
void	f77chain_();

char	buf[256];

/*
 *	No printf in this tree yet -- a boot stage that used it would be
 *	testing stdio, not the calling convention.  So: format by hand, and
 *	under names of our own -- `puts' and `printf' are libc's, and a
 *	same-named definition here would silently satisfy any libc reference
 *	to them, making the link say something it did not mean.
 */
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

char	*
sputs(s, p)
	char	*s, *p;
{
	while (*p)
		*s++ = *p++;
	*s = '\0';
	return (s);
}

main()
{
	float	x = 1.5;
	float	y = 2.25;
	float	z = 0.0;
	int	k = 7;
	int	out = 0;
	char	*p = buf;
	int	ok = 1;

	f77add_(&x, &y, &z);
	p = sputs(p, "F77CALL add: 1.5 + 2.25 = ");
	p = spnum(p, (int)(z * 100));
	p = sputs(p, " (hundredths)\n");
	if (z < 3.749 || z > 3.751)
		ok = 0;

	f77loc_(&k, &out);
	p = sputs(p, "F77CALL loc: 7 * 3 + 1 = ");
	p = spnum(p, out);
	p = sputs(p, "\n");
	if (out != 22)
		ok = 0;

	/*
	 *	Fortran calling Fortran.  The first two cases test the C-to-
	 *	Fortran convention; this one tests the SAME convention from both
	 *	sides at once, which is a different question: a callee that sets
	 *	up its own frame correctly can still call its own callee wrongly.
	 *	F77CHAIN does nothing but `CALL F77LOC(M, OUT)', so the answer is
	 *	the same 22 and any other number is a broken argument slot.
	 */
	out = 0;
	f77chain_(&k, &out);
	p = sputs(p, "F77CALL chain: 7 -> F77LOC -> ");
	p = spnum(p, out);
	p = sputs(p, "\n");
	if (out != 22)
		ok = 0;

	write(1, buf, p - buf);

	/*
	 *	The verdict goes to the same buffer and the same write(), so the
	 *	harness's "F77CALL DONE" cannot arrive over a different path from
	 *	the numbers it is supposed to confirm.  strlen() would do, but it
	 *	would also be a second thing to be wrong about; sputs() returns
	 *	the end pointer.
	 */
	if (ok)
		p = sputs(buf, "F77CALL DONE\n");
	else
		p = sputs(buf, "F77CALL WRONG\n");
	write(1, buf, p - buf);
	exit(ok ? 0 : 1);
}
