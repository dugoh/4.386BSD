/*
 * f77test.c -- F6, as a test: the INSTALLED f77 compiles and links a
 * two-file Fortran program, and that program runs.
 *
 * This is cctest one level up.  cctest proves that /bin/cc exists and works
 * on an installed disk; this proves the same of /usr/bin/f77, and it uses
 * TWO source files rather than one because the interesting part of a Fortran
 * link is not the compilation -- it is that f77pass1, f1, the concatenation
 * and the linker all agree about a program split across objects.  A
 * single-file test never reaches the link with more than one object in it,
 * and a multi-object link is exactly where a driver's argument order and its
 * library order show up.
 *
 * The program is deliberately an ATYPICAL one: a SUBROUTINE in one file, a
 * PROGRAM in the other that CALLs it and WRITEs the result through a
 * format.  So the link needs libF77 (for main), libI77 (for the WRITE) and
 * libm -- the three archives whose row in toolchain.list is what makes them
 * findable by "-lF77" and friends.
 *
 * STAGES ARE ANNOUNCED, so a failure says WHICH one failed.  "f77 is not
 * installed" and "f77 produced a program that prints the wrong number" are
 * different bugs and want different people looking at them; the first
 * prints F77T-NOF77 below and the second does not.
 *
 * The output goes through write(2), unbuffered: nothing between the call and
 * the console, so if f77 hangs the last line names the stage it hung in.
 */

/*
 * The two sources, a line to an element.
 *
 * NOT adjacent string literals: this tree's check for that fails the gate,
 * because 4.3BSD's ccom does not implement ANSI's concatenation and a
 * source relying on it would compile on the host and not here.  A table of
 * lines is both legal here and readable, which one 190-column literal would
 * not be.
 *
 * The columns are the point in each line: a Fortran statement starts in
 * column 7, and `   10 FORMAT' has its label in columns 4 and 5.  Shift any
 * of these and the file stops being Fortran.
 */
char	*f1lines[] = {
	"      SUBROUTINE ADDN(A, B, C)\n",
	"      REAL A, B, C\n",
	"      C = A + B\n",
	"      RETURN\n",
	"      END\n",
	(char *)0
};

/*
 * TWO writes, and the order is the diagnosis -- on UNIT 0.
 *
 *	A list-directed WRITE reaches libI77 without a format block: the
 *	generated code calls do_lio with a type and a length.  A formatted one
 *	pushes the address of a format block the compiler emitted in the data
 *	section.  If the first marker appears and the second does not, the
 *	fault is in that block or what the link did to it, and not in libI77
 *	in general.
 *
 *	UNIT 0, NOT 6, and the first version of this was defeated by the
 *	lesson F5b had already taught: Fortran's unit 6 is stdout, which is
 *	BUFFERED, and the crash that follows the second write takes the
 *	buffer with it.  So the first marker vanished without ever being a
 *	failure of its own -- the console showed nothing and said nothing.
 *	Unit 0 is stderr, which libI77 does not buffer, so each record
 *	reaches the console as it is written and the last one printed names
 *	the last thing that worked.
 */
/*
 * LIST-DIRECTED ONLY, for this run.
 *
 *	The previous versions tried to print a formatted record and died before
 *	the buffered stdout could be flushed, so the console showed nothing and
 *	every question about the record became a question about buffering.
 *
 *	A list-directed WRITE needs no format block: the compiler emits do_lio
 *	with a type and a length and libI77 formats the value itself.  A
 *	formatted one needs the `.word 257 / .word len / .long L<n>' block that
 *	this test has been chasing.  So this run answers exactly one question --
 *	does the program reach libI77 and print at all -- and the answer
 *	splits the remaining search in two with nothing in between.
 *
 *	If this marker appears, formatted I/O is the fault and the block is the
 *	place to look.  If it does not, libI77 or the runtime is, and the
 *	format block has been a red herring for the last several boots.
 */
/*
 * THE WRITE ALONE, with no CALL to the other file's subroutine.
 *
 *	f1.f stays in the link, so the multi-object link -- the thing that
 *	makes this a driver test and not a compiler test -- is still
 *	exercised.  What changes is that the program's first executed
 *	statement is now the WRITE.
 *
 *	The previous version called ADDN first and printed nothing, in a
 *	program with no fault message and a clean exit.  That admits two
 *	explanations and this run separates them: if the record appears, the
 *	call to the other object was implicated; if it still does not, the
 *	cross-built WRITE is, and the call had nothing to do with it.
 */
/*
 * The SAME program f77ldio is, byte for byte in substance:
 *
 *	WRITE(6,*) 'F77DRV-L ok'
 *	STOP
 *
 * f77ldio's version, built by the VAX-built passes and a hand link, prints
 * its record.  This one, built by /usr/bin/f77, prints nothing.  Same shape,
 * same libraries, same kernel -- so if this still prints nothing the
 * difference is the CROSS-BUILT f77pass1/f1 that the driver runs, and not the
 * driver's arguments, the assembler, or the linker; cctest already proves the
 * cross-built as and ld work.
 */
char	*f2lines[] = {
	"      PROGRAM F77DRV\n",
	"      WRITE(6,*) 'F77DRV-L ok'\n",
	"      STOP 'F77DRV-STOP'\n",
	"      END\n",
	(char *)0
};

/*
 * The assembler probe's source: a `.long' from the text segment to a label in
 * the data segment, which is what f77's format block needs the assembler to
 * leave a relocation for.
 *
 * File scope, not automatic: 4.3BSD's ccom has "no automatic aggregate
 * initialization" -- an array initialised inside a function body does not
 * compile at all, and the first version of this put it there.
 */
/*
 * Where the -S run's output was found.  Set where it is discovered, read by
 * the assembler A/B below, so the two cannot disagree about the path.
 */
char	*asmfile[3];
char	*asmfound = (char *)0;

char	*aslines[] = {
	"\t.text\t1\n",
	"vptr:\n",
	".word 257\n",
	".word 4\n",
	"\t.long\tLx\n",
	"\t.data\t1\n",
	"Lx:\n",
	".byte 061,00\n",
	(char *)0
};

/*
 * Print a byte range as hex.  The object's first 64 bytes are enough to see
 * whether the header is right and whether the symbol table carries the
 * relocation, and hex keeps it to one console line.
 */
shown(p, n)
	char *p;
	int n;
{
	char h[4];
	register int i, k;

	for (i = 0; i < n; i++) {
		k = (p[i] >> 4) & 0xf;
		h[0] = k < 10 ? '0' + k : 'a' + k - 10;
		k = p[i] & 0xf;
		h[1] = k < 10 ? '0' + k : 'a' + k - 10;
		h[2] = ' ';
		write(2, h, 3);
	}
}

/*
 * A little-endian 32-bit field at byte offset o, printed in decimal.  Written
 * by hand for the same reason shown() is: this must not depend on printf,
 * which on this port is one of the things under test.
 */
h2(p, o)
	char *p;
	int o;
{
	unsigned long v;
	char d[12];
	int n, i;

	v = (unsigned char)p[o] | ((unsigned char)p[o+1] << 8) |
	    ((unsigned long)(unsigned char)p[o+2] << 16) |
	    ((unsigned long)(unsigned char)p[o+3] << 24);
	n = 0;
	if (v == 0)
		d[n++] = '0';
	while (v > 0 && n < 11) {
		d[n++] = '0' + (int)(v % 10);
		v /= 10;
	}
	for (i = n - 1; i >= 0; i--)
		write(2, &d[i], 1);
}

/*
 * A decimal integer, assembled by hand.  printf is one of the things under
 * test, so nothing here may use it.
 */
/*
 * A 32-bit little-endian field at byte offset o, in OCTAL -- 4.3BSD prints
 * a.out magics that way (0407, 0410, 0413) and the header fields are easiest
 * to compare against the assembler's own accounting in the same base.
 */
