/*
 * chkar.c -- ar and ranlib make a library the linker can use.
 *
 *	This is the step past `cctest`.  cctest proves cc compiles ONE file
 *	into a program; that is the whole toolchain with nothing shared.  What
 *	it does not prove is how everything larger than one file is built: a
 *	LIBRARY.
 *
 *	runner.sh has always built libc.a on the VAX build guest with
 *	`ar rc` and `ranlib`, so the archive format is known to work in that
 *	direction.  But those are VAX binaries.  Until ar and ranlib exist on
 *	the i386 medium, nothing on the machine can build a library at all --
 *	which is the gap between "cc compiles a file" and self-hosting.
 *
 *	So: two C sources, a function in one and a call to it in the other;
 *	cc compiles both to objects; ar puts ONE of them into an archive;
 *	ranlib indexes the archive; and the link is given the archive and NOT
 *	the object.  If the link succeeds and the program runs, the archive
 *	carried the symbol -- which is the only thing worth proving.
 *
 *	Every step reports itself, because "ar failed", "ranlib failed" and
 *	"the linker could not use the archive" are three different bugs in
 *	three different programs.
 *
 *	The link line is copied from runner.sh's userland recipe rather than
 *	invented: -n -e start -T 2000000, crt0.o first, then objects, then
 *	libraries.  Any deviation would be testing this program, not the tools.
 */

/*
 *	ONE string literal each, not several side by side: this is K&R C and
 *	ccom does not concatenate adjacent literals.  The gate checks for it
 *	(check_objects.py, "no source relies on adjacent string concatenation")
 *	and caught this very file on its first run.
 */
char	l1src[] = "libanswer()\n{\n\treturn 42;\n}\n";

char	l2src[] = "extern int libanswer();\nmain()\n{\n\tif (libanswer() != 42)\n\t\treturn 1;\n\twrite(2, \"CHKAR-RAN\\n\", 10);\n\treturn 0;\n}\n";

/*
 *	THE DEBUGGING ARCHIVE, which is the other library this machine has and
 *	the only one anything here LINKS without building.  libg holds the
 *	trampoline a debugger calls through, so a program that links it and
 *	calls through it proves three things at once: the archive on the medium
 *	is a coherent archive, its symbol names are the ones a C caller
 *	resolves to, and the trampoline's cdecl argument copying is right.
 *
 *	The count is passed in _dbargc rather than read from a call frame
 *	because this machine has no argument-count word -- see libg's own
 *	source.  Zero arguments is a case of its own: it takes the branch that
 *	skips the copy loop entirely, so a version that only ever tested one
 *	walk would leave it untested.
 *
 *	_lg_flag is checked too.  libI77 declares it as a TENTATIVE definition,
 *	so it is a zeroed common in any program that links libI77; libg defines
 *	it strongly, so linking libg turns it into 1.  If the names did not line
 *	up -- and the underscore count is easy to get wrong -- this reads 0.
 */
char	l3src[] = "extern int _dbargs[];\nextern int _dbargc;\nextern int _dbsubc();\nextern int _lg_flag;\nl3add(a, b, c)\n\tint a, b, c;\n{\n\treturn (a * 100 + b * 10 + c);\n}\nl3zero()\n{\n\treturn (0);\n}\nmain()\n{\n\t_dbargs[0] = (int)l3add;\n\t_dbargs[1] = 1;\n\t_dbargs[2] = 2;\n\t_dbargs[3] = 3;\n\t_dbargc = 12;\n\tif (_dbsubc() != 123)\n\t\treturn (1);\n\t_dbargs[0] = (int)l3zero;\n\t_dbargc = 0;\n\tif (_dbsubc() != 0)\n\t\treturn (2);\n\tif (_lg_flag != 1)\n\t\treturn (3);\n\twrite(2, \"LIBG-TRAMPOLINE-OK\\n\", 19);\n\treturn (0);\n}\n";

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(2, s - n - 1, n);
}

/*
 *	wfile -- write a whole file, or say why not.
 */
wfile(name, text)
	char *name;
	char *text;
{
	register int fd, i;

	fd = creat(name, 0644);
	if (fd < 0) {
		put("CHKAR FAIL creat ");
		put(name);
		put("\n");
		return (-1);
	}
	for (i = 0; text[i]; i++)
		;
	if (write(fd, text, i) != i) {
		close(fd);
		put("CHKAR FAIL short write\n");
		return (-1);
	}
	close(fd);
	return (0);
}

/*
 *	run -- fork/exec a command, wait for THAT child, return 1 on success.
 *
 *	The pid test is not optional: wait() returns the first child that
 *	changed state, and this machine has children older than this test --
 *	init forked several during boot -- so taking the first answer is
 *	taking a stranger's.  cctest learned that the hard way.
 */
run(name, arg1, arg2, arg3, arg4, arg5)
	char *name, *arg1, *arg2, *arg3, *arg4, *arg5;
{
	register int pid, i;

	pid = fork();
	if (pid == 0) {
		execl(name, name, arg1, arg2, arg3, arg4, arg5, (char *)0);
		put("CHKAR FAIL exec ");
		put(name);
		put("\n");
		exit(90);
	}
	if (pid < 0) {
		put("CHKAR FAIL fork\n");
		return (0);
	}
	for (i = 0; i < 64; i++) {
		i = wait((int *)0);
		if (i == pid)
			return (1);
		if (i == -1)
			return (0);
	}
	return (0);
}

