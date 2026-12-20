/*
 * fcvsinit -- stage the Fortran conformance corpus and run the suite as /etc/init.
 *
 *	F7 asks whether the compiler implements FORTRAN 77, and the only honest
 *	answer comes from the corpus written to test exactly that.  This program
 *	does the two things the boot needs before the suite can run at all, then
 *	hands the console to /bin/sh.
 *
 *	WHY THE COPY IS HERE AND NOT IN THE SHELL.  It was in the shell, and it
 *	failed: `cp /fcvs/*.f .' left /tmp empty, and every program then
 *	compiled with "Cannot read file fm001.f".  The count printed beside it
 *	was blank rather than zero, because it was
 *
 *		ls *.f | wc -l | tr -d ' '
 *
 *	and neither wc nor tr is on this medium -- so the one line that should
 *	have said "0 files" said nothing at all, and the failure read as a
 *	compiler fault.  Copying in C needs no external program, and the count
 *	is a number this file computed rather than one it hoped for.
 *
 *	WHY NOT BOOT THE SCRIPT ITSELF.  A `#!` script as /etc/init would work, and
 *	would make this file unnecessary -- but it would also make the first
 *	thing tested on this port whether the kernel's exec handles `#!', and a
 *	failure there would look like an FCVS failure.  One variable at a time:
 *	shinit has proved a program can exec /bin/sh and be replaced by it.
 *
 *	THE MARKERS.  FCVS-START before the exec, and the script prints
 *	FCVS-END, which the gate keys on.  Without the pair a stage that died
 *	in the middle would be indistinguishable from one still working.
 *
 *	Nothing is summarised.  Each program's console output IS the report,
 *	and it goes home on the tape to be diffed against tests.exp by
 *	tools/fcvs.py.
 */

char	*shargv[] = { "/bin/sh", "/fcvs/run", 0 };

static char buf[8192];		/* block for copying a source file */
static char name[64];		/* the file name, without a directory */
static char path[80];		/* /fcvs/<name> -- a SEPARATE buffer */

say(s)
	char *s;
{
	int n;

	for (n = 0; s[n]; n++)
		;
	(void)write(1, s, n);
}

sayint(v)
	int v;
{
	char d[16];
	int i, j, t;

	if (v < 0) {
		say("-");
		v = -v;
	}
	i = 0;
	do {
		d[i++] = '0' + (v % 10);
		v /= 10;
	} while (v > 0);
	for (j = 0; j < i / 2; j++) {
		t = d[j];
		d[j] = d[i - 1 - j];
		d[i - 1 - j] = t;
	}
	(void)write(1, d, i);
}

/*
 * copyone -- /fcvs/<nm> to ./<nm>.  Returns 1 on success, 0 if absent.
 *
 *	An absent file is not an error: the corpus has gaps in its numbering
 *	(there is no fm027), so the sweep asks for names that do not exist by
 *	design.  A file that EXISTS and cannot be copied is the error, and it
 *	says so with the name.
 */
copyone(nm)
	char *nm;
{
	int fi, fo, n;

	/*
	 *	path[] is its own buffer, not name[].  The first version built
	 *	"/fcvs/%s" INTO name -- and the caller passes nm pointing into
	 *	name, so sprintf was overwriting the string it was reading.
	 *	Every open then failed and the stage reported "0 of 64" on a
	 *	medium that had all 64.  An output buffer that aliases an
	 *	input is not a subtlety; it is a bug, and it cost a boot.
	 */
	(void)sprintf(path, "/fcvs/%s", nm);
	if ((fi = open(path, 0)) < 0)
		return (0);			/* not in the corpus */
	if ((fo = creat(nm, 0644)) < 0) {
		close(fi);
		say("FCVS-COPY-FAIL ");
		say(nm);
		say("\n");
		return (0);
	}
	while ((n = read(fi, buf, sizeof buf)) > 0)
		if (write(fo, buf, n) != n)
			break;
	close(fi);
	close(fo);
	return (1);
}

/*
 * stage -- copy every f[mds]NNN.f the corpus has.
 *
 *	The three families are the release's own grouping: fm are main
 *	programs, fs their subroutines, fd their data files.  The sweep goes by
 *	number rather than by reading a directory, because reading a directory
 *	needs a header this file does not have and copying by name needs none.
 */
stage()
{
	int fam, i, got;
	char c;

	got = 0;
	for (fam = 0; fam < 3; fam++) {
		c = "msd"[fam];
		for (i = 1; i <= 99; i++) {
			(void)sprintf(name, "f%c%03d.f", c, i);
			got += copyone(name);
		}
	}
	return (got);
}

main()
{
	int n;

	say("FCVS-START\n");
	if (chdir("/tmp") < 0) {
		say("FCVS-NO-TMPDIR\n");
		say("FCVS-END\n");
		return (1);
	}
	n = stage();
	say("FCVS-STAGED ");
	sayint(n);
	say(" of 64\n");
	if (n != 64) {
		/*
		 *	Stop, and say why.  A partial corpus would run 51
		 *	programs that mostly fail to compile, and the report
		 *	would read as a compiler that cannot compile -- a much
		 *	worse lie than a stage that names its own shortfall.
		 */
		say("FCVS-INCOMPLETE\n");
		say("FCVS-END\n");
		return (1);
	}
	execv("/bin/sh", shargv);
	say("FCVS-EXEC-FAILED\n");
	say("FCVS-END\n");
	return (1);
}
