/*
 * gettyopen -- open the console the way getty(8) does, then exec a shell.
 *
 *	The evidence so far: /bin/sh as a login shell with init's environment
 *	is clean, and an environment built the way login builds one is clean
 *	too.  What is left is the one thing getty does that neither of those
 *	does -- the console's open sequence:
 *
 *	    while (open(ttyn, O_RDWR) != 0) { ... }   -- until it returns 0
 *	    vhangup();
 *	    (void) open(ttyn, O_RDWR);
 *	    close(0); dup(1); dup(0);
 *
 *	and then login execs the shell with those descriptors.  If the shell
 *	reads garbage from them, this reproduces it without getty or login in
 *	the way; if it does not, the fault is in login itself.
 *
 *	Every step reports, because "the shell got garbage" and "the shell got
 *	a bad descriptor" look identical from the outside.
 */

extern	int	write();
extern	int	open();
extern	int	close();
extern	int	dup();
extern	int	dup2();
extern	int	vhangup();
extern	int	isatty();
extern	int	execve();
extern	int	chdir();
extern	void	exit();

/*
 *	put -- write a string.
 *
 *	`write(1, s, n)' here is WRONG and produced the garbage that made me
 *	blame the console: the counting loop leaves s one past the NUL, so
 *	that call writes n bytes of whatever follows the string in rodata --
 *	which is why "/dev/console" appeared inside this program's own output
 *	and why "/dev/console\0GET" was the first thing it printed.
 *
 *	s - n - 1 is the start of the string.  Every other test on this
 *	machine, and every diag I wrote before this one, uses that form.
 */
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
	if (n < 0) {
		put("-");
		n = -n;
	}
	if (n == 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

main()
{
	static char *av[] = { "-", 0 };
	static char *envp[] = {
		"HOME=/root",
		"PATH=/bin:/usr/bin:/sbin:/usr/sbin",
		"TERM=dumb",
		0
	};
	int dfd, first, second;

	put("GETTYOPEN START\n");

	/*
	 *	GIVE GETTY ITS PRECONDITION: fd 0 FREE.
	 *
	 *	getty's new-style branch is
	 *
	 *	    while (open(ttyn, O_RDWR) != 0) { ... sleep(60) ... }
	 *
	 *	-- it only proceeds when the open lands on descriptor 0.  The
	 *	first version of this program called that with 0, 1 and 2
	 *	already on the console (the kernel's own check says /etc/init runs
	 *	with them), so open returned 3, the loop gave up, and the
	 *	transcript said BUG-NO-FD0.  That was my model being wrong, not
	 *	the kernel: the descriptors have to be given up first, and one
	 *	dup is kept so the transcript survives.
	 */
	dfd = dup(2);
	(void)close(0);
	(void)close(1);
	(void)close(2);

	first = open("/dev/console", 2 /* O_RDWR */);
	(void)vhangup();
	second = open("/dev/console", 2);
	(void)close(0);
	(void)dup(1);
	(void)dup(0);

	/* 2 back, so there is somewhere to write the report */
	if (dfd >= 0) {
		(void)dup2(dfd, 2);
		(void)close(dfd);
	}

	put("GETTYOPEN first ");
	putn(first);
	put(" second ");
	putn(second);
	put(" isatty ");
	putn(isatty(0));
	put("\n");
	put("GETTYOPEN RUNNING\n");
	/*
	 *	chdir to the home directory, as login(1) does before it execs
	 *	the shell -- without it sh looks for ".profile" in / and the
	 *	prompt is the bare "#", which would not tell this experiment
	 *	apart from a shell that never read one.
	 */
	(void)chdir("/root");
	(void)execve("/bin/sh", av, envp);
	put("GETTYOPEN EXEC-FAILED\n");
	exit(1);
}
