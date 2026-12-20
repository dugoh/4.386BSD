/*
 * f77liminit -- run the Fortran bounds test on the i386, as /etc/init.
 *
 *	The same shape as pascaltestinit: announce a start marker and hand
 *	the console to /bin/sh on a script the stage placed on the medium,
 *	/f77lim.run.
 *
 *	WHY THE TEST IS COMPILED AT BOOT AND NOT AT BUILD TIME.  f77lim.f
 *	has a REAL literal at FLT_MAX, 3.4028234663852886E+38.  f77const
 *	is compiled at build time, on the VAX guest, by the VAX-hosted
 *	f77pass1; that compiler's `double' is a VAX D-float, whose maximum
 *	is about 1.7e38.  The literal cannot be represented there at all --
 *	atof() overflows and the compiler takes a floating exception -- so
 *	the bounds the test is about are the i386 compiler's (HERE=I386 on
 *	an IEEE host), and it is the medium's own /usr/bin/f77 that must
 *	compile it.  /f77lim.run does that and runs the result.
 */

char	*shargv[] = { "/bin/sh", "/f77lim.run", 0 };

say(s)
	char *s;
{
	int n;

	for (n = 0; s[n]; n++)
		;
	(void)write(1, s, n);
}

main()
{
	say("F77LIM-TEST-START\n");
	execv("/bin/sh", shargv);
	say("F77LIM-EXEC-FAILED\n");
	return (1);
}
