/*
 * jobctl.c -- wait3's options, and the daemon loop they exist for.
 *
 * THE BUG THIS EXISTS FOR.  libc's wait3.s was `#define SYS_wait3 SYS_wait'
 * and nothing else -- 4.3BSD's condition-code sentinel was never set -- so
 * wait3() dispatched to wait() as a plain call.  The options never arrived
 * and WNOHANG was lost, which turns
 *
 *	while (wait3(&st, WNOHANG, &ru) > 0)
 *
 * -- what inetd and every other daemon is built on -- into a blocking wait.
 * The daemon serves one request and then hangs on its second pass.
 *
 * So the first thing this checks is that WNOHANG returns 0 while a child is
 * still running, and the second is that the same call returns that child's
 * pid once it has exited.  Both are answers of 0-versus-pid, which is the
 * whole of the contract: a pid is never 0.
 *
 * It also checks the rusage pointer, because that is the third argument and
 * the reason wait3 is not just "wait with options".  A wait3 whose sentinel
 * worked but whose rusage pointer was read from the wrong register would
 * pass the WNOHANG test and silently lose the resource usage.
 *
 * NO TIMING.  "Has the child exited" is asked with WNOHANG in a bounded
 * loop, so a hang reports itself as a count instead of as a gate timeout
 * with no message.
 *
 * Deliberately NOT here: the stop signals.  SIGSTOP, SIGTSTP, SIGTTIN and
 * SIGTTOU are still dropped by this kernel, and a test that pretended
 * otherwise would fail for a reason unrelated to wait3.
 */

#define	WNOHANG		1
#define	WUNTRACED	2
#define	WSTOPPED	0177

#define	SIGKILL		9
#define	SIGSTOP		17
#define	SIGTSTP		18
#define	SIGCONT		19
#define	SIGTTIN		21
#define	SIGTTOU		22

#define	SIG_DFL		0

extern	int wait3();
extern	int fork();
extern	int getpid();
extern	int kill();
extern	int signal();
extern	int sleep();
extern	int pipe();
extern	int read();
extern	int close();
extern	int write();
extern	int exit();

/*
 * rusage is bigger than this program needs.  The port's own
 * <sys/resource.h> is not installed on the medium, and the only thing being
 * checked is that SOMETHING was written through the pointer, so a plain
 * array of the right size will do -- the real structure is sixteen longs,
 * and reserving more costs nothing.
 */
struct rusage {
	int	ru_words[32];
};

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
 * poll3 -- ask, without blocking, until the child reports.
 *
 * Returns the pid when it does, -1 on an error, 0 if the bound ran out.  The
 * bound is what turns a lost option into a number rather than a hung boot.
 */
poll3(pid, statusp)
	int pid, *statusp;
{
	register int i, r;

	for (i = 0; i < 500000; i++) {
		/*
		 * WUNTRACED as well as WNOHANG.  Without it wait1()
		 * deliberately does NOT report a stopped child -- a caller
		 * that is not watching for stopped jobs must not be handed
		 * `stopped' as though the child had died -- so polling with
		 * WNOHANG alone would never see the stop and would report a
		 * timeout instead of a fault in the kernel.
		 */
		r = wait3(statusp, WNOHANG|WUNTRACED, 0);
		if (r == pid)
			return (pid);
		if (r < 0)
			return (-1);
	}
	return (0);
}

