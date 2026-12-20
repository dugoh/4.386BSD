/*
 * exectrace -- does a TRACED exec stop with SIGTRAP?
 *
 *	4.3BSD refuses the set-ID transition to a traced process -- a
 *	debugger driving a setuid binary must see what it does, and giving
 *	the debuggee root would hand the debugger root by proxy -- and
 *	signals SIGTRAP instead, so the debugger learns the transition was
 *	skipped.  This port had neither the transition nor the trap.
 *
 *	The test is the ptrace protocol, nothing else:
 *
 *	  1. child declares PT_TRACE_ME and signals itself, so the parent
 *	     gets control at a known point;
 *	  2. parent PT_CONTINUEs it, and the child execs;
 *	  3. WITH the fix the child stops again with SIGTRAP at the exec;
 *	     WITHOUT it the child runs the new program to completion and the
 *	     parent sees an exit instead of a stop.
 *
 *	So the measurement is "second wait returned a STOP or a death", and
 *	the signal number that came with it.  The raw numbers are printed
 *	before any judgement, because "no stop" and "a stop with the wrong
 *	signal" are different faults and one round should say which.
 *
 *	The exec'd program is /usr/bin/slowprog: three seconds, so a run
 *	that proceeds to completion is unmistakable in the transcript.
 */

#include <stdio.h>

#define	PT_TRACE_ME	0
#define	PT_CONTINUE	7
#define	PT_KILL		8

#define	WSTOPPED	0177

extern	int ptrace();
extern	int fork();
extern	int wait();
extern	int kill();
extern	int getpid();
extern	int execv();
extern	int write();
extern	int exit();
extern	int errno;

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
 * wait() until THIS pid is the one reaped, as ptracetest does: this machine
 * has children older than the test.
 */
waitfor(pid, statusp)
	int pid, *statusp;
{
	register int i, r;

	for (i = 0; i < 20; i++) {
		r = wait(statusp);
		if (r == pid)
			return (pid);
		if (r < 0)
			return (r);
	}
	return (-1);
}

main()
{
	int pid, st, r, i, trapped;
	char *av[2];
	char *ev[1];

	put("EXECTRACE START\n");

	pid = fork();
	if (pid < 0) {
		put("EXECTRACE FORK-FAIL\n");
		exit(1);
	}
	if (pid == 0) {
		st = 0;
		(void)ptrace(PT_TRACE_ME, 0, (char *)0, 0);
		kill(getpid(), 5);		/* SIGTRAP: stop for the parent */
		/*
		 * Resumed here by PT_CONTINUE.  exec replaces us.
		 */
		av[0] = "/usr/bin/slowprog";
		av[1] = (char *)0;
		ev[0] = (char *)0;
		(void)execv("/usr/bin/slowprog", av);
		put("EXECTRACE EXEC-FAIL\n");
		exit(1);
	}

	/*
	 * First stop: the self-inflicted SIGTRAP.
	 */
	st = -1;
	r = waitfor(pid, &st);
	put("EXECTRACE STOP1 ");
	putn(st);
	put("\n");
	if (r != pid) {
		put("EXECTRACE NO-STOP1\n");
		exit(1);
	}

	/*
	 * Let it run, and walk the stops from there.
	 *
	 *	A traced child stops for EVERY signal, not only the one this
	 *	test cares about: the first run of this test saw the child stop
	 *	with SIGALRM (14) before the exec ever happened, because
	 *	something on this machine sends alarms and a traced process
	 *	stops for all of them.  Taking the next stop as "the exec
	 *	stop" was therefore wrong, and would have reported the wrong
	 *	answer -- or, with the fix in place, no answer at all.
	 *
	 *	So: continue past anything that is not SIGTRAP, and stop
	 *	deciding when a SIGTRAP arrives or the child exits.  A SIGTRAP
	 *	after the first one can only be the exec's, because the
	 *	first was the child's own and has already been consumed.
	 */
	trapped = 0;
	for (i = 0; i < 12; i++) {
		if (ptrace(PT_CONTINUE, pid, (char *)1, 0) < 0) {
			put("EXECTRACE CONTINUE-FAIL\n");
			break;
		}
		st = -1;
		r = waitfor(pid, &st);
		if (r != pid) {
			put("EXECTRACE LOST-CHILD\n");
			break;
		}
		if ((st & 0377) != WSTOPPED) {
			put("EXECTRACE EXITED ");
			putn(st);
			put("\n");
			break;
		}
		put("EXECTRACE STOP ");
		putn((st >> 8) & 0377);
		put("\n");
		if (((st >> 8) & 0377) == 5) {
			trapped = 1;
			break;
		}
	}

	if (trapped)
		put("EXECTRACE TRAPPED 5\n");
	else
		put("EXECTRACE RAN-THROUGH\n");

	/* Leave nothing behind. */
	(void)ptrace(PT_KILL, pid, (char *)0, 0);
	(void)wait(&st);

	put("EXECTRACE DONE\n");
	exit(0);
}
