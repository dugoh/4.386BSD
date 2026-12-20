/*
 * chkmake -- does 4.3BSD's make RUN, and does it build what a Makefile says?
 *
 *	make is built, linked and installed by the gate; this is the only thing
 *	that proves the binary executes.  It writes a Makefile in the classic
 *	form (target, then a TAB-indented command), runs make on it, and
 *	requires the rule's own output back.
 *
 *	The Makefile is written with an explicit '\t' rather than spaces
 *	because make requires a real tab and reports "missing separator"
 *	otherwise -- the most common way a hand-made Makefile fails.
 *
 *	Two claims, and the second is the one make exists for.
 *
 *	FIRST: a one-line rule runs.  That is the whole of what the earlier
 *	version proved, and it is worth keeping as the small case.
 *
 *	SECOND: a three-file project with a shared header builds, and then
 *	REBUILDS WHEN THE HEADER CHANGES.  That is make's actual job -- a
 *	shell script could run the commands, but only make decides which
 *	commands are stale.  A test that only builds proves the first half.
 *
 *	So the project is compiled and run for 42, the header is rewritten to
 *	change the constant, make is run again without touching any .c file,
 *	and the program must now print 66.  If make does not notice, the old
 *	binary still runs and prints 42; if the compiler is broken, nothing
 *	builds at all.  Both are named separately.
 *
 *	This also exercises cc, as, ld, libc and the header tree together on
 *	the target, which is what "the target builds its own code" means.
 */

#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>

extern	int	system();
extern	void	exit();
extern	int	unlink();
extern	char	*sbrk();
extern	int	brk();

#define	MK	"/tmp/mk/Makefile"
#define	OUT	"/tmp/mk/out"

/*
 *	The three-file project.  A header shared by two sources is what makes
 *	make's dependency tracking observable: change the header alone and
 *	both objects are stale, which no shell script would notice.
 */
#define	MKDIR	"/tmp/mk"
#define	MKHDR	"/tmp/mk/greet.h"
#define	MKGREET	"/tmp/mk/greet.c"
#define	MKMAIN	"/tmp/mk/main.c"
#define	MKMK	"/tmp/mk/Makefile"
#define	MKPROG	"/tmp/mk/prog"
#define	MKOUT	"/tmp/mk/prog.out"

extern	int	chdir();
extern	int	stat();
extern	unsigned	sleep();

int	bad;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	long n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

chk(what, cond)
	char *what;
	int cond;
{
	if (!cond) {
		put("CHKMAKE WRONG ");
		put(what);
		put("\n");
		bad++;
	}
}

run(label, cmd)
	char *label;
	char *cmd;
{
	register FILE *f;
	char buf[256];
	int rc;

	rc = system(cmd);
	put("CHKMAKE ");
	put(label);
	put((rc == 0) ? " ok\n" : " FAILED\n");
	f = fopen(OUT, "r");
	if (f != NULL) {
		while (fgets(buf, sizeof(buf), f) != NULL) {
			put("CHKMAKE   | ");
			put(buf);
		}
		fclose(f);
	}
	return (rc);
}

/*
 *	Print a file's modification time, so a make that "did nothing" can be
 *	told apart from a make that did the wrong thing.
 */
putstamp(label, path)
	char *label;
	char *path;
{
	struct stat st;

	if (stat(path, &st) < 0) {
		put("CHKMAKE STAMP ");
		put(label);
		put(" absent\n");
		return;
	}
	put("CHKMAKE STAMP ");
	put(label);
	put(" ");
	putn((long)st.st_mtime);
	put("\n");
}

/*
 *	Does `file` contain `want` anywhere?  A plain substring search: the
 *	program's output is one short line and there is nothing to be clever
 *	about.
 */
contains(file, want)
	char *file;
	char *want;
{
	register FILE *f;
	char buf[256];
	register char *p, *q;

	f = fopen(file, "r");
	if (f == NULL)
		return (0);
	while (fgets(buf, sizeof(buf), f) != NULL)
		for (p = buf; *p; p++) {
			q = want;
			while (*q && p[q - want] == *q)
				q++;
			if (*q == 0) {
				fclose(f);
				return (1);
			}
		}
	fclose(f);
	return (0);
}

