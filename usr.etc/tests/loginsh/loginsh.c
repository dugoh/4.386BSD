/*
 * loginsh -- start /bin/sh as a LOGIN shell, without getty or login.
 *
 *	A diagnostic, and it exists to split one question in two.  Booting
 *	real init and logging in as root produced, right after the motd,
 *
 *	    H<garbage>: is not an identifier
 *
 *	from sh -- a fatal error, so the shell exited and getty started
 *	again.  Two things differ between that session and the ones the gate
 *	already runs happily: the shell was given the LOGIN name "-sh", and
 *	it was given an environment built by login(1) rather than init's
 *	stand-in.
 *
 *	This program separates them.  It prints the environment it inherited
 *	(init's), then execs /bin/sh with argv[0] = "-sh" -- login's argv and
 *	init's environment.  If the garbage appears here, the fault is in
 *	sh's login-shell path or in the terminal; if the shell comes up
 *	clean, the fault was login's environment, and the next step is to
 *	look at setenv.
 */

extern	int	write();
extern	int	execve();
extern	int	chdir();
extern	void	exit();

char	**environ;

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
	char *d = "0123456789abcdef";

	put("0x");
	put("0123456789abcdef" + 0);
	{
		char b[9];
		register int i;

		for (i = 0; i < 8; i++)
			b[i] = d[(n >> (28 - 4 * i)) & 0xf];
		b[8] = 0;
		put(b);
	}
}

main()
{
	register int i;
	char *av[2];

	put("LOGINSH START\n");
	for (i = 0; environ && environ[i]; i++) {
		put("LOGINSH ENV ");
		putn(i);
		put(" ");
		put(environ[i]);
		put("\n");
	}
	put("LOGINSH ENVC ");
	putn(i);
	put("\n");
	put("LOGINSH RUNNING\n");

	/*
	 *	THE ONE THING THE FIRST VERSION DID NOT DO, and the reason it
	 *	is being done now.
	 *
	 *	This program ran /bin/sh as "-sh" with init's environment and
	 *	got a clean prompt -- which ruled out sh's login-shell path.
	 *	But it had no HOME, so sh never opened a profile; and login
	 *	does set HOME and does chdir to the home directory first, so a
	 *	login shell reads /root/.profile.  That is the one difference
	 *	left between a working prompt and the failing one, and a test
	 *	that does not exercise it cannot tell them apart.
	 *
	 *	So: chdir to /root, and hand sh exactly what login hands it.
	 */
	{
		static char *envp[] = {
			"HOME=/root",
			"SHELL=/bin/sh",
			"TERM=unknown",
			"USER=root",
			"PATH=:/usr/ucb:/bin:/usr/bin",
			0
		};

		put("LOGINSH CHDIR\n");
		if (chdir("/root") < 0)
			put("LOGINSH CHDIR-FAILED\n");
		av[0] = "-sh";
		av[1] = (char *)0;
		put("LOGINSH EXEC\n");
		(void)execve("/bin/sh", av, envp);
	}
	put("LOGINSH EXEC-FAIL\n");
	exit(1);
}
