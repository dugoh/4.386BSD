/*
 * ccmin.c -- run cc with the smallest possible argument list.
 *
 * cc -o /t /t.c crashed with pc past the end of its own image.  The suspect
 * is argv handling, so this runs it with progressively more arguments and
 * prints cc's exit status at each step.  A failure at one argument and not
 * at two says "argv[1]"; a failure at both says the driver itself.
 *
 * It also prints each argv element from cc's own point of view first, so a
 * disagreement about argc/argv shows up before cc is blamed.
 */

putsA(s)
	char *s;
{
	register char *p;
	register int n;

	for (p = s, n = 0; *p++; n++)
		;
	write(2, s, n);
}

putnumA(n)
	register int n;
{
	char b[12];
	register int i;

	if (n == 0) {
		write(2, "0", 1);
		return;
	}
	i = 0;
	while (n > 0) {
		b[i++] = '0' + n % 10;
		n = n / 10;
	}
	while (i > 0)
		write(2, &b[--i], 1);
}

char	src[] = "main(){return 0;}\n";
char	plain[] = "main(){return 0;}\n";
/*
 * Constructs, one at a time.  `ccom' rejects `main(){return 0;}' outright;
 * these narrow it to a single piece of syntax.  K&R, so no local aggregate
 * initialisers -- every one of these is file scope.
 */
char	v0[] = "int x;\n";
char	v1[] = "int x = 1;\n";
char	v2[] = "f(){}\n";
char	v3[] = "f(){return;}\n";
char	v4[] = "int f(){return 0;}\n";
char	v5[] = "f(){return 0;}\n";
char	v6[] = "main(){}\n";
char	v7[] = "main()\n{\n}\n";
char	v8[] = "main() { return 0; }\n";

/*
 * dump -- print a file's length and its first bytes.
 *
 *	cpp is invoked correctly and ccom then says `"/t.c", line 1: syntax
 *	error' -- and that file name can only have come from cpp's own line
 *	directive, so cpp produced *something*.  Printing it settles what.
 */
dump(path)
	char *path;
{
	char b[512];
	register int fd, n, i;

	fd = open(path, 0);
	if (fd < 0) {
		putsA("CCMIN-DUMP ");
		putsA(path);
		putsA(": no such file\n");
		return;
	}
	putsA("CCMIN-DUMP ");
	putsA(path);
	putsA(": ");
	n = read(fd, b, sizeof b);
	putsA(n < 0 ? "read error" : "");
	putnumA(n);
	putsA(" bytes\n");
	for (i = 0; i < n && i < 200; i++) {
		if (b[i] == '\n')
			write(2, "\\n", 2);
		else if (b[i] == '\t')
			write(2, "\\t", 2);
		else
			write(2, &b[i], 1);
	}
	putsA("\n");
	close(fd);
}

tryx(prog, what, a1, a2, a3, a4, a5)
	char *prog, *what, *a1, *a2, *a3, *a4, *a5;
{
	register int pid, i;

	putsA("CCMIN try ");
	putsA(what);
	putsA("\n");
	pid = fork();
	if (pid == 0) {
		execl(prog, prog, a1, a2, a3, a4, a5, (char *)0);
		putsA("CCMIN-EXEC-FAILED\n");
		exit(1);
	}
	if (pid < 0) {
		putsA("CCMIN-FORK-FAILED\n");
		return;
	}
	while ((i = wait((int *)0)) != pid)
		if (i == -1)
			break;
	putsA("CCMIN returned\n");
}

/*
 * shcmd -- build "/lib/ccom < in > out" for a given pair of names.
 *
 *	Static, returned by pointer: this libc's printf has no %s width forms
 *	worth trusting and a static avoids the allocation entirely.  One
 *	caller at a time, which is true here.
 */
static char shbuf[128];
char *
shcmd(from, to)
	char *from, *to;
{
	register char *p;
	register char *q;

	p = shbuf;
	for (q = "/lib/ccom < "; *q; )
		*p++ = *q++;
	for (q = from; *q; )
		*p++ = *q++;
	for (q = " > "; *q; )
		*p++ = *q++;
	for (q = to; *q; )
		*p++ = *q++;
	*p = 0;
	return (shbuf);
}

/*
 * tryv -- write a buffer to a file and run ccom on it.
 *
 *	Reports only whether the assembly came out non-empty, because that is
 *	the whole question at this stage: which constructs does this compiler
 *	accept?
 */
tryv(path, body, what)
	char *path, *body, *what;
{
	register int fd, k;
	char out[40];

	putsA("CCMIN-SYN ");
	putsA(what);
	putsA("\n");
	fd = creat(path, 0644);
	if (fd < 0) {
		putsA("CCMIN-FAIL creat\n");
		return;
	}
	for (k = 0; body[k]; k++)
		;
	(void)write(fd, body, k);
	close(fd);
	for (k = 0; path[k]; k++)
		out[k] = path[k];
	out[k - 1] = 's';
	out[k] = 0;
	(void)unlink(out);
	putsA("  input is: ");
	for (k = 0; body[k]; k++)
		write(2, &body[k], 1);
	putsA("\n");
	/*
	 * Run it the way the GATE runs it -- one filename, output on stdout
	 * redirected by a shell -- because that is the form known to work:
	 *
	 *	./ccom /usr/tmp/tc.i > /usr/tmp/tc.s
	 *
	 *	If this succeeds where the two-filename form failed, the
	 *	difference is ccom's freopen-to-stdout path, not its parser.
	 */
	tryx("/bin/sh", "  sh -c", "-c", shcmd(path, out), (char *)0, (char *)0, (char *)0);
	fd = open(out, 0);
	if (fd < 0) {
		putsA("  -> NO OUTPUT\n");
		return;
	}
	k = read(fd, out, 40);
	close(fd);
	putsA("  -> ");
	putnumA(k < 0 ? -1 : k);
	putsA(" bytes\n");
}

