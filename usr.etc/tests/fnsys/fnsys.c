/*
 * fnsys -- what does a system call this machine does not have do?
 *
 *	4.3BSD routes an unknown or unimplemented call through nosys(), which
 *	raises SIGSYS -- always -- and sets EINVAL only when the process has
 *	said it does not want to hear about it:
 *
 *		if (u.u_signal[SIGSYS] == SIG_IGN ||
 *		    u.u_signal[SIGSYS] == SIG_HOLD)
 *			u.u_error = EINVAL;
 *		psignal(u.u_procp, SIGSYS);
 *
 *	This port returned EINVAL and said nothing, so a program could not
 *	tell "this machine does not implement that" from "that call failed",
 *	and a corrupt syscall number was an ordinary error instead of the
 *	loud one Unix makes it.
 *
 *	THREE CASES, because the disposition changes the answer:
 *
 *	  1. SIGSYS CAUGHT  -- the handler runs, and the call reports
 *	     success, because u_error was never set.  Odd, and upstream's.
 *	  2. SIGSYS IGNORED -- no handler, and the call fails with EINVAL.
 *	  3. a call that EXISTS is untouched by any of this.
 *
 *	Both the null slot (0, which 4.3BSD gives to indir) and an
 *	out-of-range number take the same path, so both are tried.
 */

#include <stdio.h>
#include <signal.h>

extern	int	syscall();
extern	int	getpid();
extern	int	errno;
extern	void	exit();

/*
 *	There is no <errno.h> in this medium's include tree -- the kernel's
 *	<sys/errno.h> is not installed for userland -- so the one value this
 *	test needs is named here.  It is worth naming rather than writing 22
 *	inline, because the number is the kernel's and the check reads as a
 *	statement about EINVAL.
 */
#define	EINVAL		22		/* sys/errno.h */

int	sigseen;
int	sigarg;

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

handler(sig)
	int sig;
{

	sigseen++;
	sigarg = sig;
}

main()
{
	int r, e, pid, bad;

	put("FNSYS START\n");
	bad = 0;

	/*
	 *	1. Caught: the handler must run and the call must report
	 *	success (upstream does not set the error in that case).
	 */
	(void)signal(SIGSYS, handler);
	sigseen = 0;
	errno = 0;
	r = syscall(9999);
	e = errno;
	put("FNSYS CAUGHT r ");
	putn(r);
	put(" errno ");
	putn(e);
	put(" seen ");
	putn(sigseen);
	put(" sig ");
	putn(sigarg);
	put("\n");
	if (sigseen != 1 || sigarg != SIGSYS || r != 0)
		bad++;

	/*
	 *	2. Ignored: no handler, and EINVAL.
	 */
	(void)signal(SIGSYS, SIG_IGN);
	sigseen = 0;
	errno = 0;
	r = syscall(9999);
	e = errno;
	put("FNSYS IGNORED r ");
	putn(r);
	put(" errno ");
	putn(e);
	put(" seen ");
	putn(sigseen);
	put("\n");
	if (r != -1 || e != EINVAL || sigseen != 0)
		bad++;

	/*
	 *	3. The null slot, with the signal ignored so it cannot kill us.
	 */
	errno = 0;
	r = syscall(0);
	e = errno;
	put("FNSYS SLOT0 r ");
	putn(r);
	put(" errno ");
	putn(e);
	put("\n");
	if (r != -1 || e != EINVAL)
		bad++;

	/*
	 *	4. And a call that exists is unaffected by any of this.
	 */
	pid = getpid();
	put("FNSYS GETPID ");
	putn(pid);
	put("\n");
	if (pid <= 0)
		bad++;

	if (bad) {
		put("FNSYS RESULT wrong\n");
		put("FNSYS DONE\n");
		exit(1);
	}
	put("FNSYS RESULT ok\n");
	put("FNSYS DONE\n");
	exit(0);
}
