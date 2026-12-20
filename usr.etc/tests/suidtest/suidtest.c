/*
 * suidtest -- does exec() apply the set-ID bits, and refuse to for scripts?
 *
 *	passwd(1) is installed 4755 root:bin and calls getuid(), not
 *	setuid(); it relies entirely on the kernel making it euid-root when
 *	it is exec'd.  So does every other setuid program.  This port's
 *	exec() never looked at ISUID/ISGID at all, so a non-root user
 *	cannot change their password -- and the failure shows up as a
 *	filesystem permission error, which points at the wrong place.
 *
 *	A root process cannot ask the question, because dropping to root is
 *	a no-op.  So each case forks, drops to uid 1 in the child, and execs
 *	one of the two programs on the medium.
 *
 *	THE LABEL IS PRINTED BY THE CHILD, WITHOUT A NEWLINE, IMMEDIATELY
 *	BEFORE THE EXEC.  So the transcript reads
 *
 *		DIRECT SUIDREPORT UID 1 EUID 0
 *		SCRIPT SUIDREPORT UID 1 EUID 1
 *
 *	and each answer is glued to the case that produced it.  The
 *	transcript is the evidence; wait() is bookkeeping, and its result is
 *	printed rather than acted on.
 *
 *	THE TWO CASES ARE SEPARATE FUNCTIONS, WITH NO SHARED HELPER, and
 *	that is deliberate.  The first version passed a path and a label to
 *	one function and the label silently vanished from the transcript --
 *	pcc has already been caught miscompiling exactly this kind of
 *	multi-parameter function twice in this tree (see CCOMPILER.md), and
 *	a test may not depend on the compiler getting a clever shape right.
 *	Duplicating twenty lines is cheap; a diagnosis that depends on the
 *	compiler is worthless.
 */

#include <stdio.h>

extern	int	errno;
extern	int	fork();
extern	int	wait();
extern	int	setuid();
extern	int	getuid();
extern	int	geteuid();
extern	int	execv();
extern	void	exit();

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putnum(n)
	int n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + n % 10;
			n /= 10;
		}
	put(&b[i]);
}

/*
 * Reap until THIS child is the one reaped.
 *
 *	wait() returns the first child that has changed state, and this
 *	machine has children older than the test -- the boot self-test makes
 *	several before init exists.  The first version took wait()'s first
 *	answer as its own and reported "CHILD-FAILED" for a child that was
 *	still running and perfectly well.  Bounded, because a wait() that
 *	keeps failing must not hang the boot.
 */
reap(kid)
	int kid;
{
	register int i, w;
	int st;			/* not register: wait() takes its address */

	st = 0;
	for (i = 0; i < 64; i++) {
		w = wait(&st);
		if (w == kid)
			return (st);
		if (w < 0)
			break;
	}
	/*
	 *	-1 is "could not reap the right child", which is not a
	 *	verdict about exec -- it is printed as such and the caller
	 *	reports it separately.
	 */
	return (-1);
}

main()
{
	register int kid;
	int st;
	char *av[2];
	char *ev[1];

	put("SUIDTEST START\n");
	put("SUIDTEST parent uid "); putnum(getuid());
	put(" euid "); putnum(geteuid());
	put("\n");

	/*
	 * 1. A 4755 binary.  euid must become 0.
	 */
	put("SUIDTEST DIRECT\n");
	kid = fork();
	if (kid < 0) {
		put("SUIDTEST DIRECT FORK-FAIL\n");
	} else if (kid == 0) {
		if (setuid(1) < 0) {
			put("SUIDTEST DIRECT SETUID-FAIL\n");
			exit(1);
		}
		av[0] = "/usr/bin/suidlocked";
		av[1] = (char *)0;
		ev[0] = (char *)0;
		errno = 0;
		(void)execv("/usr/bin/suidlocked", av);
		put("EXEC-FAIL errno "); putnum(errno); put("\n");
		exit(1);
	} else {
		/*
		 * Two steps, not putnum(reap(kid)): a call whose argument
		 * is another call is a shape this compiler mangles, and it
		 * dropped this one silently -- the label printed and the
		 * number did not.
		 */
		st = reap(kid);
		put("SUIDTEST DIRECTSTATUS ");
		putnum(st);
		put("\n");
	}

	/*
	 * 2. A 4755 SHELL SCRIPT.  euid must stay 1.
	 */
	put("SUIDTEST SCRIPT\n");
	kid = fork();
	if (kid < 0) {
		put("SUIDTEST SCRIPT FORK-FAIL\n");
	} else if (kid == 0) {
		if (setuid(1) < 0) {
			put("SUIDTEST SCRIPT SETUID-FAIL\n");
			exit(1);
		}
		av[0] = "/usr/bin/suidscript";
		av[1] = (char *)0;
		ev[0] = (char *)0;
		errno = 0;
		(void)execv("/usr/bin/suidscript", av);
		put("EXEC-FAIL errno "); putnum(errno); put("\n");
		exit(1);
	} else {
		st = reap(kid);
		put("SUIDTEST SCRIPTSTATUS ");
		putnum(st);
		put("\n");
	}

	put("SUIDTEST DONE\n");
	exit(0);
}
