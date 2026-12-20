/*
 * adbtest -- adb reads a core file, and reads it correctly.
 *
 *	adb is a debugger, and "it builds" says nothing about whether it
 *	reads.  The question this asks is the one the whole debugging spine
 *	was for: a program crashes, and afterwards somebody can find out what
 *	it was doing.
 *
 *	The proof is a VALUE THAT CROSSES.  This program sets a global to a
 *	number nobody would guess, crashes on purpose, and then adb is asked
 *	to print that global out of the core. If adb finds 5a5a1234 in the
 *	data segment, then it followed the core's layout, the a.out map and
 *	the symbol table to the right byte. If it prints anything else -- or
 *	0, which is what an unmapped read gives -- it did not.
 *
 *	Then the register block: adb's `$r' must print a pc inside the
 *	program's own text, because that is where the fault was.
 */
extern	int fork();
extern	int wait();
extern	int wait3();

#define	WNOHANG		1
extern	int exit();
extern	int open();
extern	int creat();
extern	int close();
extern	int write();
extern	int execl();
extern	int getpid();
extern	int chdir();

#define	MAGIC	0x5a5a1234

int	magic = MAGIC;
int	seen;

put(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	(void) write(1, s, n);
}

putx(v)
	int v;
{
	register int i;
	char b[9];

	for (i = 28; i >= 0; i -= 4)
		b[(28 - i) / 4] = "0123456789abcdef"[(v >> i) & 0xf];
	b[8] = '\n';
	(void) write(1, b, 9);
}

/*
 * crash2 / crash1 -- a chain of frames for $c to walk.
 *
 *	The fault must happen at a known place with a caller above it, so the
 *	backtrace has at least two frames: the faulting one and main's.
 */
crash2(v)
	int v;
{

	crash1(v);
	put("ADBTEST BUG-NO-CRASH\n");
}

crash1(v)
	int v;
{

	*(int *)0 = v;			/* SIGSEGV: the dump this is about */
	put("ADBTEST BUG-NO-CRASH\n");
}