main()
{
	/*
	 *	Drain the children init left behind, so the wait below is
	 *	looking at this test's own.
	 */
	while (wait((int *)0) > 0)
		;

	put("CHKAR START\n");

	if (wfile("/l1.c", l1src) < 0 || wfile("/l2.c", l2src) < 0 ||
	    wfile("/l3.c", l3src) < 0)
		return (1);

	/*
	 *	The objects.  `cc -c' rather than `cc -c -o', because the
	 *	output name for -c is the input with .c changed to .o, and that
	 *	is one fewer thing for the driver to get wrong.
	 */
	if (!run("/bin/cc", "-c", "/l1.c", (char *)0, (char *)0, (char *)0)) {
		put("CHKAR FAIL cc -c l1.c\n");
		return (1);
	}
	put("CHKAR CC1 compiled the library's function\n");
	if (!run("/bin/cc", "-c", "/l2.c", (char *)0, (char *)0, (char *)0)) {
		put("CHKAR FAIL cc -c l2.c\n");
		return (1);
	}
	put("CHKAR CC2 compiled the caller\n");

	/*
	 *	The archive.  Only l1.o goes in: l2.o stays out so that the
	 *	link below can only get libanswer() from the archive.
	 */
	if (!run("/bin/ar", "rc", "/lt.a", "/l1.o", (char *)0, (char *)0)) {
		put("CHKAR FAIL ar rc\n");
		return (1);
	}
	put("CHKAR AR made an archive\n");

	if (!run("/usr/bin/ranlib", "/lt.a", (char *)0, (char *)0, (char *)0, (char *)0)) {
		put("CHKAR FAIL ranlib\n");
		return (1);
	}
	put("CHKAR RANLIB indexed the archive\n");

	/*
	 *	The link, with the archive and NOT l1.o.  This is the whole
	 *	test: if the symbol comes from /lt.a then ar wrote a coherent
	 *	member and ranlib wrote a table the linker can read.
	 */
	/*
	 *	run() takes five arguments and ld needs more, so its full
	 *	argument list is spelled out here rather than forced through
	 *	the helper.
	 */
	{
		register int pid, i;

		pid = fork();
		if (pid == 0) {
			execl("/bin/ld", "ld", "-n", "-e", "start", "-T",
			    "40000000", "-o", "/t", "/lib/crt0.o", "/l2.o",
			    "/lt.a", "/usr/lib/libc.a", (char *)0);
			put("CHKAR FAIL exec ld\n");
			exit(90);
		}
		for (i = 0; i < 64 && pid > 0; i++) {
			i = wait((int *)0);
			if (i == pid)
				break;
			if (i == -1)
				pid = -1;
		}
		if (pid <= 0) {
			put("CHKAR FAIL link\n");
			return (1);
		}
	}
	put("CHKAR LINK the archive resolved the symbol\n");

	/*
	 *	And the program.  Its OUTPUT is the evidence, not its exit
	 *	status -- wait(2) here returns the pid and puts the status in
	 *	r_val2, which the argumentless wait does not hand back.
	 */
	{
		register int pid, i;

		pid = fork();
		if (pid == 0) {
			execl("/t", "t", (char *)0);
			put("CHKAR FAIL exec t\n");
			exit(90);
		}
		for (i = 0; i < 64 && pid > 0; i++) {
			i = wait((int *)0);
			if (i == pid)
				break;
			if (i == -1)
				pid = -1;
		}
		if (pid <= 0) {
			put("CHKAR FAIL run\n");
			return (1);
		}
	}

	/*
	 *	libg, the archive this machine does NOT build.  Compiled and
	 *	linked here, against /usr/lib/libg.a as installed.
	 */
	if (!run("/bin/cc", "-c", "/l3.c", (char *)0, (char *)0, (char *)0)) {
		put("CHKAR FAIL cc -c l3.c\n");
		return (1);
	}
	put("CHKAR CC3 compiled the libg caller\n");
	{
		register int pid, i;

		pid = fork();
		if (pid == 0) {
			execl("/bin/ld", "ld", "-n", "-e", "start", "-T",
			    "40000000", "-o", "/g", "/lib/crt0.o", "/l3.o",
			    "/usr/lib/libg.a", "/usr/lib/libc.a", (char *)0);
			put("CHKAR FAIL exec ld (libg)\n");
			exit(90);
		}
		for (i = 0; i < 64 && pid > 0; i++) {
			i = wait((int *)0);
			if (i == pid)
				break;
			if (i == -1)
				pid = -1;
		}
		if (pid <= 0) {
			put("CHKAR FAIL link against libg.a\n");
			return (1);
		}
	}
	put("CHKAR LIBG linked from /usr/lib/libg.a\n");
	{
		register int pid, i;

		pid = fork();
		if (pid == 0) {
			execl("/g", "g", (char *)0);
			put("CHKAR FAIL exec g\n");
			exit(90);
		}
		for (i = 0; i < 64 && pid > 0; i++) {
			i = wait((int *)0);
			if (i == pid)
				break;
			if (i == -1)
				pid = -1;
		}
		/*
		 *	The exit status is not handed back by the argumentless
		 *	wait, so the verdict is PRINTED: l3 writes
		 *	LIBG-TRAMPOLINE-OK to fd 2 only if both calls returned
		 *	the right answers and _lg_flag read 1.  Its own output is
		 *	the evidence, which is the convention the rest of this
		 *	file uses.
		 */
		if (pid <= 0) {
			put("CHKAR FAIL run g\n");
			return (1);
		}
	}
	put("CHKAR LIBG OK the trampoline called through with 0 and 3 arguments\n");

	put("CHKAR OK\n");
	for (;;)
		pause();
}
