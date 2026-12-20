/*
 * axprog -- the program adbexec debugs.
 *
 *	It has to be a SEPARATE program from adbexec, because adb's `:r' runs
 *	the symbol file as a child: a program that debugged itself would run
 *	itself again, for ever.
 *
 *	It prints the address of `mark' when given `-a', so the test can set a
 *	breakpoint there by address.  The medium keeps symbols now, so `:b mark'
 *	would resolve, but the address is the honest input for a test that is
 *	about breakpoints rather than about symbol lookup.  Without arguments it calls
 *	mark() and exits, which is what the debugged run does.
 */

extern	int	write();
extern	void	exit();

int	mark();

int	touched;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putx(v)
	int v;
{
	char b[9];
	register int i;

	for (i = 0; i < 8; i++)
		b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 0xf];
	b[8] = 0;
	put(b);
}

/*
 * mark -- the breakpoint target, a function with an address of its own.
 */
mark()
{
	/*
	 *	Report the first byte of our own code.
	 *
	 *	0x55 is `pushl %ebp', the usual prologue; 0xcc is int3.  So
	 *	this says whether a debugger's breakpoint is actually in the
	 *	text at the moment the function runs -- which is the difference
	 *	between "the breakpoint was not inserted" and "it was inserted
	 *	and the CPU did not trap on it".
	 */
	put("AXPROG BYTE ");
	putx((int)(*(unsigned char *)(int)mark));
	put("\n");
	touched = 1;
	put("AXPROG IN-MARK\n");
	return (1);
}

main(argc, argv)
	int argc;
	char **argv;
{

	if (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'a') {
		putx((int)mark);
		put("\n");
		exit(0);
	}
	put("AXPROG RUNNING\n");
	(void)mark();
	put("AXPROG DONE\n");
	exit(0);
}
