/*
 * fpusig -- can a signal handler destroy the interrupted float expression?
 *
 *	The handler runs on the interrupted process's own FPU: the control
 *	word, the exception masks and the register stack it finds are the
 *	ones the interrupted code was using.  That is the behaviour POSIX
 *	describes and the reason a handler can compute in floating point.
 *
 *	It is also why the kernel has to save that state before the handler
 *	runs and put it back afterwards.  Without the copy, any handler that
 *	does float work leaves ITS control word and ITS registers behind, and
 *	an expression spanning a signal quietly computes with the wrong
 *	rounding mode and a clobbered stack.
 *
 *	The measurement: put eight exact values on the x87 stack and set
 *	round-toward-zero, take a signal whose handler changes the control
 *	word to round-upward and fills the stack with ones, then read the
 *	stack and the control word back.  With the state restored they are
 *	the originals; without it they are the handler's.
 *
 *	Both are checked because they fail independently: the control word
 *	is metadata and the stack is data, and a kernel that saved one but
 *	not the other would still corrupt a running expression.
 */

#include <stdio.h>
#include <signal.h>

extern	void	fpucwget();
extern	void	fpucwset();
extern	void	fpuload();	/* fill the x87 stack */
extern	void	fpuget();	/* pop it into got0..got7 */
extern	void	fpuclobber();	/* the handler's damage */
extern	int	kill();
extern	int	getpid();
extern	void	exit();		/* signal() comes from <signal.h> */

#define	RTZCW	0x0f7f		/* round toward zero */
#define	RDUCW	0x0b7f		/* round toward +infinity */

int	cw;
int	seen;
double	got0, got1, got2, got3, got4, got5, got6, got7;
double	want0, want1, want2, want3, want4, want5, want6, want7;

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
 * handler -- real float work, which is the whole point.
 *
 *	It changes the rounding mode and fills all eight registers.  If the
 *	kernel has not saved the interrupted state, this is what the
 *	interrupted code comes back to.
 */
handler(sig)
	int sig;
{

	(void)sig;
	cw = RDUCW;
	fpuclobber(&cw);
	seen++;
}

same(p, w)
	double *p, *w;
{
	register long *a, *b;

	a = (long *)p;
	b = (long *)w;
	return (a[0] == b[0] && a[1] == b[1]);
}

main()
{
	long bad;

	want0 = 128.5; want1 = 64.5; want2 = 32.5; want3 = 16.5;
	want4 = 8.5;   want5 = 4.5;  want6 = 2.5;  want7 = 1.5;

	put("FPUSIG START\n");

	(void)signal(SIGUSR1, handler);

	cw = RTZCW;
	fpucwset(&cw);
	fpuload();

	/*
	 *	The signal is delivered on the way back from this call, so the
	 *	handler runs and returns before kill() does.
	 */
	(void)kill(getpid(), SIGUSR1);

	if (!seen) {
		put("FPUSIG NO-HANDLER\n");
		put("FPUSIG DONE\n");
		exit(1);
	}

	fpuget();
	cw = 0;
	fpucwget(&cw);
	cw &= 0xffff;
	put("FPUSIG CW ");
	puth(cw);
	put("\n");

	bad = 0;
	if (cw != RTZCW)
		bad++;
	if (!same(&got0, &want0)) bad++;
	if (!same(&got1, &want1)) bad++;
	if (!same(&got2, &want2)) bad++;
	if (!same(&got3, &want3)) bad++;
	if (!same(&got4, &want4)) bad++;
	if (!same(&got5, &want5)) bad++;
	if (!same(&got6, &want6)) bad++;
	if (!same(&got7, &want7)) bad++;

	put("FPUSIG RESULT ");
	put(bad ? "corrupt\n" : "ok\n");
	put("FPUSIG DONE\n");
	exit(bad ? 1 : 0);
}
