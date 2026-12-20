/*
 * shoncon.c -- 4.3BSD init's single() and nothing else: a shell on the
 * console.
 *
 * This is the goal, written as a program so it can be tested without the
 * rest of init.  It does what single() does, in the same order:
 *
 *	pid = fork();
 *	if (pid == 0) {
 *		signal(SIGTERM, SIG_DFL);
 *		signal(SIGHUP, SIG_DFL);
 *		signal(SIGALRM, SIG_DFL);
 *		signal(SIGTSTP, SIG_IGN);
 *		(void) open(ctty, O_RDWR);
 *		dup2(0, 1);
 *		dup2(0, 2);
 *		execl(shell, minus, (char *)0);
 *		perror(shell);
 *		exit(0);
 *	}
 *	while ((xpid = wait((int *)0)) != pid)
 *		if (xpid == -1 && errno == ECHILD)
 *			break;
 *
 * and then waits for it, as single() does.  It never returns, which is the
 * point: init in single-user mode sits at a prompt, and a program that
 * exited here would be testing something else.
 *
 * It is a separate program from initsing because the two want incompatible
 * things from the boot.  initsing checks the exec and shell paths and then
 * exits 42, which is what the kernel's own boot checks require of the
 * program they exec.  This one has to stay running, so its boot is gated on
 * the shell's output and not on an exit status.
 */

#include <signal.h>

extern	int	execve();	/* a login shell is argv[0] = "-" */

#define	O_RDWR	2

puts3(s)
	char *s;
{
	register char *p;
	register int n;

	for (p = s, n = 0; *p++; n++)
		;
	write(2, s, n);
}

main()
{
	register int pid;

	puts3("SHONCON-START\n");

	/*
	 * Reap anything the boot left behind before forking.  /etc/init runs in
	 * the process that performed the kernel's own boot checks, and those
	 * checks made children; a stale zombie would otherwise be what the
	 * first wait() below returned.  (That is not hypothetical: it is why
	 * an earlier version of this test reported a fork pid of 9 and a
	 * reaped pid of 7.)
	 */
	while (wait((int *)0) > 0)
		;

	pid = fork();
	if (pid == 0) {
		static char *av[] = { "-", 0 };
		signal(SIGTERM, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		signal(SIGALRM, SIG_DFL);
		signal(SIGTSTP, SIG_IGN);

		if (open("/dev/console", O_RDWR) < 0) {
			puts3("SHONCON-OPEN-FAILED\n");
			exit(1);
		}
		(void) dup2(0, 1);
		(void) dup2(0, 2);
		/*
		 * argv[0] = "-" is what single() passes: a login shell.  sh
		 * reads /etc/profile because of it, which is the behaviour
		 * that has to work for a real console login.
		 *
		 * AND IT GETS AN ENVIRONMENT, which the first version did not
		 * pass and which made this an unfair stand-in for single().
		 * init sets HOME, PATH and TERM for every child it starts
		 * (init.c's setinitenv), and a shell without them is not the
		 * machine a user logs into: measured here, tip(1) died at
		 * once with "page fault at pc 2009d29, address 0" doing
		 * strcpy(file, value(HOME)) -- the null-HOME fault init's own
		 * comment describes -- and the failure looked like a shell
		 * that could not run tip rather than an environment that was
		 * never set.
		 */
		{
			/*
			 * init's environment, as setinitenv() builds it.
			 * Written out here rather than read from init
			 * because this program is a stand-in for init, not a
			 * caller of it.
			 */
			/*
			 *	THE PATH IS 4.3BSD's, AND THIS HAD SYSTEM V's.
			 *
			 *	/bin:/usr/bin:/sbin:/usr/sbin is not a 4.3BSD
			 *	PATH.  A 4.3BSD machine has no /sbin and no
			 *	/usr/sbin, and it has /usr/ucb, which is where
			 *	compress, more, w, head, tail and xstr live.
			 *	environ.7 states the one login gives:
			 *
			 *		PATH is set to
			 *		``:/usr/ucb:/bin:/usr/bin'' initially by
			 *		login.
			 *
			 *	so that is what a stand-in for init passes.
			 *	The leading colon is the current directory,
			 *	spelled that way by 4.3BSD itself.
			 *
			 *	Measured cost of the wrong one: the gate's
			 *	console test typed `compress m2' and
			 *	`uncompress -c m2.Z' and got "not found" for
			 *	both, so the round-trip check failed on a
			 *	compress that was on the disk and unreachable.
			 */
			static char *envp[] = {
				"HOME=/root",
				"PATH=:/usr/ucb:/bin:/usr/bin",
				"TERM=dumb",
				0
			};

			(void)execve("/bin/sh", av, envp);
		}
		puts3("SHONCON-EXEC-FAILED\n");
		exit(1);
	}
	if (pid < 0) {
		puts3("SHONCON-FORK-FAILED\n");
		exit(1);
	}
	puts3("SHONCON-SHELL\n");

	/*
	 * single()'s loop, and then keep waiting.  A shell that exits comes
	 * back to the top of single()'s do-while in real init; here the
	 * machine simply stops being useful, and the harness quits it.
	 */
	for (;;)
		if (wait((int *)0) == pid)
			break;
	for (;;)
		pause();
}
