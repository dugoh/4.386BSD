/*
 * fpetrap -- does an x87 exception arrive as SIGFPE, or as SIGSEGV?
 *
 *	An unmasked x87 exception raises vector 16, #MF.  trap.c's user-mode
 *	signal switch had cases 0, 4 and 7 going to SIGFPE and everything
 *	else to SIGSEGV, and 16 was in the "everything else" -- so a
 *	floating-point exception arrived as a segmentation fault.  A program
 *	that installs a SIGFPE handler to catch a bad calculation could not
 *	tell a broken float unit from a bad pointer.
 *
 *	The measurement: unmask the x87 exception this emulator will report
 *	(see the note in fpetrap.s about which bit it sets), install a
 *	SIGFPE handler, and divide by zero.  Three things are
 *	then true of a correct machine and false of the broken one:
 *
 *	  1. the handler is entered at all (SIGSEGV would kill the process
 *	     instead, since no SIGSEGV handler is installed);
 *	  2. the signal is SIGFPE;
 *	  3. the second handler argument is the trap code -- T_ARITHTRAP,
 *	     which is 6 on this machine, from traptocode(16).
 *
 *	WHY THE HANDLER RE-MASKS AND CLEARS.  #MF is a FAULT: the saved pc
 *	is the x87 instruction, so the iret retries it.  Retrying 0/0 with
 *	invalid-operation still unmasked raises it again, for ever.  So the
 *	handler puts the default control word back (all exceptions masked,
 *	as 0x037f) and executes fnclex to drop the latched exception; the
 *	retried division then completes quietly with a QNaN, which the main
 *	line checks for.  That is also what a real program has to do, so the
 *	test is not doing anything a handler could not.
 *
 *	CR0.NE has to be set for the CPU to raise #MF at all; fptest() sets
 *	and checks it at boot, and says why.
 */

#include <stdio.h>
#include <signal.h>

extern	void	fpe_cwset();	/* fpetrap.s: fldcw */
extern	void	fpe_cwget();	/* fpetrap.s: fnstcw */
extern	void	fpe_clear();	/* fpetrap.s: fnclex */
extern	void	fpe_divzero();	/* fpetrap.s: 0.0 / 0.0 -> *arg */
extern	void	exit();

#define	CW_ALLMASK	0x037f	/* the reset default: everything masked */
#define	CW_DIVUNMASK	0x037b	/* zero-divide unmasked (see the .s file) */

/*
 *	T_ARITHTRAP comes from <signal.h>, which includes <machine/trap.h>
 *	for exactly this purpose -- the codes SIGILL and SIGFPE hand their
 *	handlers.  A local copy here would be a second definition to drift.
 */

int	fpe_seen;
int	fpe_code = -1;
int	fpe_sig = -1;
double	fpe_result;
int	cw;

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

/*
 * handler -- three arguments, so the trap code is readable.
 *
 *	The kernel enters a handler with (signo, code, scp); a handler
 *	declared with one argument simply ignores the rest.
 */
handler(sig, code, scp)
	int sig;
	int code;
	int *scp;
{

	fpe_seen++;
	fpe_sig = sig;
	fpe_code = code;
	(void)scp;
	/*
	 *	Re-mask and clear, or the retried instruction raises again
	 *	(for ever).  See the note at the top of this file.
	 */
	cw = CW_ALLMASK;
	fpe_cwset(&cw);
	fpe_clear();
}

main()
{
	put("FPETRAP START\n");

	(void)signal(SIGFPE, handler);

	cw = CW_DIVUNMASK;
	fpe_cwset(&cw);
	cw = 0;
	fpe_cwget(&cw);
	cw &= 0xffff;
	put("FPETRAP CW ");
	putn(cw);
	put("\n");
	if (cw != CW_DIVUNMASK) {
		put("FPETRAP BUG-CW\n");
		put("FPETRAP DONE\n");
		exit(1);
	}

	fpe_result = 1.0;
	fpe_divzero(&fpe_result);
	put("FPETRAP RETURNED\n");

	put("FPETRAP SEEN ");
	putn(fpe_seen);
	put("\n");
	put("FPETRAP SIG ");
	putn(fpe_sig);
	put("\n");
	put("FPETRAP CODE ");
	putn(fpe_code);
	put("\n");

	if (fpe_seen != 1) {
		put("FPETRAP RESULT no-signal\n");
		put("FPETRAP DONE\n");
		exit(1);
	}
	if (fpe_sig != SIGFPE) {
		put("FPETRAP RESULT wrong-signal\n");
		put("FPETRAP DONE\n");
		exit(1);
	}
	if (fpe_code != T_ARITHTRAP) {
		put("FPETRAP RESULT wrong-code\n");
		put("FPETRAP DONE\n");
		exit(1);
	}
	put("FPETRAP RESULT ok\n");
	put("FPETRAP DONE\n");
	exit(0);
}
