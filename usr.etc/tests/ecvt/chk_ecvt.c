/*
 * chk_ecvt -- what modf, fcvt and ecvt actually do on this machine.
 *
 * ecvt/fcvt were ported to this tree for F5b: libI77's formatted output calls
 * them, and without them a formatted WRITE cannot link.  They are the first
 * new libc functions this port has taken on in a while, and they rest on
 * modf, which is itself the port's own C replacement for a VAX instruction.
 *
 * They also arrived in the middle of a hang: a Fortran program printed its
 * first record and then stopped with no output, and that record is the last
 * one before the first fcvt call.  So this walks the same path in C, one
 * step at a time.
 *
 * EVERY STEP ANNOUNCES ITSELF BEFORE IT RUNS, and the output goes through
 * write(2) rather than printf -- no stdio buffer, no doprnt, nothing between
 * the call and the console.  If one of them never returns, the last line on
 * the console names it.  That is the whole point: a test that hangs without
 * saying where costs a five-minute boot to learn nothing.
 *
 * Results are checked with double COMPARISONS, not by formatting them:
 * printing a double would drag in the very code under test, and an
 * assertion that cannot be evaluated is not an assertion.
 *
 * Exit status is the count of failures, capped at 100, so the harness's
 * `user program exited N' line carries the answer as well as the console.
 */

char *fcvt();
char *ecvt();
double modf();

static
say(s)
char *s;
{
	char *p;
	int n;

	for (p = s, n = 0; *p; p++, n++)
		;
	if (n > 0)
		write(1, s, n);
}

static
same(a, b)
double a, b;
{
	return(a == b);
}

/*
 * BOUNDED on purpose.  An earlier version walked until it found a NUL, and if
 * fcvt ever returned a pointer into memory with no terminator, or a wild one,
 * this loop was the thing that never returned -- so the console could not say
 * whether libc had answered wrongly or had answered at all.  A limit turns
 * that into a visible mismatch instead of a silent hang.
 */
static
streq(a, b)
char *a, *b;
{
	int n;

	for (n = 0; n < 24; n++, a++, b++) {
		if (*a != *b)
			return(0);
		if (*a == 0)
			return(1);
	}
	return(0);
}

/*
 * The first few characters, always bounded, so a wrong answer can be SEEN.
 * Characters outside printable range are shown as '?' so a garbage pointer
 * cannot send control codes to the console.
 */
static
show(p)
char *p;
{
	char c;
	int n;

	say("[");
	for (n = 0; n < 8; n++) {
		c = p[n];
		if (c == 0) {
			say("<nul>");
			break;
		}
		if (c < ' ' || c > '~')
			say("?");
		else
			write(1, &c, 1);
	}
	say("]");
}

/* The two numbers fcvt reports, in decimal, without printf. */
static
shownum(v, what)
int v;
char *what;
{
	char d[12];
	int n;

	say(what);
	n = 0;
	if (v < 0) {
		say("-");
		v = -v;
	}
	if (v == 0)
		d[n++] = '0';
	while (v > 0 && n < 11) {
		d[n++] = '0' + v % 10;
		v = v / 10;
	}
	while (n > 0)
		write(1, &d[--n], 1);
}

main()
{
	double ip, fr;
	char *s;
	int dp, sign, bad;

	bad = 0;

	say("ECVT modf 3.25 ... ");
	fr = modf(3.25, &ip);
	if (same(fr, 0.25) && same(ip, 3.0))
		say("ok\n");
	else {
		say("BAD\n");
		bad++;
	}

	say("ECVT modf 0.3 ... ");
	fr = modf(0.3, &ip);
	if (same(ip, 0.0))
		say("ok\n");
	else {
		say("BAD\n");
		bad++;
	}

	say("ECVT modf -2.75 ... ");
	fr = modf(-2.75, &ip);
	if (same(ip, -2.0) && same(fr, -0.75))
		say("ok\n");
	else {
		say("BAD\n");
		bad++;
	}

	/*
	 * The first fcvt the Fortran program would call: X = 3.25, F8.3.
	 * The digits are "3250" with the point after one digit.
	 */
	say("ECVT fcvt 3.25,3 ... ");
	s = fcvt(3.25, 3, &dp, &sign);
	if (streq(s, "3250") && dp == 1 && sign == 0)
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/*
	 * The same magnitude POSITIVE first, then negative.
	 *
	 *	cvt() negates the argument and sets *sign, so after that step the
	 *	two calls take identical paths -- which makes this pair a clean
	 *	question: if 0.5 works and -0.5 does not, the fault is in the
	 *	negation or in the sign store, and not in how a value below one
	 *	is converted.
	 */
	say("ECVT fcvt 0.5,2 ... ");
	s = fcvt(0.5, 2, &dp, &sign);
	if (streq(s, "50") && dp == 0 && sign == 0)
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/* Y = -0.5 with F6.2: "50", no digits before the point, negative. */
	say("ECVT fcvt -0.5,2 ... ");
	s = fcvt(-0.5, 2, &dp, &sign);
	if (streq(s, "50") && dp == 0 && sign == 1)
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/* A value below one, where cvt()'s leading-zero loop does the work. */
	say("ECVT fcvt 0.25,3 ... ");
	s = fcvt(0.25, 3, &dp, &sign);
	if (streq(s, "250") && dp == 0 && sign == 0)
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/* Zero, the case both loops skip. */
	say("ECVT fcvt 0.0,2 ... ");
	s = fcvt(0.0, 2, &dp, &sign);
	if (dp == 0 && sign == 0)
		say("ok\n");
	else {
		say("BAD ");
		shownum(dp, "dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/*
	 * ecvt rather than fcvt: the same cvt() with the point placed for
	 * scientific notation.  One third, to sixteen digits -- the D format
	 * the Fortran test uses.
	 */
	say("ECVT ecvt 1/3,16 ... ");
	s = ecvt(1.0 / 3.0, 16, &dp, &sign);
	if (dp == 0 && sign == 0 && streq(s, "3333333333333333"))
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	/* A value whose integer part needs the integer loop to run twice. */
	say("ECVT ecvt 42.5,4 ... ");
	s = ecvt(42.5, 4, &dp, &sign);
	if (dp == 2 && streq(s, "4250"))
		say("ok\n");
	else {
		say("BAD ");
		show(s);
		shownum(dp, " dp=");
		shownum(sign, " sign=");
		say("\n");
		bad++;
	}

	if (bad > 100)
		bad = 100;
	say("ECVT DONE\n");
	exit(bad);
}