/*
 *	Write the shared header, with the constant the two .c files use.
 *	Rewriting this file is how the rebuild gets triggered, so the value
 *	is a parameter rather than a literal.
 */
projheader(val)
	int val;
{
	register FILE *f;

	f = fopen(MKHDR, "w");
	if (f == NULL)
		return (0);
	fprintf(f, "#define GREET_VAL %d\n", val);
	fprintf(f, "int greet();\n");
	fclose(f);
	return (1);
}

/*
 *	The two sources and the Makefile.  Written with one fprintf per line
 *	rather than assembled into a single string: a rule's command begins
 *	with a TAB, and a .c file contains a "\n" that has to reach the file
 *	instead of ending up in this one's literal.
 *
 *	The TAB is not decoration.  make reports "missing separator" for any
 *	other indentation, and that is the commonest way a hand-written
 *	Makefile fails.
 *
 *	cc is named by its absolute path because make runs each command
 *	through sh: this test is about the compiler, not about PATH.
 */
projfiles()
{
	register FILE *f;

	f = fopen(MKGREET, "w");
	if (f == NULL)
		return (0);
	fprintf(f, "#include \"greet.h\"\n");
	fprintf(f, "int greet() { return GREET_VAL * 2; }\n");
	fclose(f);

	f = fopen(MKMAIN, "w");
	if (f == NULL)
		return (0);
	fprintf(f, "#include <stdio.h>\n");
	fprintf(f, "#include \"greet.h\"\n");
	fprintf(f, "main() { printf(\"MKPROJ %%d\\n\", greet()); return 0; }\n");
	fclose(f);

	f = fopen(MKMK, "w");
	if (f == NULL)
		return (0);
	fprintf(f, "all: prog\n\n");
	fprintf(f, "prog: main.o greet.o\n");
	fprintf(f, "\t/bin/cc -o prog main.o greet.o\n\n");
	fprintf(f, "main.o: main.c greet.h\n");
	fprintf(f, "\t/bin/cc -c main.c\n\n");
	fprintf(f, "greet.o: greet.c greet.h\n");
	fprintf(f, "\t/bin/cc -c greet.c\n");
	fclose(f);
	return (1);
}

/*
 *	Build the project and run it, expecting `want` in its output.  Returns
 *	1 on success.  Every failure is reported with its own name, because
 *	"the project did not build" covers make, cc, as, ld, the header tree
 *	and the linking of two objects, and they are different bugs.
 */
projbuild(tag, want)
	char *tag;
	char *want;
{
	char cmd[256];
	int rc;

	(void)unlink(MKPROG);
	(void)unlink(MKOUT);
	(void)sprintf(cmd,
	    "cd %s; make -f Makefile all > %s 2>&1", MKDIR, OUT);
	rc = system(cmd);
	if (rc != 0) {
		put("CHKMAKE PROJECT ");
		put(tag);
		put(" make failed\n");
		return (0);
	}
	(void)sprintf(cmd, "cd %s; ./prog > %s 2>&1", MKDIR, MKOUT);
	rc = system(cmd);
	if (rc != 0) {
		put("CHKMAKE PROJECT ");
		put(tag);
		put(" prog did not run\n");
		return (0);
	}
	if (!contains(MKOUT, want)) {
		put("CHKMAKE PROJECT ");
		put(tag);
		put(" wrong answer\n");
		return (0);
	}
	put("CHKMAKE PROJECT ");
	put(tag);
	put(" ok\n");
	return (1);
}

