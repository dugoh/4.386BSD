/*
 * signest -- does a handler survive being interrupted by ANOTHER handler?
 *
 *	The frame a handler returns through is built on the user stack by
 *	sendsig(), and sigreturn() finds it at u_pcb.pcb_esp.  That works
 *	for one handler.  It does NOT work for two, and the reason is a
 *	single global flag.
 *
 *	sigreturn() begins `if (sig_inflight == 0) { restore the mask only;
 *	return; }'.  The flag is a boolean, set by sendsig() and cleared by
 *	sigreturn().  So:
 *
 *	    handler A entered          sig_inflight = 1
 *	    handler B entered          sig_inflight = 1 (already)
 *	    handler B returns          sig_inflight = 0   <-- A's turn lost
 *	    handler A returns          sig_inflight == 0 -> only the mask
 *
 *	On that fourth step A's interrupted pc, esp and registers are never
 *	restored.  The iret goes back to the sigreturn syscall's own caller,
 *	which is the trampoline: two words of `mov $103,%eax; int $0x80'
 *	with nothing after the int.  The instruction there is `00 00'
 *	-- `add %al,(%eax)' -- with eax still 103.
 *
 *	So the expected symptom is not a quiet wrong answer.  It is the
 *	process dying in the trampoline after the outer handler returns.
 *
 *	How the nesting is forced: SIGUSR1's handler calls
 *	kill(getpid(), SIGUSR2).  That is a system call, so on its way back
 *	to user mode userret() runs sendsig() and enters handler B *while
 *	handler A is still on the stack*.  Installing the handlers with
 *	sv_mask = 0 means only the signal being delivered is blocked, so
 *	SIGUSR2 is not masked by SIGUSR1's handler.
 *
 *	The verdict must be reached without a system call, for the reason
 *	sigspin records: a pending signal is delivered on the return from
 *	the next syscall, and a syscall also resumes the interrupted code.
 *	So the check is a plain comparison after kill() returns, and the
 *	answer is printed afterwards.
 */

#include <signal.h>

extern	int	errno;
extern	int	write();
extern	int	kill();
extern	int	getpid();
extern	void	exit();

/*
 * Globals, not locals: if the outer return is broken the process may be
 * resumed in odd places, and memory is the only state that survives that.
 */
int	stage;			/* 0 before, 1 in A, 2 A returned */
int	a_entered, a_returned;
int	b_entered, b_returned;

handler_a(sig)
	int sig;
{

	a_entered++;
	stage = 1;
	/*
	 * Nest a second handler underneath this one.  The kill() is what
	 * makes it deliverable now: the return from this syscall is a
	 * return to user mode, and userret() delivers anything pending.
	 */
	(void)kill(getpid(), SIGUSR2);
	a_returned++;
	stage = 2;
}

handler_b(sig)
	int sig;
{

	b_entered++;
	b_returned++;
}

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

main()
{
	struct sigvec v;

	put("SIGNEST START\n");

	/*
	 * sv_mask = 0: only the delivered signal is blocked, so SIGUSR1's
	 * handler does not mask SIGUSR2.
	 */
	v.sv_handler = handler_b;
	v.sv_mask = 0;
	v.sv_flags = 0;
	if (sigvec(SIGUSR2, &v, (struct sigvec *)0) < 0) {
		put("SIGNEST-NOHANDLER\n");
		put("SIGNEST DONE\n");
		exit(1);
	}
	v.sv_handler = handler_a;
	if (sigvec(SIGUSR1, &v, (struct sigvec *)0) < 0) {
		put("SIGNEST-NOHANDLER\n");
		put("SIGNEST DONE\n");
		exit(1);
	}

	stage = 0;
	(void)kill(getpid(), SIGUSR1);

	/*
	 * No system call between the raise and this comparison.  If the
	 * outer handler returned properly, stage is 2 here and execution
	 * continues at this line, which is where kill() would have resumed.
	 */
	if (stage == 2 && a_entered == 1 && a_returned == 1 &&
	    b_entered == 1 && b_returned == 1) {
		put("SIGNEST-OK\n");
		put("SIGNEST DONE\n");
		exit(0);
	}
	put("SIGNEST-WRONG ");
	putnum(stage);
	put(" ");
	putnum(a_entered);
	put(" ");
	putnum(a_returned);
	put(" ");
	putnum(b_entered);
	put(" ");
	putnum(b_returned);
	put("\n");
	put("SIGNEST DONE\n");
	exit(1);
}
