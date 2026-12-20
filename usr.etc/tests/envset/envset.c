/*
 * envset -- do what login(1) does to the environment, and print the result.
 *
 *	Booting real init and logging in as root reaches the shell and then
 *	dies on
 *
 *	    H<garbage>: is not an identifier
 *
 *	Booting /bin/sh with login's ARGV ("-sh") but init's environment is
 *	clean, so the fault is in the environment login builds.  This program
 *	builds one the same way -- environ = empty, then setenv for each name
 *	login sets -- and prints what came out, before any shell sees it.
 *
 *	It also runs sh on it, so the difference between "the strings are
 *	wrong" and "sh cannot read them" is visible in one boot.
 */

extern	char	**environ;

/*
 *	The environment execle is given.  File scope because run() builds the
 *	call: an automatic cannot be shared across functions without being
 *	handed to every one of them.
 */
static	char	*givenenv[3];
extern	int	write();
extern	int	setenv();
extern	int	strlen();
extern	int	fork();
extern	int	wait();
extern	int	execl();
extern	int	execlp();
extern	int	execvp();
extern	int	execle();
extern	int	errno;
extern	char	*getenv();
extern	void	exit();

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
	char b[24];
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

puth(n)
	int n;
{
	char b[9];
	register int i;

	for (i = 0; i < 8; i++)
		b[i] = "0123456789abcdef"[(n >> (28 - 4 * i)) & 0xf];
	b[8] = 0;
	put(b);
}

/*
 * dump -- every environment entry, and its length, so a string that ends
 * early or runs on is visible rather than merely suspected.
 */
dump(tag)
	char *tag;
{
	register int i;

	for (i = 0; environ[i]; i++) {
		put(tag);
		put(" ");
		putn(i);
		put(" [");
		put(environ[i]);
		put("] len ");
		putn(strlen(environ[i]));
		put("\n");
	}
	put(tag);
	put(" COUNT ");
	putn(i);
	put("\n");
}

/*
 *	run -- exec a shell two different ways and let it report what it saw.
 *
 *	how == "execl" calls execl(), which reaches execve directly.  how ==
 *	"execlp" calls execlp(), which searches PATH and reaches execve
 *	through execvp and execv -- and that is what login(1) does, so it is
 *	the path under test.
 *
 *	sh is the witness rather than this program, because sh is what
 *	failed: it imports every entry with setname() and complains
 *	"is not an identifier" about one that is not a name.  A corrupted
 *	environment therefore prints its own wrong bytes, in the words a
 *	user saw.
 */
run(how, file, cmd)
	char *how, *file, *cmd;
{
	int pid, st;
	static char *av[] = { "sh", "-c", "x", 0 };

	av[2] = cmd;
	dump("ENVSET BEFORE-EXEC");
	put("ENVSET RUN ");
	put(how);
	put(" -> ");
	put(file);
	put("\n");

	pid = fork();
	if (pid == 0) {
		/*
		 *	how is the name of the constructor being tested, and
		 *	the distinguishing letter is the 'p' of execlp or the
		 *	'v' of execvp; execl has neither.
		 *
		 *	The first version tested how[3], where "execl" and
		 *	"execlp" are both 'c', so both runs took the execl
		 *	branch and the PATH search was never exercised.
		 */
		if (how[4] == 'v')
			execvp(file, av);
		else if (how[5] == 'p')
			execlp(file, "sh", "-c", cmd, (char *)0);
		else if (how[5] == 'e')
			execle(file, "sh", "-c", cmd, (char *)0, givenenv);
		else
			execl(file, "sh", "-c", cmd, (char *)0);
		/*
		 *	Say WHY.  A bare "failed" is the lesson envset exists to
		 *	teach: the diagnosis has to print the wrong value, not a
		 *	verdict.
		 */
		put("ENVSET EXEC-FAILED ");
		put(how);
		put(" errno ");
		putn(errno);
		put(" PATH [");
		put(getenv("PATH") ? getenv("PATH") : "(null)");
		put("]\n");
		exit(1);
	}
	st = 0;
	(void)wait(&st);
	put("ENVSET STATUS ");
	put(how);
	put(" ");
	putn(st);
	put("\n");
}

main()
{
	static char *empty[1];
	int pid, st;

	put("ENVSET START\n");

	/* login: destroy environment unless the user asked to keep it */
	environ = empty;
	dump("ENVSET BEFORE");

	/* login's setenv calls, in login's order */
	setenv("HOME", "/root", 1);
	dump("ENVSET AFTER-HOME");
	setenv("SHELL", "/bin/sh", 1);
	dump("ENVSET AFTER-SHELL");
	setenv("TERM", "unknown", 0);
	dump("ENVSET AFTER-TERM");
	setenv("USER", "root", 1);
	dump("ENVSET AFTER-USER");
	setenv("PATH", ":/usr/ucb:/bin:/usr/bin", 0);
	dump("ENVSET FINAL");

	/*
	 *	And what sh makes of it, through BOTH ways login could reach it.
	 *
	 *	login(1) does not call execve itself: it calls
	 *	execlp(pwd->pw_shell, minusnam, 0), which searches PATH and
	 *	reaches execve through execvp and execv.  execl() reaches execve
	 *	directly.  The difference matters, because the login failure this
	 *	program exists to explain was a corrupted environment and one of
	 *	these two paths is the only thing between a correct array and
	 *	the shell that rejected it.
	 *
	 *	sh is the witness rather than this program, because sh is what
	 *	failed: it imports every entry with setname() and complains
	 *	"is not an identifier" about one that is not a name.  So the
	 *	failure prints the wrong bytes by itself, in the words a user
	 *	saw.
	 */
	put("ENVSET ADDR execl ");
	putn((int)execl);
	put(" execlp ");
	putn((int)execlp);
	put(" execvp ");
	putn((int)execvp);
	put("\n");
	run("execl", "/bin/sh", "echo SH-EXECL-HOME $HOME");
	run("execlp", "sh", "echo SH-EXECLP-HOME $HOME");
	run("execvp", "sh", "echo SH-EXECVP-HOME $HOME");
	/*
	 *	execle names the environment itself, so this is the only case
	 *	where the child's environment is NOT the one login built --
	 *	which is exactly what makes it a test of execle rather than of
	 *	setenv.  getty(8) uses it to hand login(-p) its environment:
	 *
	 *	    execle(LO, "login", "-p", name, (char *) 0, env);
	 *
	 *	so if execle passes the wrong word the child sees an environment
	 *	that was never written, and the marker does not appear.
	 */
	givenenv[0] = "MARKER=execle";
	givenenv[1] = "HOME=/nowhere-at-all";
	givenenv[2] = (char *)0;
	run("execle", "/bin/sh", "echo SH-EXECLE-MARKER $MARKER");

	put("ENVSET DONE\n");
	exit(0);
}