main()
{
	register FILE *f;
	char buf[256];
	char cmd[256];
	char *p0, *p1;
	int seen, rc;

	put("CHKMAKE START\n");

	/*
	 *	First: does the break move in THIS process?  It is the same
	 *	libc and the same kernel that echo is using, so a sbrk() that
	 *	reports success while brk() refuses would show here too -- and
	 *	if it does not, the defect is specific to the chain make runs
	 *	in, not to brk generally.
	 */
	p0 = sbrk(0);
	p1 = sbrk(8192);
	put("CHKMAKE sbrk0 ");
	putn((long)p0);
	put(" sbrk8192 ");
	putn((long)p1);
	put(" now ");
	putn((long)sbrk(0));
	put("\n");
	/*
	 *	Exactly the increment: sbrk() returns the OLD break, so asking
	 *	again must report the old break plus what was taken.  A ">= 0"
	 *	form would pass on a sbrk that returned its argument.
	 */
	chk("sbrk(8192) advanced the break by 8192",
	    (long)sbrk(0) == (long)p1 + 8192);

	(void)system("mkdir /tmp/mk > /dev/null 2>&1");
	(void)unlink(MK);
	(void)unlink(OUT);

	f = fopen(MK, "w");
	if (f == NULL) {
		put("CHKMAKE WRONG cannot write the Makefile\n");
		put("CHKMAKE BAD 1\n");
		put("CHKMAKE DONE\n");
		exit(1);
	}
	fprintf(f, "all:\n\techo MAKE-RAN-THE-RULE\n");
	fclose(f);

	(void)sprintf(cmd, "/bin/make -f %s all > %s 2>&1", MK, OUT);
	rc = run("make all", cmd);
	chk("make exited cleanly", rc == 0);

	seen = 0;
	f = fopen(OUT, "r");
	if (f != NULL) {
		while (fgets(buf, sizeof(buf), f) != NULL) {
			register char *p, *q;

			p = buf;
			q = "MAKE-RAN-THE-RULE";
			while (*q && *p == *q) {
				p++;
				q++;
			}
			if (*q == 0)
				seen = 1;
		}
		fclose(f);
	}
	chk("the rule's command ran", seen);

	/*
	 *	SECOND: a three-file project with a shared header, then the same
	 *	project rebuilt after only the header changed.
	 *
	 *	The first build proves cc, as, ld, libc and /usr/include work
	 *	together on two objects and a header.  The second is the one that
	 *	is actually about make: no .c file is touched, so a correct make
	 *	recompiles both objects because greet.h is one of their
	 *	prerequisites, and the program's answer changes from 42 to 66.
	 *
	 *	If make ignores the header, prog is untouched, still prints 42,
	 *	and the "wrong answer" branch fires.  That is the failure this
	 *	test exists for, and it is invisible to a build-only test.
	 */
	if (projheader(21) && projfiles()) {
		chk("make builds a three-file project", projbuild("built", "MKPROJ 42"));
		/*
		 *	Rewrite ONLY the header.  Nothing else is touched, so a
		 *	rebuild can only be driven by the header's timestamp.
		 */
		/*
		 *	Report the timestamps, then WAIT.
		 *
		 *	make compares mtimes and 4.3BSD stores them in WHOLE
		 *	SECONDS.  The first version of this test wrote the
		 *	project, built it, and rewrote the header all inside one
		 *	second -- so greet.h and main.o came out with the SAME
		 *	mtime, make correctly decided main.o was up to date, and
		 *	the test reported "wrong answer" against a make that had
		 *	done exactly right.
		 *
		 *	That is a property of the file system, not of make, and
		 *	it is not something a build system can be fixed to
		 *	ignore.  So the test waits two seconds -- the smallest
		 *	wait that is unambiguous given where a second boundary
		 *	could fall -- and the stamps are printed so the reason
		 *	survives in the transcript.
		 */
		putstamp("greet.h before", MKHDR);
		putstamp("main.o  before", "/tmp/mk/main.o");
		sleep(2);
		if (projheader(33)) {
			putstamp("greet.h after ", MKHDR);
			chk("make rebuilds when the header changes",
			    projbuild("rebuilt", "MKPROJ 66"));
		} else {
			chk("the header could be rewritten", 0);
		}
	} else {
		chk("the project's sources could be written", 0);
	}

	if (bad) {
		put("CHKMAKE BAD ");
		putn(bad);
		put("\n");
	} else
		put("CHKMAKE OK\n");
	put("CHKMAKE DONE\n");
	exit(0);
}
