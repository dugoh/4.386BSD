/*
 * initsing.c -- do exactly what 4.3BSD init's single() child does, and say
 * where it stops.
 *
 * The goal is a shell on the console started by init.  init gets there
 * through single(), whose child does four things and no more:
 *
 *	signal(SIGTERM/SIGHUP/SIGALRM, SIG_DFL); signal(SIGTSTP, SIG_IGN);
 *	fd = open("/dev/console", O_RDWR);
 *	dup2(0, 1); dup2(0, 2);
 *	execl("/bin/sh", "-", (char *)0);
 *
 * and whose parent then does `while ((xpid = wait(...)) != pid)'.
 *
 * Every one of those can fail quietly, and the result looks the same from
 * outside: no prompt.  So each step reports its own outcome, and the two
 * numbers that matter -- what fork() returned and what wait() returned --
 * are printed in decimal rather than left to be inferred from a marker.
 *
 * This was written because wait() came back -1 with the child still alive:
 * the parent said so, and the child's output appeared after the parent had
 * already given up.
 */

#include <signal.h>
#include <sgtty.h>
/*
 * 4.3BSD declares errno in the program, not in <errno.h>: that header is
 * the codes and nothing else (upstream's is the same).  init does this too.
 */
extern int errno;
#include <sys/ioctl.h>
#include <sys/wait.h>

#define	O_RDWR	2

/*
 * putn -- write a signed decimal number, one digit at a time.
 *
 * printf() would do and would drag in the whole of stdio; this is a boot
 * diagnostic and the point is to see the number.
 */
putn(n)
	int n;
{
	char	b[16];
	register int i;
	register unsigned u;

	i = 0;
	u = n;
	if (n < 0) {
		u = -n;
		b[i++] = '-';
	}
	{
		char d[12];
		register int j;

		j = 0;
		do {
			d[j++] = '0' + (u % 10);
			u /= 10;
		} while (u);
		while (j > 0)
			b[i++] = d[--j];
	}
	b[i++] = '\n';
	write(2, b, i);
}

puts2(s)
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
	register int fd, pid, r;

	puts2("INITSING-START\n");

	/*
	 * Drain first.  /etc/init is exec'd into the process that ran the
	 * kernel's boot checks, and those forks leave zombies behind.  A
	 * bare wait() would reap one of those and not the child we are about
	 * to make -- which is exactly what happened, and looked like a fork
	 * bug: fork returned 9, the first wait returned 7.
	 */
	while (wait((int *)0) > 0)
		;

	/*
	 * Test 1, before any shell: a program that only writes.
	 *
	 * This has to come first.  Until it does, "the shell produced no
	 * output" and "no child of /etc/init can write to the console" look
	 * identical from outside -- and the second is a much smaller thing
	 * to rule out.  /bin/echo does nothing but write(2), so EXECOK
	 * coming back clears fork, the fd inherited through dup2, exec, and
	 * the console's write path in one step.
	 */
	pid = fork();
	if (pid == 0) {
		fd = open("/dev/console", O_RDWR);
		if (fd < 0)
			exit(1);
		(void) dup2(0, 1);
		(void) dup2(0, 2);
		execl("/bin/echo", "echo", "EXECOK", (char *)0);
		puts2("ECHO-EXEC-FAILED\n");
		exit(2);
	}
	if (pid < 0) {
		puts2("FORK1-FAILED\n");
		return (3);
	}
	do {
		r = wait((int *)0);
	} while (r != pid && r > 0);
	puts2("ECHO-DONE\n");

	/*
	 * The shell, not interactive, with a command on the command line.
	 *
	 * This is the test that decides where the fault is.  sh -c runs
	 * main() -> options() -> exfile() -> the command, and skips only
	 * the prompt-and-read loop.  If SHELLWORKS appears, the shell's
	 * guts -- expansion, builtins, fork, exec -- are sound and the
	 * problem is in the interactive path.  If it does not, the shell is
	 * broken before it ever looks at the terminal, and the console was
	 * never the question.
	 */
	pid = fork();
	if (pid == 0) {
		fd = open("/dev/console", O_RDWR);
		if (fd < 0)
			exit(1);
		(void) dup2(0, 1);
		(void) dup2(0, 2);
		execl("/bin/sh", "sh", "-c", "echo SHELLWORKS", (char *)0);
		puts2("SHC-EXEC-FAILED\n");
		exit(2);
	}
	if (pid > 0) {
		do {
			r = wait((int *)0);
		} while (r != pid && r > 0);
		puts2("SHC-DONE\n");
	}

	/*
	 * Does the shell see a terminal?  sh decides whether to prompt by
	 * gtty()ing its input and output, so a failing gtty is the difference
	 * between "# " and silence.  Printed as the raw return value and the
	 * flags word, which is what sh branches on.
	 */
	{
		struct sgttyb sg;
		register int g0, g1;

		errno = 0;
		g0 = gtty(0, &sg);
		puts2("gtty0=");
		putn(g0);
		puts2("err0=");
		putn(errno);
		/*
		 * The same question in the fd context sh has: the console
		 * opened O_RDWR and dup2'd onto 0, 1 and 2.  A probe in the
		 * parent answers about the parent's inherited descriptors,
		 * which are not the ones the shell sees -- the first version
		 * of this printed EBADF and said nothing about sh.
		 */
		if (fork() == 0) {
			if (open("/dev/console", O_RDWR) < 0)
				exit(1);
			(void) dup2(0, 1);
			(void) dup2(0, 2);
			errno = 0;
			g0 = gtty(0, &sg);
			puts2("child-gtty0=");
			putn(g0);
			puts2("child-err=");
			putn(errno);
			puts2("child-flags=");
			putn(sg.sg_flags);
			/*
			 * The exact sequence sh's exfile() runs before it
			 * decides to prompt: output starts at 2, and
			 * Ldup(dup(2), OTIO) moves it to 11.  The gtty that
			 * sets flags&prompt is then gtty(output), i.e. fd 11
			 * -- not fd 1.  So the question is whether fd 11 is a
			 * terminal, and this is that question and no other.
			 */
			{
				int out, d;

				out = 2;
				d = dup(out);
				puts2("dup2=");
				putn(d);
				if (d >= 0 && dup2(d, 11) >= 0)
					out = 11;
				puts2("out=");
				putn(out);
				errno = 0;
				g0 = gtty(out, &sg);
				puts2("gtty-out=");
				putn(g0);
				puts2("err-out=");
				putn(errno);
			}
			exit(0);
		}
		while (wait((int *)0) > 0)
			;
		puts2("tiocgetp=");
		putn(TIOCGETP);
		errno = 0;
		g0 = ioctl(2, TIOCGETP, &sg);
		puts2("ioctl2=");
		putn(g0);
		puts2("err2=");
		putn(errno);
		puts2("flags0=");
		putn(sg.sg_flags);
		g1 = gtty(1, &sg);
		puts2("gtty1=");
		putn(g1);
		puts2("isatty0=");
		putn(isatty(0));
	}

	puts2("INITSING-DONE\n");
	return (42);
}