main()
{
	register int fd, i;

	putsA("CCMIN-START\n");
	while (wait((int *)0) > 0)
		;

	fd = creat("/t.c", 0644);
	if (fd < 0) {
		putsA("CCMIN-FAIL creat\n");
		return (1);
	}
	for (i = 0; src[i]; i++)
		;
	if (write(fd, src, i) != i) {
		putsA("CCMIN-FAIL write\n");
		return (1);
	}
	close(fd);

	/*
	 * One argument: a file that does not exist.  cc should fail cleanly
	 * at the first cpp call, having parsed no options at all.
	 */
	tryx("/bin/cc", "one-arg", "/nonexistent.c", (char *)0, (char *)0, (char *)0, (char *)0);

	/*
	 * Two: the real shape, minus -o.
	 */
	tryx("/bin/cc", "two-arg", "/t.c", (char *)0, (char *)0, (char *)0, (char *)0);

	/*
	 * Three: the shape that crashed.
	 */
	tryx("/bin/cc", "-o t.c", "-o", "/t", "/t.c", (char *)0, (char *)0);

	/*
	 * cpp on its own, with the arguments cc would give it.  cc with no
	 * arguments reaches ld, so the tmp0/strspl block runs; the crash is
	 * therefore in the per-file loop -- and the first thing that loop
	 * does is exec cpp.  A vfork child shares the parent's memory, so a
	 * child that dies takes the parent with it and the trap report still
	 * says "cc": u_comm only changes when exec succeeds.
	 */
	tryx("/lib/cpp", "cpp-direct", "/t.c", "/t.i", (char *)0, (char *)0, (char *)0);
	dump("/t.i");

	/*
	 * ccom on the file cpp just wrote.
	 *
	 *	The dump above shows cpp produced exactly
	 *	`# 1 "/t.c"\nmain(){return 0;}\n' -- correct, 29 bytes.  So
	 *	the question is no longer "did cpp work" but "does this ccom
	 *	accept that".  Same input, one tool at a time.
	 */
	tryx("/lib/ccom", "ccom-direct", "/t.i", "/t.s", (char *)0, (char *)0, (char *)0);
	dump("/t.s");

	/*
	 * The same source WITHOUT the `# 1 "/t.c"' line cpp puts first.
	 *
	 *	If this is accepted, ccom's problem is the line directive; if it
	 *	is rejected too, ccom cannot parse `main(){return 0;}' at all and
	 *	the directive is irrelevant.  Two files, one difference.
	 */
	{
		register int fd2, k2;

		fd2 = creat("/p.c", 0644);
		if (fd2 >= 0) {
			for (k2 = 0; plain[k2]; k2++)
				;
			(void)write(fd2, plain, k2);
			close(fd2);
			tryx("/lib/ccom", "ccom-plain", "/p.c", "/p.s",
			    (char *)0, (char *)0, (char *)0);
			dump("/p.s");
		}
	}

	/*
	 * And cc with its OWN debug flag, -d.
	 *
	 *	callsys() prints the command it is about to run when `debug' is
	 *	set, so this traces every stage through code that is already in
	 *	cc -- no probe, nothing to get wrong.  The last line printed is
	 *	the stage that died.
	 */
	/*
	 * One construct at a time, through ccom alone.
	 */
	tryv("/n0.c", v0, "v0 int x;");
	tryv("/n1.c", v1, "v1 int x = 1;");
	tryv("/n2.c", v2, "v2 f(){}");
	tryv("/n3.c", v3, "v3 f(){return;}");
	tryv("/n4.c", v4, "v4 int f(){return 0;}");
	tryv("/n5.c", v5, "v5 f(){return 0;}");
	tryv("/n6.c", v6, "v6 main(){}");
	tryv("/n7.c", v7, "v7 main()\n{\n}");
	tryv("/n8.c", v8, "v8 main() { return 0; }");

	/*
	 * And the control that settles whether this is the compiler or the
	 * harness: a file the gate ALREADY compiles with this same ccom --
	 * the preprocessed source of one of the port's own tools.  If the
	 * port-built ccom compiles that, it can parse C and my little test
	 * files are at fault; if it cannot, the port-built ccom is broken.
	 */
	/*
	 * The same three files the host just fed the VAX ccom, so the two
	 * compilers answer the same question about the same bytes.
	 */
	tryv("/q1.c", v5, "q1 f(){return 0;}");
	tryv("/q2.c", v0, "q2 int x;");
	tryv("/q3.c", v7, "q3 main() braces");

	tryx("/bin/cc", "cc -d", "-d", "-o", "/t", "/t.c", (char *)0);

	/*
	 * And again with -S, which stops after the assembler and leaves the
	 * .s behind.  That separates "cpp wrote nothing" from "ccom rejected
	 * it": if the .s exists and is empty, the preprocessor failed; if it
	 * does not exist, ccom never ran.
	 */
	tryx("/bin/cc", "cc -d -S", "-d", "-S", "-o", "/t.s", "/t.c");

	putsA("CCMIN-OK\n");
	for (;;)
		pause();
}