/* A 32-bit little-endian field at byte offset o, as an int. */
soctv(p, o)
	char *p;
	int o;
{
	return((int)((unsigned char)p[o] |
		     ((unsigned char)p[o+1] << 8) |
		     ((unsigned long)(unsigned char)p[o+2] << 16) |
		     ((unsigned long)(unsigned char)p[o+3] << 24)));
}

soct(p, o)
	char *p;
	int o;
{
	unsigned long v;
	char d[16];
	int n, i;

	v = (unsigned char)p[o] | ((unsigned char)p[o+1] << 8) |
	    ((unsigned long)(unsigned char)p[o+2] << 16) |
	    ((unsigned long)(unsigned char)p[o+3] << 24);
	n = 0;
	if (v == 0)
		d[n++] = '0';
	while (v > 0 && n < 15) {
		d[n++] = '0' + (int)(v & 7);
		v >>= 3;
	}
	for (i = n - 1; i >= 0; i--)
		write(2, &d[i], 1);
}

sayint(v)
	int v;
{
	char d[12];
	int n, i;

	if (v < 0) {
		say("-");
		v = -v;
	}
	n = 0;
	if (v == 0)
		d[n++] = '0';
	while (v > 0 && n < 11) {
		d[n++] = '0' + v % 10;
		v /= 10;
	}
	for (i = n - 1; i >= 0; i--)
		write(2, &d[i], 1);
}

/*
 * Is a byte sequence in a file?  Returns the offset, or -2 if the file is
 * missing, -1 if the bytes are absent.
 *
 * The whole file is read into one buffer.  The first version searched it in
 * 512-byte chunks and silently missed anything straddling a boundary -- so it
 * could report "the string is not there" about a file that had it, which is
 * worse than no instrument at all.  These images are 53KB; malloc can hold
 * one.
 */
findbytes(path, needle, nlen)
	char *path, *needle;
	int nlen;
{
	int fd2, got, k, len;
	char *b;

	fd2 = open(path, 0);
	if (fd2 < 0)
		return(-2);		/* not a file */
	/*
	 *	The size by seeking to the end, which needs no struct stat and
	 *	no header this file does not include.
	 */
	len = (int)lseek(fd2, 0L, 2);
	if (len <= 0) {
		close(fd2);
		return(-2);
	}
	(void)lseek(fd2, 0L, 0);
	if ((b = malloc((unsigned)len)) == (char *)0) {
		close(fd2);
		return(-2);
	}
	got = 0;
	while (got < len) {
		k = read(fd2, b + got, len - got);
		if (k <= 0)
			break;
		got += k;
	}
	close(fd2);
	for (k = 0; k + nlen <= got; k++) {
		int j, ok;

		ok = 1;
		for (j = 0; j < nlen; j++)
			if (b[k+j] != needle[j]) {
				ok = 0;
				break;
			}
		if (ok) {
			free(b);
			return(k);
		}
	}
	free(b);
	return(-1);
}

say(s)
	char *s;
{
	register char *p;
	register int n;

	for (p = s, n = 0; *p++; n++)
		;
	write(2, s, n);
}

/*
 * Write a file from a table of lines.  Returns 1 if every line went.
 *
 * Written one line at a time, so a partial write is caught where it
 * happens rather than reported as "the file is short" after the fact.
 */
putlines(name, lines)
	char *name, *lines[];
{
	register int fd, n, i, ok;

	fd = creat(name, 0644);
	if (fd < 0)
		return (0);
	ok = 1;
	for (; *lines; lines++) {
		for (n = 0; (*lines)[n]; n++)
			;
		if (write(fd, *lines, n) != n)
			ok = 0;
	}
	close(fd);
	return (ok);
}

/*
 * fork, exec, and wait for THAT child.  Returns 1 if it was reaped.
 *
 * wait(2) here returns the pid and leaves the status in r_val2, which the
 * old argumentless wait does not hand back -- so the child's EXIT STATUS is
 * not available to this program, and the evidence has to be what the child
 * produced rather than what it returned.  Every check below is written that
 * way on purpose.
 */
runit(argv)
	char **argv;
{
	register int pid, i;

	pid = fork();
	if (pid == 0) {
		execv(argv[0], argv);
		say("F77T-EXEC-FAILED ");
		say(argv[0]);
		say("\n");
		exit(1);
	}
	if (pid < 0)
		return (0);
	for (;;) {
		i = wait((int *)0);
		if (i == pid)
			return (1);
		if (i == -1)
			return (1);
	}
}

/*
 *	pref -- write the first n lines of a file, then a closing `.text 0'.
 *
 *	Bisecting the file that FAILS found the trigger in one boot after
 *	fifteen hand-built replicas had all passed.  This is the same tool
 *	for the file that WORKS: its prefixes name the line where the
 *	behaviour flips.  The closing `.text 0' keeps every prefix
 *	assemblable.
 */
static int
pref(from, to, n)
	char *from, *to;
	int n;
{
	static char buf[65536];
	int fi, fo, got, i, ln;

	if ((fi = open(from, 0)) < 0)
		return (-1);
	got = 0;
	while (got < (int)sizeof buf &&
	       (i = read(fi, buf + got, sizeof buf - got)) > 0)
		got += i;
	close(fi);
	ln = 0;
	for (i = 0; i < got && ln < n; i++)
		if (buf[i] == '\n')
			ln++;
	if ((fo = creat(to, 0644)) < 0)
		return (-1);
	i = write(fo, buf, i);
	i = write(fo, "\t.text\t0\n\t.long\t0\n", 18);
	close(fo);
	return (i);
}





/*
 *	scanmark -- offset of a three-byte marker in a file, or -1.
 *
 *	Used by the determinism probe: the marker it looks for lives in the
 *	LITERAL POOL, which is a separate text segment, so finding it is the
 *	same question as "did the assembler write section 1 this time".
 */
static int
scanmark(path, a, b, c)
	char *path;
	int a, b, c;
{
	static unsigned char buf[65536];
	int fd, n, got, i;

	if ((fd = open(path, 0)) < 0)
		return (-1);
	got = 0;
	while (got < (int)sizeof buf &&
	       (n = read(fd, buf + got, sizeof buf - got)) > 0)
		got += n;
	close(fd);
	for (i = 0; i + 2 < got; i++)
		if (buf[i] == a && buf[i+1] == b && buf[i+2] == c)
			return (i);
	return (-1);
}