int
main(argc, argv)
	int argc;
	char **argv;
{
	int pid, st, fd;

	argc = argc;
	argv = argv;
	put("ADBTEST START\n");

	(void) write(1, "ADBTEST MAGIC ", 14);
	putx(magic);

	/*
	 *	The core is written to the current directory, by name (`core'),
	 *	so the working directory decides where it lands.  adb is told to
	 *	look in /tmp, so the crash has to happen there.
	 */
	if (chdir("/tmp") < 0) {
		put("ADBTEST BUG-CHDIR\n");
		exit(1);
	}

	/*
	 *	Clear children left over from BEFORE this program ran.  The boot
	 *	self-test leaves init with a reaped-able child, so the first
	 *	wait() would take THAT one and report the wrong pid -- measured
	 *	here as BUG-WAIT, and it then made init exit, which the kernel
	 *	re-execs, so the whole test ran seven times before giving up.
	 */
	for (;;) {
		int d = 0;

		if (wait3(&d, WNOHANG, 0) <= 0)
			break;
	}

	/*
	 *	The child touches the global and dies.  The touch matters: it
	 *	makes the page resident in the child's own data segment, so the
	 *	core contains the value rather than a page the loader would
	 *	lazily refill from the file.
	 */
	pid = fork();
	if (pid < 0) {
		put("ADBTEST BUG-FORK\n");
		exit(1);
	}
	if (pid == 0) {
		seen = magic;
		/*
		 *	Die inside a call chain, not at the top of main.
		 *
		 *	$c (the backtrace) is one of the things this test asks
		 *	for, and a backtrace from a frame with no caller proves
		 *	nothing: the walk has to follow %ebp through at least
		 *	one return link to show it works.  crash2 and crash1
		 *	are non-inline because they recurse-free but call, so
		 *	each keeps a frame.
		 */
		crash2(seen);
		exit(2);		/* not reached */
	}
	st = 0;
	if (wait(&st) != pid) {
		put("ADBTEST BUG-WAIT\n");
		exit(1);
	}
	(void) write(1, "ADBTEST STATUS ", 15);
	putx(st);
	if ((st & 0x7f) != 11) {
		put("ADBTEST BUG-NOT-SIGSEGV\n");
		exit(1);
	}
	put("ADBTEST CORED\n");

	/*
	 *	adb, on the core the child just left, asked two questions:
	 *	the global's value, and the registers.
	 */
	/*
	 *	Three questions, and the first one is about the MAP.
	 *
	 *	The address is TYPED rather than named, and since the medium now
	 *	keeps symbols (only the installer's programs are stripped) that is
	 *	no longer forced -- but it is still the better test.  A typed
	 *	absolute address exercises chkmap() and the segment arithmetic
	 *	directly; a name goes through symbol lookup first, so a failure
	 *	could be in either.  The name is tested separately, below, where
	 *	the backtrace is asked for: with symbols present, $c prints real
	 *	function names, and that is checked.
	 *
	 *	IT IS TYPED ABSOLUTE -- `&magic', with no subtraction -- and that
	 *	is what makes this a test of adb's address map rather than of its
	 *	arithmetic.  ld adds USRTEXT to every symbol (ld.c:1014), and a
	 *	core's %eip, %ebp and %esp are all in USRTEXT..USRSTACK, so an
	 *	absolute address is the only kind a debugger is ever handed by
	 *	anything but a person.  adb's maps were zero-based, which is why
	 *	this test used to subtract USRTEXT by hand -- and why `$r' could
	 *	not disassemble at the saved pc and `$c' failed at the first
	 *	frame.
	 *
	 *	Then `$r' -- the saved registers, and printpc() disassembling at
	 *	the saved pc, which needs the text map to be right -- and `$c',
	 *	the backtrace, which needs the stack range to be right.
	 */
	/*
	 *	THREE FILES, ONE QUESTION EACH, and one adb run each.
	 *
	 *	The first version put marker lines in a single command file, and
	 *	adb answered "newline expected" -- a marker is not a command, and
	 *	adb parses every line as one.  Measured: `$r` printed its
	 *	registers and `$c` was never reached, because adb aborted the
	 *	session at the marker before it.  So the markers come from the
	 *	shell, between separate runs, and each run has exactly the one
	 *	command it is about.  Re-opening a core is free.
	 */
	{
		char cmd[32];
		register int i, n;
		int a;

		/* the value, at its ABSOLUTE address */
		a = (int)&magic;
		n = 0;
		cmd[n++] = '0'; cmd[n++] = 'x';
		for (i = 28; i >= 0; i -= 4)
			cmd[n++] = "0123456789abcdef"[(a >> i) & 0xf];
		cmd[n++] = '/'; cmd[n++] = 'x'; cmd[n++] = '\n';
		fd = creat("/tmp/adbc.v", 0644);
		if (fd >= 0) {
			(void) write(fd, cmd, n);
			(void) close(fd);
		}
	}
	{
		fd = creat("/tmp/adbc.r", 0644);
		if (fd >= 0) {
			(void) write(fd, "$r\n", 3);
			(void) close(fd);
		}
	}
	{
		fd = creat("/tmp/adbc.c", 0644);
		if (fd >= 0) {
			(void) write(fd, "$c\n", 3);
			(void) close(fd);
		}
	}
	/*
	 *	ONE literal, not five adjacent ones: K&R C has no adjacent
	 *	string literal concatenation, and the first version of this
	 *	line proved it by not compiling (the gate's host-side check
	 *	flagged it too).
	 *
	 *	/etc/init, not /tmp/adbtest: bootcheck plants this program as the
	 *	kernel's initial program, and adb needs the SYMBOL FILE to
	 *	build the a.out map -- with no file it warns `cannot open' and
	 *	every data address resolves to nothing.
	 */
	execl("/bin/sh", "sh", "-c",
	    "cd /tmp && echo ADBTEST-VALUE; /bin/adb /etc/init core < adbc.v; echo ADBTEST-REGS; /bin/adb /etc/init core < adbc.r; echo ADBTEST-BACK; /bin/adb /etc/init core < adbc.c; echo ADBTEST-DONE",
	    (char *)0);
	put("ADBTEST BUG-EXEC\n");
	exit(1);
}
