/*
 * nmtest.c -- does nm(1) actually read a symbol table?
 *
 * nm is the read side of the debugger story: adb is built on the same
 * a.out symbol table, and `nm /vmunix' is the shortest way to prove the
 * reader works on a real file produced by this port's own linker.
 *
 * The kernel is the right target because it is the one file on the medium
 * that deliberately keeps its symbols (postcommit.sh strips the userland
 * and says so), so a reader that finds nothing there is broken rather than
 * looking at a stripped file.
 *
 * The test runs nm as a CHILD, with its output to a file, because nm is a
 * program and this is how a program is used.  Calling nlist(3) here instead
 * would test the C library and tell us nothing about the tool.
 */

extern	int fork();
extern	int wait();
extern	int open();
extern	int close();
extern	int read();
extern	int dup2();
extern	int execv();
extern	int unlink();
extern	int write();
extern	int exit();

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	int n;
{
	char	b[12];
	char	d[12];
	register int i, j;

	if (n < 0) {
		write(1, "-", 1);
		n = -n;
	}
	i = 0;
	do {
		b[i++] = '0' + n % 10;
		n /= 10;
	} while (n > 0);
	for (j = 0; j < i; j++)
		d[j] = b[i - 1 - j];
	write(1, d, i);
}

/*
 * has -- is `needle' present in the first `len' bytes at `p'?
 *
 * A substring search by hand: the point of the test is nm's output, and
 * pulling in a regexp engine to look for one string would be more code
 * that can be wrong than the thing under test.
 */
has(p, len, needle)
	char *p;
	int len;
	char *needle;
{
	register int i, j;

	for (i = 0; i + 1 < len; i++) {
		for (j = 0; needle[j]; j++)
			if (p[i + j] != needle[j])
				break;
		if (needle[j] == 0)
			return (1);
	}
	return (0);
}

main()
{
	int	pid, st, fd, n, lines, total;
	char	*av[3];

	(void) unlink("/tmp/nm.out");

	pid = fork();
	if (pid < 0) {
		put("NMTEST FORKFAIL\n");
		return (1);
	}
	if (pid == 0) {
		/*
		 * Redirect stdout and stderr to the file, then become nm.
		 * nm prints one line per symbol; anything on stderr would be
		 * a diagnostic and belongs in the same file where this test
		 * can see it.
		 */
		fd = open("/tmp/nm.out", 1|0100|01000, 0644);
		if (fd < 0)
			exit(2);
		(void) dup2(fd, 1);
		(void) dup2(fd, 2);
		if (fd > 2)
			(void) close(fd);

		av[0] = "nm";
		av[1] = "/vmunix";
		av[2] = (char *)0;
		execv("/bin/nm", av);
		exit(3);		/* exec failed */
	}

	/*
	 * Wait for THIS child; init can have a dead child behind it and a
	 * plain wait() would reap that one instead.  Bounded so a child that
	 * never reports says so rather than hanging the boot.
	 */
	{
		register int i, r;

		r = -1;
		for (i = 0; i < 20; i++) {
			r = wait(&st);
			if (r == pid || r < 0)
				break;
		}
		if (r != pid) {
			put("NMTEST WAITFAIL\n");
			return (4);
		}
	}
	put("NMTEST STATUS ");
	putn(st);
	put("\n");
	if (st != 0) {
		put("NMTEST BUG-NM-FAILED\n");
		return (5);
	}

	fd = open("/tmp/nm.out", 0);
	if (fd < 0) {
		put("NMTEST BUG-NO-OUTPUT\n");
		return (6);
	}
	lines = 0;
	total = 0;
	{
		char	buf[512];
		register int i;

		while ((n = read(fd, buf, sizeof (buf))) > 0) {
			for (i = 0; i < n; i++)
				if (buf[i] == '\n')
					lines++;
			total += n;
		}
	}
	put("NMTEST BYTES ");
	putn(total);
	put(" LINES ");
	putn(lines);
	put("\n");
	close(fd);

	/*
	 * The kernel has well over a thousand symbols.  A hundred is a
	 * floor low enough not to be brittle and high enough that one stray
	 * line -- an error message -- cannot pass for a symbol list.
	 */
	if (lines < 100) {
		put("NMTEST BUG-TOO-FEW-SYMBOLS\n");
		return (7);
	}

	/*
	 * And a NAME, not just a count.  `_main' is in every kernel, and
	 * reading it back proves the string table was indexed correctly
	 * rather than the counts merely being plausible.
	 *
	 * The WHOLE file is searched, not the first block: nm sorts by name
	 * by default, so _main is somewhere in the middle and a first-block
	 * test would fail on a working nm.
	 */
	fd = open("/tmp/nm.out", 0);
	if (fd < 0)
		return (8);
	total = 0;
	{
		char	buf[512];
		int	found;

		found = 0;
		while (!found && (n = read(fd, buf, sizeof (buf))) > 0)
			found = has(buf, n, "_main");
		close(fd);
		put("NMTEST FOUND-MAIN ");
		putn(found);
		put("\n");
		if (!found) {
			put("NMTEST BUG-NO-MAIN-SYMBOL\n");
			return (11);
		}
	}

	(void) unlink("/tmp/nm.out");
	put("NMTEST DONE\n");
	return (0);
}