main()
{
	int pid, st, r, i, isinit, pfd[2];
	struct rusage ru;

	put("JOBCTL PID ");
	putn(getpid());
	put("\n");

	/*
	 * Clear children left over from BEFORE this program ran.  The boot's
	 * kernel self-test leaves init with a dead child, and a WNOHANG wait
	 * reaps it -- measured: the first version of this test read pid 7
	 * here, concluded the kernel was broken, and was itself at fault.
	 * Bounded, because "no children" is the normal case.
	 */
	for (i = 0; i < 64; i++) {
		r = wait3(&st, WNOHANG, 0);
		if (r <= 0)
			break;
		put("JOBCTL REAPED-OLD ");
		putn(r);
		put("\n");
	}

	/*
	 * A child busy in user mode, so it is alive and runnable when the
	 * WNOHANG test runs.  No pipe and no synchronisation: the question is
	 * only whether wait3 blocks.
	 */
	pid = fork();
	if (pid < 0) {
		put("JOBCTL FORKFAIL\n");
		return (1);
	}
	if (pid == 0) {
		for (i = 0; i < 2000000; i++)
			;
		exit(0);
	}

	/*
	 * THE BUG.  A daemon's `while (wait3(&st, WNOHANG, &ru) > 0)' must
	 * see 0 here and go on to serve another request.  With the sentinel
	 * missing this call slept until the child exited, so the loop ended
	 * after a single pass.
	 */
	st = -1;
	r = wait3(&st, WNOHANG, 0);
	put("JOBCTL WNOHANG ");
	putn(r);
	put("\n");
	if (r != 0) {
		put("JOBCTL BUG-WNOHANG-DID-NOT-RETURN-ZERO\n");
		return (2);
	}

	/*
	 * And once the child has exited, the same call reports it.  A pid
	 * here is what proves the sentinel reached the kernel and the
	 * options were honoured.
	 */
	st = -1;
	r = poll3(pid, &st);
	put("JOBCTL EXIT ");
	putn(r);
	put(" STATUS ");
	putn(st);
	put("\n");
	if (r != pid) {
		put("JOBCTL BUG-CHILD-NEVER-REAPED\n");
		return (3);
	}
	if (st != 0) {
		put("JOBCTL BUG-BAD-EXIT-STATUS\n");
		return (4);
	}

	/*
	 * The rusage pointer.  Filled with a known pattern first, so
	 * "untouched" and "genuinely written" are distinguishable -- a
	 * wait3 that never wrote would otherwise look like one that wrote
	 * all zeros.
	 */
	for (i = 0; i < 32; i++)
		ru.ru_words[i] = 0x5a5a5a5a;

	pid = fork();
	if (pid < 0) {
		put("JOBCTL FORKFAIL2\n");
		return (5);
	}
	if (pid == 0)
		exit(7);

	st = -1;
	r = 0;
	for (i = 0; i < 500000; i++) {
		r = wait3(&st, 0, &ru);
		if (r > 0)
			break;
	}
	put("JOBCTL USAGE ");
	putn(r);
	put(" STATUS ");
	putn(st);
	put("\n");
	if (r != pid) {
		put("JOBCTL BUG-USAGE-WAIT-FAILED\n");
		return (6);
	}
	/*
	 * A child that exits 7 does not report status 0 -- wait1 puts the
	 * exit code into the status word.  Only the inequality is asserted,
	 * because the bit layout is 4.3BSD's and not this test's business.
	 */
	if (st == 0) {
		put("JOBCTL BUG-USAGE-STATUS-ZERO\n");
		return (7);
	}
	/*
	 * The rusage must have been written: at least one word must differ
	 * from the pattern.  Not a check on WHICH words -- that is resource
	 * accounting's business -- only that the copyout happened at all.
	 */
	r = 0;
	for (i = 0; i < 32; i++)
		if (ru.ru_words[i] != 0x5a5a5a5a)
			r++;
	put("JOBCTL USAGE-WORDS ");
	putn(r);
	put("\n");
	if (r == 0) {
		put("JOBCTL BUG-RUSAGE-NOT-WRITTEN\n");
		return (8);
	}

	/*
	 * THE STOP SIGNALS.
	 *
	 * SIGSTOP and its three relatives were dropped by sendsig(): not
	 * fatal, not ignored, so they fell through the default-action branch
	 * and vanished.  Every process was un-stoppable and tty.c's
	 * SIGTTIN/SIGTTOU/SIGTSTP signals were decorative.
	 *
	 * The child blocks reading a pipe the parent controls, so "did it
	 * stop" is answered by what the child can reach, not by elapsed
	 * time: a stopped child cannot consume the byte that lets it exit.
	 */
	isinit = (getpid() == 1);
	if (pipe(pfd) < 0) {
		put("JOBCTL PIPEFAIL\n");
		return (9);
	}
	pid = fork();
	if (pid < 0) {
		put("JOBCTL FORKFAIL3\n");
		return (10);
	}
	if (pid == 0) {
		char	c;

		/*
		 * Explicit dispositions, and they are not defensive padding.
		 *
		 * exec preserves an IGNORED signal across the exec and resets
		 * only the CAUGHT ones.  init ignores SIGSTOP, SIGTTIN and
		 * SIGTTOU, so every program descended from it inherits those
		 * as SIG_IGN -- and a process that has SIG_IGN for a stop
		 * signal is, correctly, not stopped by it.  Measured: this
		 * test's first version failed with "SIGSTOP was dropped"
		 * because its own child was ignoring SIGSTOP, and the kernel
		 * was right.
		 */
		(void) signal(SIGSTOP, SIG_DFL);
		(void) signal(SIGTSTP, SIG_DFL);
		(void) signal(SIGTTIN, SIG_DFL);
		(void) signal(SIGTTOU, SIG_DFL);
		close(pfd[1]);
		(void) read(pfd[0], &c, 1);
		exit(0);
	}
	close(pfd[0]);
	/*
	 * Signal it at once, with no grace period.
	 *
	 * There used to be a sleep(1) here, to let the child reach its read
	 * before being signalled, because a stop signal that arrived while
	 * the process still ran was said not to be acted on until it next
	 * returned to user mode.  Re-measured and removed: sleep()'s own
	 * sigunwind() already abandons a sleep for any pending non-ignored
	 * signal, so a process that reaches read() with SIGSTOP pending
	 * leaves the syscall and is stopped on the way out, and one that is
	 * already asleep is stopped by psignal() directly.  Removing the
	 * delay makes this the tightest race the test can create, which is
	 * what it should be testing.
	 */
	if (kill(pid, SIGSTOP) < 0) {
		put("JOBCTL KILLFAIL\n");
		return (11);
	}
	st = -1;
	r = poll3(pid, &st);
	put("JOBCTL STOP ");
	putn(r);
	put(" STATUS ");
	putn(st);
	put("\n");
	if (r != pid) {
		put("JOBCTL BUG-SIGSTOP-DROPPED\n");
		return (12);
	}
	if ((st & 0xff) != WSTOPPED) {
		put("JOBCTL BUG-NOT-WSTOPPED\n");
		return (13);
	}
	if (((st >> 8) & 0xff) != SIGSTOP) {
		put("JOBCTL BUG-WRONG-STOP-SIGNAL\n");
		return (14);
	}

	/*
	 * A stopped child must STAY stopped: it cannot consume the byte, so
	 * it cannot exit, so nothing is ready -- unless it was restarted by
	 * some unrelated signal, which is what the old `setrun on SSTOP'
	 * would have done.
	 */
	st = -1;
	r = wait3(&st, WNOHANG|WUNTRACED, 0);
	put("JOBCTL STILL-STOPPED ");
	putn(r);
	put("\n");
	if (r != 0) {
		put("JOBCTL BUG-STOPPED-CHILD-RESTARTED\n");
		return (15);
	}

	/*
	 * Continue it, then let it finish.  Reaching the read and exiting 0
	 * is the proof it resumed.
	 */
	if (kill(pid, SIGCONT) < 0) {
		put("JOBCTL CONTFAIL\n");
		return (16);
	}
	close(pfd[1]);
	st = -1;
	r = poll3(pid, &st);
	put("JOBCTL CONT ");
	putn(r);
	put(" STATUS ");
	putn(st);
	put("\n");
	if (r != pid) {
		put("JOBCTL BUG-CONTINUE-DID-NOT-RESUME\n");
		return (17);
	}
	if (st != 0) {
		put("JOBCTL BUG-BAD-EXIT-STATUS\n");
		return (18);
	}

	/*
	 * SIGTSTP, which is not interchangeable with SIGSTOP: 4.3BSD gives
	 * it an extra rule.  A child of init is not stopped by a signal from
	 * the keyboard -- if init's own child froze, the foreground job would
	 * never finish and init has no `fg' to type -- so it is killed
	 * instead.  Whichever branch applies, the answer must not be "the
	 * child kept running", which is what the old code did.
	 */
	if (pipe(pfd) < 0) {
		put("JOBCTL PIPEFAIL2\n");
		return (19);
	}
	pid = fork();
	if (pid < 0) {
		put("JOBCTL FORKFAIL4\n");
		return (20);
	}
	if (pid == 0) {
		char	c;

		(void) signal(SIGSTOP, SIG_DFL);
		(void) signal(SIGTSTP, SIG_DFL);
		(void) signal(SIGTTIN, SIG_DFL);
		(void) signal(SIGTTOU, SIG_DFL);
		close(pfd[1]);
		(void) read(pfd[0], &c, 1);
		exit(0);
	}
	close(pfd[0]);
	if (kill(pid, SIGTSTP) < 0) {
		put("JOBCTL TSTPFAIL\n");
		return (21);
	}
	st = -1;
	r = poll3(pid, &st);
	put("JOBCTL TSTP ");
	putn(r);
	put(" STATUS ");
	putn(st);
	put(" INIT ");
	putn(isinit);
	put("\n");
	if (r != pid) {
		put("JOBCTL BUG-SIGTSTP-DROPPED\n");
		return (22);
	}
	if (isinit) {
		if ((st & 0xff) == WSTOPPED) {
			put("JOBCTL BUG-STOPPED-INIT-CHILD\n");
			return (23);
		}
		if ((st & 0x7f) != SIGKILL) {
			put("JOBCTL BUG-INIT-CHILD-NOT-KILLED\n");
			return (24);
		}
	} else {
		if ((st & 0xff) != WSTOPPED) {
			put("JOBCTL BUG-TSTP-NOT-STOPPED\n");
			return (25);
		}
		(void) kill(pid, SIGKILL);
		(void) poll3(pid, &st);
	}
	close(pfd[1]);

	put("JOBCTL DONE\n");
	return (0);
}