main()
{
	char *f77argv[9];
	char *runargv[2];
	char buf[512];
	register int fd, n;

	say("F77T-START\n");

	/*
	 * A clean slate: a stale program from an earlier boot would make
	 * every check below pass without f77 having run at all.
	 */
	unlink("/ftest");
	unlink("/f1.f");
	unlink("/f2.f");

	if (!putlines("/f1.f", f1lines) || !putlines("/f2.f", f2lines)) {
		say("F77T-FAIL could not write the source files\n");
		return (1);
	}
	say("F77T-WROTE two Fortran files\n");

	if ((fd = open("/usr/bin/f77", 0)) < 0) {
		say("F77T-NOF77 /usr/bin/f77 is not on this disk\n");
		return (1);
	}
	close(fd);

	/*
	 *	AND THE FOUR THINGS THE LINK SEARCHES FOR.
	 *
	 *	The first run that got this far had the driver report
	 *	thirty-nine undefined symbols -- every libc function a Fortran
	 *	runtime needs -- which means ld found neither /usr/lib/libc.a
	 *	nor /usr/lib/libI77.a.  f77's own claim cannot be judged
	 *	without knowing whether its inputs were on the disk, so each is
	 *	opened here and its size reported.  A missing library is an
	 *	installation fault; a present one with an undefined symbol is a
	 *	linker fault; and the two look identical from the console
	 *	otherwise.
	 */
	{
	char *libs[5];
	int i;

	libs[0] = "/usr/lib/libF77.a";
	libs[1] = "/usr/lib/libI77.a";
	libs[2] = "/usr/lib/libm.a";
	libs[3] = "/usr/lib/libc.a";
	libs[4] = (char *)0;
	for (i = 0; libs[i]; i++) {
		say(libs[i]);
		if ((fd = open(libs[i], 0)) < 0) {
			say(" MISSING\n");
		} else {
			close(fd);
			say(" present\n");
		}
	}
	}

	/*
	 * ONE command, two sources, one output.  This is the claim.
	 *
	 *	-d makes the driver PRINT the linker's argument list, which is
	 *	the one thing the console cannot otherwise show.
	 *
	 *	THE FILE EXISTING IS NOT THE LINK SUCCEEDING.
	 *
	 *	This used to check only that /ftest could be opened, and said
	 *	"linked two files into one program" on that evidence.  It was
	 *	wrong: the driver's ld had reported thirty-nine undefined
	 *	symbols, left no a.out, and /ftest was the executable the test
	 *	ITSELF is running from -- a stale name from an earlier boot, or
	 *	a partial file.  Every later stage then reported on that, and
	 *	three boots went into explaining why a program that was never
	 *	linked printed nothing.
	 *
	 *	So the size is checked and the file is removed first.  A link
	 *	that produces an empty or tiny file has failed whatever its exit
	 *	status said, which is the same lesson cc taught when it reported
	 *	success for a failed assembly.
	 */
	unlink("/ftest");
	f77argv[0] = "/usr/bin/f77";
	f77argv[1] = "-d";
	f77argv[2] = "-o";
	f77argv[3] = "/ftest";
	f77argv[4] = "/f1.f";
	f77argv[5] = "/f2.f";
	f77argv[6] = (char *)0;
	runit(f77argv);

	if ((fd = open("/ftest", 0)) < 0) {
		say("F77T-FAIL f77 produced no executable\n");
		return (1);
	}
	{
	char hdr[32];
	int got;

	got = read(fd, hdr, sizeof hdr);
	close(fd);
	if (got != sizeof hdr) {
		say("F77T-FAIL /ftest is not an a.out (short header)\n");
		return (1);
	}
	/*
	 *	A 4.3BSD a.out header is 32 bytes and starts with one of the
	 *	three magics: 0407, 0410, 0413.  Anything else was not written
	 *	by the linker.
	 */
	if ((unsigned char)hdr[0] != 0x07 && (unsigned char)hdr[0] != 0x08 &&
	    (unsigned char)hdr[0] != 0x0b) {
		say("F77T-FAIL /ftest does not begin with an a.out magic\n");
		return (1);
	}
	}
	say("F77T-BUILT f77 linked two files into one program\n");

	/*
	 *	The program's own code, printed from the file the driver left.
	 *
	 *	Only the part from f2's own object matters for the format
	 *	question, but the whole thing is short and grep-able, and
	 *	choosing what to print here would be choosing the answer.
	 */
	/*
	 *	AND THE ASSEMBLY, in a SEPARATE run.
	 *
	 *	-S does not "also save the assembly": it sets cflag and
	 *	loadflag NO, so the driver writes the concatenated assembly
	 *	INSTEAD of an object and produces no program at all.  Asking
	 *	for -S on the build above made f77 produce no executable, and
	 *	the test reported exactly that -- correctly, and uselessly,
	 *	because the thing under test had been switched off by the flag
	 *	meant to diagnose it.
	 *
	 *	So: build first, then ask again for the assembly alone.  The
	 *	output goes where the object would have, which with -o /f2s.out
	 *	and the driver's own `*lastc='s'' means /f2s.ous.  Rather than
	 *	depend on that spelling, the run is given no -o at all and
	 *	looked for where a.out would have been.
	 */
	{
	char *asargv[5];

	unlink("/a.s");
	unlink("/a.ous");
	asargv[0] = "/usr/bin/f77";
	asargv[1] = "-S";
	asargv[2] = "/f2.f";
	asargv[3] = (char *)0;
	runit(asargv);
	}

	/*
	 *	ASSEMBLE IT AND LINK IT TWO WAYS.
	 *
	 *	The assembly the driver produced is right, the assembler works
	 *	(cctest), and the linker works (cctest).  What has never been
	 *	tested is whether `-lF77 -lI77 -lm -lc' resolves the same members
	 *	as naming the archives outright -- and the hand links that work
	 *	all name them outright.
	 *
	 *	So: one object, two links, run both.
	 *
	 *	  /mA   ld ... /m.o /usr/lib/libF77.a /usr/lib/libI77.a
	 *	                    /usr/lib/libm.a /usr/lib/libc.a
	 *	  /mB   ld ... /m.o -lF77 -lI77 -lm -lc
	 *
	 *	If A prints and B does not, the fault is the -l search; if
	 *	neither prints, the fault is in the object or what f77 handed
	 *	the assembler, and the driver's arguments are innocent.
	 */
	if ((fd = open("/f2.s", 0)) >= 0) {
		close(fd);
		{
		/*
		 *	EVERY ARRAY ENDS IN A NULL, and the first version of this
		 *	did not.  execv() walks the vector until the null, so an
		 *	unterminated one runs off the end into whatever follows
		 *	in memory -- here a stale pointer, and ld reported
		 *	"ld:/f2.s: bad magic number" about a file nobody passed
		 *	it.  Four arrays were short of a terminator and each one
		 *	produced a different nonsense message, which read like
		 *	four port faults and was one mistake of mine.
		 */
		char *g[6];
		char *la[13], *lb[15];

		g[0] = "/bin/as";
		g[1] = "-o";
		g[2] = "/m.o";
		g[3] = "/f2.s";
		g[4] = (char *)0;
		runit(g);

		la[0] = "/bin/ld"; la[1] = "-T"; la[2] = "0x40000000";
		la[3] = "-e";      la[4] = "start"; la[5] = "-n";
		la[6] = "/lib/crt0.o"; la[7] = "/m.o";
		la[8] = "/usr/lib/libF77.a"; la[9] = "/usr/lib/libI77.a";
		la[10] = "-o"; la[11] = "/mA"; la[12] = (char *)0;
		runit(la);

		lb[0] = "/bin/ld"; lb[1] = "-T"; lb[2] = "0x40000000";
		lb[3] = "-e";      lb[4] = "start"; lb[5] = "-n";
		lb[6] = "/lib/crt0.o"; lb[7] = "/m.o";
		lb[8] = "-lF77"; lb[9] = "-lI77"; lb[10] = "-lm";
		lb[11] = "-lc";  lb[12] = "-o";   lb[13] = "/mB";
		lb[14] = (char *)0;
		runit(lb);
		}
		say("F77T-LINKA run follows\n");
		{
		char *a5[2];
		a5[0] = "/mA"; a5[1] = (char *)0;
		runit(a5);
		}
		say("F77T-LINKA end\n");
		say("F77T-LINKB run follows\n");
		{
		char *b5[2];
		b5[0] = "/mB"; b5[1] = (char *)0;
		runit(b5);
		}
		say("F77T-LINKB end\n");
	}

	/*
	 *	THE .stabs REGRESSION CANARY.
	 *
	 *	Two files that differ by ONE line.  A .stabs written AFTER data
	 *	spliced four bytes of that data out of the pass-2 token stream, so
	 *	the object kept the right section SIZE and held zeros -- which read
	 *	as "the section is never written" and cost far too long to find.
	 *	f77 emits .stabs right after the literal pool, so every Fortran
	 *	object lost its pool this way.
	 *
	 *	The two numbers are where the bytes 46 37 37 sit in the object: a
	 *	number on BOTH means the pool survived, -1 on /t9.o means the
	 *	.stabs bug is back, and -1 on /ta.o means something more basic has
	 *	broken.
	 */
	{
	static char *t9[] = {
		"\t.text\t1\n",
		"L1:\n",
		"\t.byte\t0106,067,067\n",
		"\t.data\t1\n",
		"v.2:\n",
		"\t.long\t0\n",
		"\t.stabs\t\"/t9.s\",0x64,0,0,0\n",
		"\t.text\t0\n",
		"\t.long\t0\n",
		(char *)0
	};
	static char *ta[] = {
		"\t.text\t1\n",
		"L1:\n",
		"\t.byte\t0106,067,067\n",
		"\t.data\t1\n",
		"v.2:\n",
		"\t.long\t0\n",
		"\t.text\t0\n",
		"\t.long\t0\n",
		(char *)0
	};
	char *tg[5];

	putlines("/t9.s", t9);
	tg[0] = "/bin/as"; tg[1] = "-o";
	tg[2] = "/t9.o";   tg[3] = "/t9.s";
	tg[4] = (char *)0;
	(void)runit(tg);
	say("F77T-STABS with ");
	sayint(scanmark("/t9.o", 0x46, 0x37, 0x37));
	/*
	 *	AND THE SPAN, WITH -Z.  Static reading has been exhausted: the
	 *	splice's start is provably right, its reader and writer both
	 *	align past the SKIP byte, and the only remaining question is
	 *	what RANGE it is actually asked to replace.  /t9.s (fails) and
	 *	/tB.s (.stabs first, works) are assembled again with tracing on,
	 *	so the two spans sit next to each other in the log.
	 */
	{
	char *zg[6];

	zg[0] = "/bin/as"; zg[1] = "-Z"; zg[2] = "-o";
	zg[3] = "/tz.o";   zg[4] = "/t9.s";
	zg[5] = (char *)0;
	say("F77T-SPAN t9 starts\n");
	(void)runit(zg);
	say("F77T-SPAN t9 ends\n");
	/*
	 *	AND THE SAME TRACE ON THE FILE WITHOUT THE .stabs.
	 *
	 *	/t9.s fails and /ta.s is the same file minus one line, so the
	 *	two traces differ only in what the .stabs did.  The FIELD lines
	 *	are pass 2 evaluating .byte's operands: if t9 shows value 0 at
	 *	the same stream offset where ta shows 46, pass 2 is reading
	 *	ZERO FROM THE STREAM; if the offsets differ, the stream shifted.
	 */
	/*
	 *	/ta.s is written here rather than reused: an earlier block
	 *	unlinks its temporaries, and a missing control file reads
	 *	"Can't open source file", which is not a result.
	 */
	{
	static char *tac[] = {
		"\t.text\t1\n",
		"L1:\n",
		"\t.byte\t0106,067,067\n",
		"\t.data\t1\n",
		"v.2:\n",
		"\t.long\t0\n",
		"\t.text\t0\n",
		"\t.long\t0\n",
		(char *)0
	};
	putlines("/ta.s", tac);
	}
	zg[3] = "/tz2.o"; zg[4] = "/ta.s";
	say("F77T-SPAN ta starts\n");
	(void)runit(zg);
	say("F77T-SPAN ta ends\n");
	}
	putlines("/ta.s", ta);
	tg[2] = "/ta.o"; tg[3] = "/ta.s";
	(void)runit(tg);
	say(" without ");
	sayint(scanmark("/ta.o", 0x46, 0x37, 0x37));
	say("\n");
	/*
	 *	BOILED DOWN: after data, or AT END OF FILE?
	 *
	 *	Every case that failed so far has the .stabs LAST, and the one
	 *	that worked has it FIRST.  Those are two different rules, and
	 *	they need different fixes, so /tH separates them: the same
	 *	.stabs in the MIDDLE, with a further `.text 0' and `.long'
	 *	after it.
	 *
	 *	  /tH F7 negative   the .stabs is what breaks the data before
	 *	                    it, wherever it sits
	 *	  /tH F7 positive   only an EOF .stabs breaks it, and the
	 *	                    splice's END (a token past PARSEEOF, not
	 *	                    NL) is the thing to read
	 */
	{
	static char *tH[] = {
		"\t.text\t1\n",
		"L1:\n",
		"\t.byte\t0106,067,067\n",
		"\t.data\t1\n",
		"v.2:\n",
		"\t.long\t0\n",
		"\t.stabs\t\"/tH.s\",0x64,0,0,0\n",
		"\t.text\t0\n",
		"\t.long\t0x12345678\n",
		"\t.long\t0\n",
		(char *)0
	};
	char *hg[5];

	putlines("/tH.s", tH);
	hg[0] = "/bin/as"; hg[1] = "-o";
	hg[2] = "/tH.o";   hg[3] = "/tH.s";
	hg[4] = (char *)0;
	(void)runit(hg);
	say("F77T-STABS middle ");
	sayint(scanmark("/tH.o", 0x46, 0x37, 0x37));
	say(" long ");
	sayint(scanmark("/tH.o", 0x78, 0x56, 0x34));
	say("\n");
	}
	}
	/*
	 *	PARITY SWEEP, DONE RIGHT THIS TIME.
	 *
	 *	The first version appended the `.globl' lines at the END of the
	 *	file -- i.e. AFTER the .stabs -- so the splice POSITION never
	 *	moved and all six results were identical.  A flat row from a
	 *	test that varies nothing proves nothing, and it is worth
	 *	recording that the probe was wrong rather than the theory.
	 *
	 *	Here the k `.globl' lines are written BEFORE the .stabs, after
	 *	the marker's data.  `.globl' is a directive: it emits an
	 *	opcode byte and a pointer into the TOKEN stream and emits no
	 *	bytes into any section.  So the marker stays at the SAME
	 *	object offset in all six files while the token position of the
	 *	.stabs moves.  If the results alternate with k, token parity
	 *	is the variable -- which is the shape the skip's align_up()
	 *	arithmetic predicts, since it aligns `from' and the reader
	 *	aligns a different address.
	 */
	{
	int pk;

	for (pk = 0; pk <= 5; pk++) {
		char pn2[32], po2[32];
		char *pg2[5];
		int fd2, ix;
		char gl[32];

		(void)sprintf(pn2, "/p%d.s", pk);
		(void)sprintf(po2, "/p%d.o", pk);
		fd2 = creat(pn2, 0644);
		(void)write(fd2, "\t.text\t1\n", 9);
		(void)write(fd2, "L1:\n", 4);
		(void)write(fd2, "\t.byte\t0106,067,067\n", 20);
		(void)write(fd2, "\t.data\t1\n", 9);
		(void)write(fd2, "v.2:\n", 5);
		(void)write(fd2, "\t.long\t0\n", 9);
		for (ix = 1; ix <= pk; ix++) {
			(void)sprintf(gl, "\t.globl\t_d%d\n", ix);
			(void)write(fd2, gl, strlen(gl));
		}
		/*
		 *	27, not 28.  The literal is 27 characters plus a NUL,
		 *	and writing 28 puts the NUL in the file as a stray byte
		 *	-- which the assembler would then have to parse.
		 */
		(void)write(fd2, "\t.stabs\t\"/p0.s\",0x64,0,0,0\n", 27);
		(void)write(fd2, "\t.text\t0\n", 9);
		(void)write(fd2, "\t.long\t0\n", 9);
		close(fd2);

		pg2[0] = "/bin/as"; pg2[1] = "-o";
		pg2[2] = po2;      pg2[3] = pn2;
		pg2[4] = (char *)0;
		(void)runit(pg2);
		say("F77T-PAR k=");
		sayint(pk);
		say(" ");
		sayint(scanmark(po2, 0x46, 0x37, 0x37));
		say("\n");
	}
	}
	/*
	 *	THE FILE THAT WORKS.  Assemble /ref.s ITSELF.
	 *
	 *	Every conclusion so far rests on p.o -- built from /ref.s in an
	 *	earlier stage -- HAVING worked.  If the current assembler cannot
	 *	reproduce it, then p.o is stale, "the rule is conditional" is
	 *	false, and .stabs is fatal always.  One assembly settles that,
	 *	and it is the first thing that should have been tried.
	 *
	 *	The marker searched for is "LDIO-A", which ref_s puts in its
	 *	literal pool.
	 */
	{
	char *rg[5];

	rg[0] = "/bin/as"; rg[1] = "-o";
	rg[2] = "/rj.o";   rg[3] = "/usr/tmp/results/f77ldio/p.all";
	rg[4] = (char *)0;
	(void)runit(rg);
	say("F77T-REFS LDIO ");
	sayint(scanmark("/rj.o", 'L', 'D', 'I'));
	say("\n");
	/*
	 *	WITH WHICH ASSEMBLER?
	 *
	 *	The tape carries two DIFFERENT as binaries -- 76800 bytes at
	 *	/usr/src/bin/as/as.i386/as (the one runner.sh BUILDS and uses
	 *	for every stage) and 110592 at /usr/tmp/results/bin/as.  If
	 *	/bin/as is not the fresh one, every probe in this harness has
	 *	been testing a different program from the one the build uses,
	 *	and the "conditional" behaviour is binary identity rather than
	 *	anything about .stabs at all.
	 *
	 *	Same input, both binaries, reported side by side.
	 */
	{
	char *rg2[5];

	rg2[0] = "/usr/src/bin/as/as.i386/as"; rg2[1] = "-o";
	rg2[2] = "/rj2.o";                     rg2[3] = "/usr/tmp/results/f77ldio/p.all";
	rg2[4] = (char *)0;
	(void)runit(rg2);
	say("F77T-ASBIN bin-as ");
	sayint(scanmark("/rj.o", 'L', 'D', 'I'));
	say(" fresh-as ");
	sayint(scanmark("/rj2.o", 'L', 'D', 'I'));
	say("\n");
	}
	/*
	 *	AND BISECT THE FILE THAT WORKS.  p.all carries a .stabs at
	 *	line 53 and assembles correctly; /t9.s carries one at line 7
	 *	and does not.  Prefixes of p.all, closed with a `.text 0',
	 *	name the line where the behaviour flips -- the same method
	 *	that found the trigger in one boot after fifteen replicas
	 *	failed to.
	 */
	{
	static int qn[] = { 20, 30, 40, 50, 56, 60, 70, 90, 118, 0 };
	int qi;

	for (qi = 0; qn[qi]; qi++) {
		char qo[32];
		char *qg[5];

		if (pref("/usr/tmp/results/f77ldio/p.all", "/pq.s", qn[qi]) < 0)
			break;
		(void)sprintf(qo, "/pq%d.o", qn[qi]);
		qg[0] = "/bin/as"; qg[1] = "-o";
		qg[2] = qo;        qg[3] = "/pq.s";
		qg[4] = (char *)0;
		(void)runit(qg);
		say("F77T-PREF ");
		sayint(qn[qi]);
		say(" ");
		sayint(scanmark(qo, 'L', 'D', 'I'));
		say("\n");
		(void)unlink("/pq.s");
		(void)unlink(qo);
	}
	}
	}

	/*
	 *	WHICH FILE THE -S RUN WROTE is not something to assume.  The
	 *	driver names its output from the source and changes the last
	 *	character to 's', so `f77 -S /f2.f' should leave /f2.s -- but
	 *	the A/B below used a hard-coded /f2.s and every link after it
	 *	failed with no message, which is what an assembler does when
	 *	its input is not there.  So the path is discovered here and
	 *	named on the console, and the A/B uses the same one.
	 */
	asmfile[0] = "/a.ous"; asmfile[1] = "/a.s"; asmfile[2] = "/f2.s";

	if ((fd = open(asmfile[0], 0)) >= 0)
		asmfound = asmfile[0];
	else if ((fd = open(asmfile[1], 0)) >= 0)
		asmfound = asmfile[1];
	else if ((fd = open(asmfile[2], 0)) >= 0)
		asmfound = asmfile[2];
	if (fd >= 0) {
		say("F77T-ASM follows ");
		say(asmfound);
		say("\n");
		while ((n = read(fd, buf, sizeof buf)) > 0)
			write(2, buf, n);
		close(fd);
		say("F77T-ASM end\n");
	} else {
		say("F77T-NOASM no assembly file was left by -S\n");
	}

	/*
	 *	THE KNOWN-GOOD SOURCE THROUGH THE DRIVER.
	 *
	 *	/xA, /xB, /xC and /xD all came out silent -- assembled and linked
	 *	by all four combinations of the two assemblers and the two
	 *	linkers, which means the toolchain is not the variable.  The last
	 *	variable left is the SOURCE: f2.f is mine, and f77ldio.f is the
	 *	one whose hand-built twin prints.
	 *
	 *	So f77 gets the identical text of f77ldio.f, one file, and the
	 *	result is run.  If this prints and f2.f does not, my Fortran is
	 *	at fault and neither the driver nor the toolchain ever was.
	 */
	{
	char *qlines[10];

	qlines[0] = "      PROGRAM LDIO\n";
	qlines[1] = "      REAL X\n";
	qlines[2] = "      INTEGER K\n";
	qlines[3] = "      K = 7\n";
	qlines[4] = "      X = 2.5\n";
	qlines[5] = "      WRITE(6,*) 'LDIO-A str'\n";
	qlines[6] = "      STOP 'LDIO DONE'\n";
	/*
	 *	END IS NOT OPTIONAL, and its absence is silent in a way that cost
	 *	a run: without it pass 1 says only "Warning on line 7 of /q.f:
	 *	missing END statement" -- a warning, not an error -- and emits
	 *	assembly in which the message is not present at all.  The scan
	 *	then reported "LDIO DONE not found in the image" and I read that
	 *	as a compiler fault.  It was this table's fault.
	 */
	qlines[7] = "      END\n";
	qlines[8] = (char *)0;

	unlink("/q.f");
	unlink("/qprog");
	if (putlines("/q.f", qlines)) {
		char *qc[5], *qr[2];

		qc[0] = "/usr/bin/f77"; qc[1] = "-o"; qc[2] = "/qprog";
		qc[3] = "/q.f"; qc[4] = (char *)0;
		runit(qc);
		say("F77T-QLDIO run follows\n");
		qr[0] = "/qprog"; qr[1] = (char *)0;
		runit(qr);
		say("F77T-QLDIO end\n");
	} else {
		say("F77T-QLDIO could not write q.f\n");
	}
	}

	/*
	 *	A 2x2 ON A KNOWN-GOOD INPUT, RUN BY THE SHELL.
	 *
	 *	f77's own build of f77ldio's source prints a null string while the
	 *	hand-built one prints correctly, and the assembly is equivalent.
	 *	The only things f77 uses that nothing else in this tree uses are
	 *	the CROSS-BUILT as and ld.  So: take /ref.s -- the working
	 *	f77ldio assembly, shipped for the purpose -- and build it four
	 *	ways.
	 *
	 *	RUN BY /bin/sh, and that is the point.  Every earlier version of
	 *	this comparison was a hand-built argv array, and three of them
	 *	were wrong in ways only the console showed: one had no NULL
	 *	terminator, one omitted libc, one omitted -o entirely so ld wrote
	 *	a.out somewhere else.  A shell command string cannot have any of
	 *	those faults, and the shell is one of the things this port tests
	 *	anyway.
	 *
	 *	      as           ld            program
	 *	  /bin/as  (cross)  /bin/ld (cross)   /r1     what f77 does
	 *	  /bin/as  (cross)  /xt_ld  (VAX)     /r2     as cross, ld VAX
	 *	  /xt_as   (VAX)    /bin/ld (cross)   /r3     as VAX, ld cross
	 *	  /xt_as   (VAX)    /xt_ld  (VAX)     /r4     what the gate does
	 *
	 *	If /r4 prints and /r1 does not, the cross-built toolchain is at
	 *	fault and this is the first test in the tree to say so.
	 */
	{
	/*
	 *	UNROLLED, with no loop and no case statement.
	 *
	 *	The first version used `for c in 1 2 3 4; do ... done' and this
	 *	shell answered "/diag.sh: syntax error at line 1: `do'
	 *	unexpected" -- a parsing rule of 4.3BSD's sh that I got wrong,
	 *	which cost a boot and looks exactly like a broken script.  Four
	 *	straight-line commands cannot have that problem.
	 */
	char *dl[30];

	dl[0] = "L=/lib/crt0.o\n";
	dl[1] = "A='/usr/lib/libF77.a /usr/lib/libI77.a /usr/lib/libm.a /usr/lib/libc.a'\n";
	dl[2] = "echo F77T-Q1\n";
	dl[3] = "/bin/as -o /r1.o /ref.s && /bin/ld -T 0x40000000 -e start -n $L /r1.o $A -o /r1 && /r1\n";
	dl[4] = "echo F77T-Q2\n";
	dl[5] = "/bin/as -o /r2.o /ref.s && /xt_ld -T 0x40000000 -e start -n $L /r2.o $A -o /r2 && /r2\n";
	dl[6] = "echo F77T-Q3\n";
	dl[7] = "/xt_as -o /r3.o /ref.s && /bin/ld -T 0x40000000 -e start -n $L /r3.o $A -o /r3 && /r3\n";
	dl[8] = "echo F77T-Q4\n";
	dl[9] = "/xt_as -o /r4.o /ref.s && /xt_ld -T 0x40000000 -e start -n $L /r4.o $A -o /r4 && /r4\n";
	dl[10] = "rm -f /q.s\n";
	dl[11] = "/usr/bin/f77 -S /q.f\n";
	dl[12] = "echo F77T-Q6-sfile\n";
	dl[13] = "[ -f /q.s ] && echo F77T-Q6-present\n";
	dl[14] = "[ -f /q.s ] || echo F77T-Q6-absent\n";
	/*
	 *	A FIFTH LINK, with -o FIRST instead of last.
	 *
	 *	Every diag link so far put `-o /rN' after the archives; the
	 *	working hand link in runner.sh puts `-o' before crt0.  If ld
	 *	reads its arguments left to right and treats `-o' differently
	 *	depending on what came before, that ordering is the whole
	 *	difference between a working image and a silent one.
	 */
	dl[15] = "/xt_as -o /r5.o /ref.s && /xt_ld -T 0x40000000 -e start -n -o /r5 /lib/crt0.o /r5.o $A && /r5\n";
	/*
	 *	THE OCTAL QUESTION, directly.
	 *
	 *	`.byte 0114,0104' is "LD": 0114 octal is 76 decimal is 'L'.  If
	 *	this `as' reads a leading-zero number as DECIMAL, it emits 114
	 *	('r') instead of 76 ('L'), every string literal in every Fortran
	 *	program is corrupted, and a scan for ASCII "LDIO DONE" finds
	 *	nothing because the bytes are all shifted.  That would explain
	 *	every symptom in this stage at once: the STOP message prints as
	 *	NULs because the pointer arithmetic is fine and the DATA is
	 *	wrong.
	 *
	 *	Two bytes in, the object's text out.  4c 44 means octal was
	 *	understood; 72 44 means it was not.
	 */
	/*
	 *	FOUR VARIATIONS, to find WHAT zeroes the .byte data.
	 *
	 *	The evidence: /r1.o's text[0..32] is byte-identical to the working
	 *	p.o -- so the assembler laid out the code right -- but at
	 *	text+272, where p.o holds "LDIO DONE", /r1.o holds 32 zeros.  The
	 *	whole literal block is zeroed, in a file of this shape, while a
	 *	six-line file of nothing but .byte lines comes out correct.
	 *
	 *	What differs is context.  In ref.s every .byte block is preceded
	 *	by a LABEL (`L15:'), and the blocks are interleaved with .long.
	 *	So four files, each assembled and dumped:
	 *
	 *	  /v1.s  .byte alone                  -- the case that works
	 *	  /v2.s  a label, then .byte          -- does the label zero it?
	 *	  /v3.s  a .long, then .byte          -- does .long zero it?
	 *	  /v4.s  label + .long + .byte        -- the ref.s shape
	 *
	 *	Each object's first 8 text bytes are printed.  4c 44 is right;
	 *	00 00 is the fault.
	 */
	/*
	 *	BISECTION, inside the failing file.
	 *
	 *	Four tiny files all came out correct (4c 44 in every one), so
	 *	`.byte', labels and `.long` are not the fault on their own.  The
	 *	fault appears only in a file this size.  So: assemble /ref.s, and
	 *	then assemble CUT-DOWN copies of it -- first 20 lines, first 40,
	 *	first 60 -- and report where the string stops appearing.  The
	 *	first prefix that loses it brackets the construct.
	 *
	 *	FIND each object for "LDIO-A" (at ref.s line 5) and "LDIO DONE"
	 *	(line 22).  Two strings, so "everything zero" and "only later
	 *	lines zero" are different answers.
	 */
	/*
	 *	SIX CANDIDATES, each five lines, one construct each.
	 *
	 *	The first difference between the working object and as's is at
	 *	text offset 246: everything before it -- 246 bytes of code and
	 *	branch displacements -- is byte-identical.  From 246 the working
	 *	object holds the literal pool (00 00 20 40  2.5, then
	 *	"LDIO-A str", then "LDIO DONE") and as's holds 42 ZEROS.  So the
	 *	fault is not layout and not the instructions: the DATA-EMITTING
	 *	directives at the end of that file write nothing.
	 *
	 *	Four small files of `.byte' already worked, so size matters --
	 *	or a directive that appears only in the real file.  `.align 1'
	 *	is the last thing before the literals and it is the only
	 *	directive here not yet tested.
	 *
	 *	  /w1  .align 1 then .byte
	 *	  /w2  .align 1 then .long then .byte
	 *	  /w3  .text 0 then .text 1 then .byte
	 *	  /w4  forty .long lines then .byte   (size, not shape)
	 */
	/*
	 *	(removed -- see the C block below, which drives as directly)
	 */
	dl[23] = "head -12 /ref.s > /r0.s\n";
	dl[24] = "/bin/as -o /r0.o /r0.s\n";
	dl[25] = "echo F77T-R0-done\n";
	dl[26] = "echo F77T-H-done\n";
	dl[27] = (char *)0;

	/*
	 *	/s1.s and /s2.s: 400 and 1200 `.long' lines, then the two-byte
	 *	literal.  Written from C, without a shell loop.
	 */
	{
	static char *big1[402], *big2[1202];
	int bi;

	big1[0] = ".text 1\n";
	big2[0] = ".text 1\n";
	for (bi = 1; bi <= 400; bi++)
		big1[bi] = ".long 9\n";
	big1[401] = ".byte 0114,0104\n";
	for (bi = 1; bi <= 1200; bi++)
		big2[bi] = ".long 9\n";
	big2[1201] = ".byte 0114,0104\n";
	(void)putlines("/s1.s", big1);
	(void)putlines("/s2.s", big2);
	}

	{
	static char *h1[3], *h2[4], *h3[3], *h4[3];

	h1[0] = "\t.byte\t0x00,0x00,0x20,0x40\t# 2.5\n";
	h1[1] = (char *)0;
	h2[0] = "\t.byte\t0x00,0x00,0x20,0x40\t# 2.5\n";
	h2[1] = ".byte 0114,0104\n";
	h2[2] = (char *)0;
	h3[0] = ".byte 0114,0104\t# LD\n";
	h3[1] = (char *)0;
	h4[0] = "\t.byte 0114,0104\n";
	h4[1] = (char *)0;
	(void)putlines("/h1.s", h1);
	(void)putlines("/h2.s", h2);
	(void)putlines("/h3.s", h3);
	(void)putlines("/h4.s", h4);
	}

	if (putlines("/diag.sh", dl)) {
		char *shc[4];

		shc[0] = "/bin/sh";
		shc[1] = "/diag.sh";
		shc[2] = (char *)0;
		say("F77T-Q2 start\n");
		runit(shc);
		say("F77T-Q2 end\n");

		/*
		 *	THE SAME QUESTIONS, ASKED OF THE BYTES.
		 *
		 *	In the assembly a string is a list of OCTAL BYTES
		 *	(`.byte 0114,0104' is "LD"), so `grep LDIO /q.s' would
		 *	report absence for a correct file -- a trap this file fell
		 *	into once.  In a linked image the string is ASCII.  Both
		 *	are searched here, by hand, so the answer is about the file.
		 */
		{
		char *oct;	/* "0114,0104" -- L then D, as the assembler writes it */
		char *asc;	/* "LDIO DONE" -- as the image holds it */

		oct = "0114,0104";
		asc = "LDIO DONE";
		say("F77T-FIND ref.s octal-LD ");
		sayint(findbytes("/ref.s", oct, 9));
		say("\n");
		say("F77T-FIND q.s octal-LD ");
		sayint(findbytes("/q.s", oct, 9));
		say("\n");
		say("F77T-FIND r1 ascii ");
		sayint(findbytes("/r1", asc, 9));
		say("\n");
		say("F77T-FIND r4 ascii ");
		sayint(findbytes("/r4", asc, 9));
		say("\n");
		/*
		 *	The OBJECTS as well, so the question "did as keep it" is
		 *	answered before the question "did ld keep it".
		 */
		say("F77T-FIND r1.o ascii ");
		sayint(findbytes("/r1.o", asc, 9));
		say("\n");
		/*
		 *	THE FIRST STRING AND THE FIRST LITERAL TOO.
		 *
		 *	The minimal probe's object came out `4c 44 49 4f 2d 41
		 *	20 73` -- "LDIO-A s" -- which is EIGHT correct bytes and
		 *	then garbage, not eight zeros.  So "as writes zeros" is
		 *	not what the small case shows, and the 32 zeros I read at
		 *	text+272 may be a region that is not where this object
		 *	puts its data.  Both strings and the 2.5 float are
		 *	searched here, and the first 16 text bytes dumped, so
		 *	"nothing was written" and "written somewhere else" stop
		 *	being the same answer.
		 */
		say("F77T-FIND r1.o LDIO-A ");
		sayint(findbytes("/r1.o", "LDIO-A", 6));
		say("\n");
		say("F77T-FIND o.o  LDIO-A ");
		sayint(findbytes("/o.o", "LDIO-A", 6));
		say("\n");
		say("F77T-FIND r4.o ascii ");
		sayint(findbytes("/r4.o", asc, 9));
		say("\n");
		/*
		 *	AND THE OBJECTS' OWN HEADERS.  /r1.o came from /ref.s,
		 *	which has the string at offset 58; /o.o came from a
		 *	two-line file and has its text.  If /r1.o's header says
		 *	text 0 or data 0, the assembler stopped early on a
		 *	larger file, and the size is the clue.  Also printed:
		 *	the object's size, so "as wrote nothing" and "as wrote
		 *	something empty" are not confused.
		 */
		{
		char *oh;
		int ohgot;

		oh = (char *)buf;
		ohgot = 0;
		if ((fd = open("/r1.o", 0)) >= 0) {
			ohgot = (int)lseek(fd, 0L, 2);
			(void)lseek(fd, 0L, 0);
			(void)read(fd, oh, 32);
			close(fd);
			say("F77T-OHDR r1.o filesize ");
			sayint(ohgot);
			say(" magic ");
			soct(oh, 0);
			say(" text ");
			sayint(soctv(oh, 4));
			say(" data ");
			sayint(soctv(oh, 8));
			say(" syms ");
			sayint(soctv(oh, 16));
			say("\n");
			/*
			 *	THE WHOLE TEXT SEGMENT, 32 bytes a line.
			 *
			 *	Every measurement so far has been a guess at where
			 *	the data sits.  /r1.o is 851 bytes with the same
			 *	header as the working p.o; 288 bytes of text is
			 *	nine lines here, and diffing it against p.o on
			 *	the host shows exactly where the corruption
			 *	begins and what shape it has -- which is what
			 *	names a bug.
			 */
			if ((fd = open("/r1.o", 0)) >= 0) {
				static char tseg[288];
				int n2, k2;

				(void)lseek(fd, 32L, 0);
				n2 = read(fd, tseg, sizeof tseg);
				close(fd);
				say("F77T-TEXT r1.o n=");
				sayint(n2);
				say("\n");
				for (k2 = 0; k2 + 32 <= n2; k2 += 32) {
					say("F77T-TEXT ");
					shown(tseg + k2, 32);
					say("\n");
				}
			}
		}
		}
		say("F77T-FIND r5 ascii ");
		sayint(findbytes("/r5", asc, 9));
		say("\n");
		/*
		 *	And the two bytes the octal probe's object holds.
		 *	text starts at file offset 32 in a 32-byte a.out header.
		 */
		/*
		 *	The bisected objects: does each prefix keep each string?
		 */
		/*
		 *	0x00,0x00,0x20,0x40 -- the four bytes the hex line
		 *	should produce.
		 */
		/*
		 *	TWO TEXT SECTIONS WITH CONTENT IN BOTH.
		 *
		 *	Every case I have built so far put content in ONE text
		 *	section.  ref.s puts the literals in `.text 1' and the
		 *	code in `.text 0', and that is the one structural thing
		 *	not yet tested.
		 *
		 *	roundsegments() gives section 0 origin 0 and section 1
		 *	origin round(section 0's size); each section has its own
		 *	BFILE buffer, and all of them write into ONE fd at
		 *	per-section offsets.  If section 0's writes run over
		 *	section 1's offsets, section 1's buffered bytes are lost
		 *	and the file keeps the right size with zeros there --
		 *	exactly the shape of the corruption.
		 */
		{
		char *va[5];
		char *tn[8];
		int vi;

		static char *t1[] = {
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22\n",
			(char *)0
		};
		static char *t2[] = {
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22\n",
			"\t.text\t0\n",
			"\t.long\t0xdeadbeef\n",
			(char *)0
		};
		static char *t3[] = {
			"\t.text\t0\n",
			"\t.long\t0xdeadbeef\n",
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22\n",
			(char *)0
		};
		/*
		 *	t4/t5: ref.s's shape exactly -- content in .text 1, .data 1
		 *	AND .text 0.  ref.s has four segments with content and
		 *	every small case so far has had at most two.
		 */
		static char *t4[] = {
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22\n",
			"\t.data\t1\n",
			"\t.long\t0xcafebabe\n",
			"\t.data\t0\n",
			"\t.long\t0x0badf00d\n",
			"\t.text\t0\n",
			"\t.long\t0xdeadbeef\n",
			(char *)0
		};
		/*
		 *	t5: section 0 UNALIGNED.
		 *
		 *	Every test so far made section 0 a multiple of 4, and
		 *	`roundsegments()' rounds each origin to FW.  ref.s's code
		 *	section is 243 bytes -- NOT a multiple of 4 -- so section
		 *	1's origin is round(243,4) = 244 and its buffer starts at
		 *	32+244 = 276, which is not a multiple of 4 either.
		 */
		static char *t5[] = {
			"\t.text\t0\n",
			"\t.byte\t0xaa,0xbb,0xcc\n",
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22\n",
			(char *)0
		};
		/*
		 *	t6: section 0 three bytes, section 1 five bytes -- the
		 *	smallest shape that puts an unaligned section 0 in front of
		 *	a section 1 with content, which is what ref.s does at 243
		 *	and 45.
		 */
		static char *t6[] = {
			"\t.text\t0\n",
			"\t.byte\t0xaa,0xbb,0xcc\n",
			"\t.text\t1\n",
			"\t.byte\t0x11,0x22,0x33,0x44,0x55\n",
			(char *)0
		};

		tn[0] = "/t1.o"; tn[1] = "/t2.o"; tn[2] = "/t3.o";
		tn[3] = "/t4.o"; tn[4] = "/t5.o"; tn[5] = "/t6.o"; tn[6] = (char *)0;
		(void)putlines("/t1.s", t1);
		(void)putlines("/t2.s", t2);
		(void)putlines("/t3.s", t3);
		(void)putlines("/t4.s", t4);
		(void)putlines("/t5.s", t5);
		(void)putlines("/t6.s", t6);

		for (vi = 0; tn[vi]; vi++) {
			char src[6], out[6];
			int k4, sz4;

			k4 = 0; src[k4++]='/'; src[k4++]='t';
			src[k4++]='1'+vi; src[k4++]='.'; src[k4++]='s'; src[k4++]=0;
			k4 = 0; out[k4++]='/'; out[k4++]='t';
			out[k4++]='1'+vi; out[k4++]='.'; out[k4++]='o'; out[k4++]=0;

			unlink(out);
			va[0] = "/bin/as"; va[1] = "-o"; va[2] = out;
			va[3] = src; va[4] = (char *)0;
			runit(va);

			sz4 = 0;
			if ((fd = open(out, 0)) >= 0) {
				char hb[48];
				int got4;

				got4 = read(fd, hb, sizeof hb);
				close(fd);
				say("F77T-T2 ");
				say(src);
				say(" textsize ");
				if (got4 >= 8) sayint(soctv(hb, 4));
				say(" text ");
				shown(hb + 32, got4 > 44 ? 12 : (got4 > 32 ? got4 - 32 : 0));
				say("\n");
				(void)sz4;
			} else {
				say("F77T-T2 ");
				say(src);
				say(" NO OBJECT\n");
			}
		}
		}

		say("F77T-H h1(hex alone) ");
		sayint(findbytes("/h1.o", "\000\000\040\100", 4));
		say(" h2(hex+octal) LD ");
		sayint(findbytes("/h2.o", "LD", 2));
		say(" h3(octal+#) ");
		sayint(findbytes("/h3.o", "LD", 2));
		say(" h4(tab octal) ");
		sayint(findbytes("/h4.o", "LD", 2));
		say("\n");

		{
		char *ob;
		int got2;

		ob = (char *)buf;
		if ((fd = open("/o.o", 0)) >= 0) {
			got2 = read(fd, ob, 40);
			close(fd);
			say("F77T-OCT wordsize ");
			h2(ob, 4);
			say(" text12 ");
			shown(ob + 32, 12);
			say(" (4c 44 49 4f 20 44 = LDIO D = ok; all zeros = dropped)\n");
			(void)got2;
		} else {
			say("F77T-OCT no object from as\n");
		}
		}
		}
	}
	}

	/*
	 *	AND THE ONE THAT MATTERS: is the string IN the program at all?
	 *
	 *	s_stop printed "STOP: " and then zeros, so the length reached
	 *	libI77 and the pointer did not reach the string.  Scanning the
	 *	text segment for the message's own bytes answers the question the
	 *	relocation questions keep circling: if "LDIO DONE" is in the
	 *	executable, the code and data are right and only a pointer is
	 *	wrong; if it is not, the assembler dropped it and every
	 *	relocation argument was beside the point.
	 */
	if ((fd = open("/qprog", 0)) >= 0) {
		/*
		 *	STREAMED, not buffered in 512 bytes.
		 *
		 *	The first version read at most sizeof buf and reported
		 *	"NOT-FOUND in the first 512 bytes", which is a statement
		 *	about the buffer and not about the image.  This walks the
		 *	whole file a chunk at a time, keeping nine bytes of
		 *	overlap so a message spanning a chunk boundary is still
		 *	seen.
		 */
		static char chunk[512];
		int got, i2, hit, off, first;

		off = 0;
		hit = -1;
		first = 1;
		got = 0;
		for (;;) {
			i2 = read(fd, chunk, sizeof chunk);
			if (i2 <= 0)
				break;
			got += i2;
			if (first) {
				say("F77T-SCAN qprog textsize ");
				h2(chunk, 4);
				say(" data ");
				h2(chunk, 8);
				say(" bytes-read-so-far ");
				sayint(got);
				say("\n");
				first = 0;
			}
			{
			register int k;
			for (k = 0; k + 9 <= i2; k++)
				if (chunk[k]=='L' && chunk[k+1]=='D' &&
				    chunk[k+2]=='I' && chunk[k+3]=='O' &&
				    chunk[k+4]==' ' && chunk[k+5]=='D' &&
				    chunk[k+6]=='O' && chunk[k+7]=='N' &&
				    chunk[k+8]=='E') {
					hit = off + k;
					break;
				}
			if (hit >= 0)
				break;
			}
			off += i2;
		}
		close(fd);
		/*
		 *	AND THE HEADER, in octal, so the image's own numbers can
		 *	be read on the host rather than inferred from positions.
		 *	text, data, bss, syms, entry, trsize, drsize -- the seven
		 *	fields that place everything in the file.
		 */
		{
		char *hd;
		int k2;

		hd = (char *)buf;
		if ((fd = open("/qprog", 0)) >= 0) {
			k2 = read(fd, hd, 32);
			close(fd);
			if (k2 == 32) {
				say("F77T-HDR");
				for (k2 = 0; k2 < 8; k2++) {
					say(" ");
					soct(hd, k2 * 4);
				}
				say("\n");
			}
		}
		}
		if (hit >= 0) {
			say("F77T-SCAN FOUND \"LDIO DONE\" at offset ");
			sayint(hit);
		} else {
			say("F77T-SCAN NOT-FOUND in ");
			sayint(got);
			say(" bytes");
		}
		say("\n");
	}

	/*
	 * And the program f77 built.  Its OUTPUT is the evidence: a
	 * list-directed record reaching the console means the driver's
	 * product ran, and an absent one means it did not -- which is the
	 * question this test is down to.
	 */
	runargv[0] = "/ftest";
	runargv[1] = (char *)0;
	runit(runargv);

	say("F77T-RAN the program f77 built\n");
	/*
	 *	IS THE FCVS CORPUS ON THIS MEDIUM?
	 *
	 *	F7 needs 64 Fortran files on the disk the compiler runs on, and
	 *	the route is mkmedia's --extra into /fcvs.  That route has never
	 *	been used for a directory of files, so before any stage depends
	 *	on it, count what actually arrived.  A count of zero would mean
	 *	the staging silently did nothing, which is the failure mode
	 *	worth catching here rather than three stages later.
	 */
	{
	int nf, cf;
	char fname[32];

	/*
	 *	open(), not stat(): this file has no headers at all (K&R,
	 *	implicit declarations) and `struct stat' would need one.  An
	 *	open that succeeds is enough to know the file is there.
	 */
	nf = 0;
	for (cf = 1; cf <= 99; cf++) {
		int fd2;

		(void)sprintf(fname, "/fcvs/fm%03d.f", cf);
		fd2 = open(fname, 0);
		if (fd2 >= 0) {
			close(fd2);
			nf++;
		}
	}
	say("F77T-FCVS mains on the medium: ");
	sayint(nf);
	say("\n");
	}
	say("F77T-DONE\n");
	for (;;)
		pause();
}
