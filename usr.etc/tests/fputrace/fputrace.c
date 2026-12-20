/*
 * fputrace -- can a debugger see a stopped process's x87 state?
 *
 *	A debugger addresses the u area by byte offset through PT_READ_U,
 *	which runs in the CHILD's context (procxmt) and therefore reads the
 *	child's own struct user.  That makes the FPU state reachable -- but
 *	only if it is IN u_fpsave when the process stops.  A process stopped
 *	with its state still live in the registers hands the debugger
 *	whatever the last switch-out happened to leave in the save area,
 *	which is another process's arithmetic.
 *
 *	ptracestop() flushes before it stops.  This measures that: the child
 *	sets round-toward-zero, fills the stack, and stops itself; the parent
 *	reads the word at U_FPSAVE and looks at its low half, the control
 *	word.
 *
 *	0x0f7f means the flush happened and the debugger can see the child's
 *	own rounding mode.  Anything else means it is looking at the save
 *	area as the last switch left it.
 */

#include <stdio.h>
#include <signal.h>
#include <ptrace.h>

extern	void	fpucwset();
extern	void	fpuload();
extern	int	ptrace();
extern	int	fork();
extern	int	wait();
extern	int	kill();
extern	int	getpid();
extern	void	exit();

#define	RTZCW	0x0f7f		/* round toward zero */

int	cw;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putch(c)
	char c;
{

	write(1, &c, 1);
}

puth(n)
	int n;
{
	char *d = "0123456789abcdef";
	int i, sh;

	put("0x");
	for (i = 3; i >= 0; i--) {
		sh = (i * 4);
		putch(d[(n >> sh) & 0xf]);
	}
}

/*
 * reap -- wait for OUR child, which is not necessarily the first one a
 *	machine running since boot hands back.
 */
reap(kid)
	int kid;
{
	register int i, w;
	int st;

	for (i = 0; i < 64; i++) {
		st = 0;
		w = wait(&st);
		if (w == kid)
			return (st);
		if (w < 0)
			break;
	}
	return (-1);
}

main()
{
	int pid, st, v, got;

	put("FPUTRACE START\n");

	pid = fork();
	if (pid < 0) {
		put("FPUTRACE FORK-FAIL\n");
		put("FPUTRACE DONE\n");
		exit(1);
	}
	if (pid == 0) {
		(void)ptrace(PT_TRACE_ME, 0, (char *)0, 0);
		cw = RTZCW;
		fpucwset(&cw);
		fpuload();
		/*
		 *	Stop for the parent with the state timed so that it is
		 *	LIVE when the stop is taken -- not saved by a switch,
		 *	which would make the test pass without a flush.
		 */
		(void)kill(getpid(), SIGTRAP);
		/* resumed only by PT_KILL */
		exit(0);
	}

	st = reap(pid);
	if ((st & 0xff) != 0x7f) {
		put("FPUTRACE NO-STOP\n");
		put("FPUTRACE DONE\n");
		(void)ptrace(PT_KILL, pid, (char *)0, 0);
		(void)reap(pid);
		exit(1);
	}

	v = ptrace(PT_READ_U, pid, (int *)U_FPSAVE, 0);
	got = v & 0xffff;
	put("FPUTRACE WORD ");
	puth(v);
	put("\n");
	put("FPUTRACE CW ");
	puth(got);
	put("\n");

	(void)ptrace(PT_KILL, pid, (char *)0, 0);
	(void)reap(pid);

	if (got == RTZCW)
		put("FPUTRACE RESULT ok\n");
	else
		put("FPUTRACE RESULT stale\n");
	put("FPUTRACE DONE\n");
	exit(0);
}
