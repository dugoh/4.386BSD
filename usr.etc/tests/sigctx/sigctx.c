/*
 * sigctx.c -- does a handler get (sig, code, scp), and is the scp real?
 *
 * 4.3BSD calls a handler as handler(sig, code, scp): the signal number, a
 * "code" for the traps that carry one, and a pointer to a struct sigcontext
 * describing the interrupted program.  This port called it as handler(sig)
 * -- one argument, no code, no context -- so a handler could count signals
 * but could not report where the fault was.
 *
 * This asks three questions and prints the answers:
 *
 *	1. Is the third argument a pointer to something that describes the
 *	   interrupted program?  The check is that sc_eip is a text address,
 *	   sc_esp a stack address, and sc_eflags has interrupts on -- none of
 *	   which can be true of a garbage pointer.
 *
 *	2. Does a trap that carries a code deliver it?  An illegal
 *	   instruction raises vector 6, and SIGILL is one of the two signals
 *	   upstream passes u.u_code for, so the handler must see 6 and not 0.
 *
 *	3. Does a handler that RETURNS still resume correctly, through a
 *	   frame whose layout has changed?  sigreturn() reads the frame by
 *	   offset; if the offsets and the builder disagree, the process
 *	   resumes somewhere it never was, and the code after the raise never
 *	   runs.
 *
 * No headers: the medium's are the VAX's, and this program needs four signal
 * numbers, two externs and the sc_* indices, which are printed below.
 */

/*
 * The window, from machine/vmparam.h: an image is linked at USER_VA and
 * the process has USER_SZ bytes above it.
 */
#define	TEXTBASE	0x40000000	/* USRTEXT / USER_VA */
#define	WINDOWTOP	0x40800000	/* USER_VA + USER_SZ: at 1GB */
#define	NBPG		4096

#define	SIGUSR1		30
#define	SIGILL		4

#define	SIG_DFL		0

/*
 * T_RESOPFLT, from machine/trap.h: the invalid-opcode code.  A literal here
 * because this program is compiled for the guest and the point of the check
 * is the VALUE the kernel produces.
 */
#define	T_RESOPFLT_CODE	2

/*
 * struct sigcontext indices, in the order sys/h/signal.h declares them.
 * Kept as literals so a drift between this file and the header is a failure
 * here rather than a silent misread.
 */
#define	SC_ONSTACK	0
#define	SC_MASK		1
#define	SC_EDI		2
#define	SC_ESI		3
#define	SC_EBP		4
#define	SC_EBX		5
#define	SC_EDX		6
#define	SC_ECX		7
#define	SC_EAX		8
#define	SC_EIP		9
#define	SC_EFLAGS	10
#define	SC_ESP		11

extern	int signal();
extern	int kill();
extern	int getpid();
extern	int fork();
extern	int wait();
extern	int pipe();
extern	int read();
extern	int write();
extern	int exit();

static	int	g_sig;
static	int	g_code;
static	int	g_scp;
static	int	g_eip;
static	int	g_esp;
static	int	g_eflags;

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

putx(n)
	int n;
{
	register int i;
	char	d[10];

	for (i = 0; i < 8; i++)
		d[i] = "0123456789abcdef"[(n >> ((7 - i) * 4)) & 0xf];
	write(1, d, 8);
}

/*
 * h3 -- the three-argument handler, exactly as 4.3BSD declares it.
 *
 * scp arrives as an int and is indexed as words.  Reading it through a
 * struct would be prettier and would also make this test agree with a
 * header rather than with the kernel; the indices above are the point.
 */
h3(sig, code, scp)
	int sig, code, scp;
{
	g_sig = sig;
	g_code = code;
	g_scp = scp;
	if (scp) {
		g_eip = ((int *)scp)[SC_EIP];
		g_esp = ((int *)scp)[SC_ESP];
		g_eflags = ((int *)scp)[SC_EFLAGS];
	}
}

/*
 * The illegal instruction, as bytes: UD2 (0f 0b) then a ret (c3).
 *
 * Executed through a function pointer, so the compiler cannot fold it away.
 * i386 without PAE has no execute permission bit, so a call into .data
 * runs -- which is how this test reaches vector 6 without an assembler.
 */
static char	badcode[] = { 0x0f, 0x0b, 0xc3 };

static	int	illpipe[2];

/*
 * h_ill -- the SIGILL handler for the forked child.
 *
 * It writes the code it was given to the parent and then exits: a handler
 * for a FAULT cannot simply return, because the faulting instruction is
 * still there and would fault again.  (That is true of any real machine; a
 * debugger normally fixes sc_eip first, which is what the third argument is
 * for.)
 */
h_ill(sig, code, scp)
	int sig, code, scp;
{
	int	v;

	v = code;
	write(illpipe[1], (char *)&v, sizeof (v));
	exit(0);
}

main()
{
	int	pid, st, v, r;

	/*
	 * THE RETURNING CASE.  A raised signal, so the handler can return
	 * and sigreturn can put the process back -- which is the half that
	 * would break silently if the frame offsets were wrong.
	 */
	g_sig = 0;
	g_code = 0;
	g_scp = 0;
	g_eip = 0;
	g_esp = 0;
	g_eflags = 0;
	if (signal(SIGUSR1, h3) == (int)-1) {
		put("SIGCTX BAD-SIGNAL\n");
		return (1);
	}
	kill(getpid(), SIGUSR1);

	put("SIGCTX SIG ");
	putn(g_sig);
	put(" CODE ");
	putn(g_code);
	put("\n");
	put("SIGCTX SCP ");
	putx(g_scp);
	put(" EIP ");
	putx(g_eip);
	put(" ESP ");
	putx(g_esp);
	put("\n");

	if (g_sig != SIGUSR1) {
		put("SIGCTX BUG-WRONG-SIGNAL\n");
		return (2);
	}
	if (g_scp == 0) {
		put("SIGCTX BUG-NO-SIGCONTEXT\n");
		return (3);
	}
	/*
	 * The image is linked at TEXTBASE and the user window runs from
	 * there to WINDOWTOP (USER_VA + USER_SZ, from machine/vmparam.h),
	 * so a real eip is in the low part of that range and a garbage one
	 * almost certainly is not.
	 *
	 * The upper bound was 0x2100000 while the window was 1MB.  It is
	 * written from the window's real size now, because a stale literal
	 * turns "is this register real" into "is the window still 1MB".
	 */
	if (g_eip < TEXTBASE || g_eip > TEXTBASE + 0x10000) {
		put("SIGCTX BUG-EIP-NOT-TEXT\n");
		return (4);
	}
	if (g_esp < TEXTBASE || g_esp > WINDOWTOP) {
		put("SIGCTX BUG-ESP-NOT-STACK\n");
		return (5);
	}
	/*
	 * sc_eflags with IF clear would mean the flags word was read from a
	 * word that is not the flags word.  User code runs with interrupts
	 * enabled; that is what PSL_I is.
	 */
	if ((g_eflags & 0x200) == 0) {
		put("SIGCTX BUG-EFLAGS-NO-IF\n");
		return (6);
	}
	/*
	 * Reaching here at all is the other half: the handler returned and
	 * sigreturn resumed this process after the kill(2), not somewhere
	 * else.  A frame-layout mismatch would not get here.
	 */
	put("SIGCTX RESUMED\n");

	/*
	 * THE CODE CASE.  A real trap of a signal that carries u.u_code.
	 */
	if (pipe(illpipe) < 0) {
		put("SIGCTX PIPEFAIL\n");
		return (7);
	}
	pid = fork();
	if (pid < 0) {
		put("SIGCTX FORKFAIL\n");
		return (8);
	}
	if (pid == 0) {
		if (signal(SIGILL, h_ill) == (int)-1)
			exit(9);
		((int (*)())badcode)();
		/* NOTREACHED: UD2 does not return. */
		exit(10);
	}
	v = -1;
	r = read(illpipe[0], (char *)&v, sizeof (v));
	put("SIGCTX ILLCODE ");
	putn(v);
	put(" READ ");
	putn(r);
	put("\n");
	if (wait(&st) != pid) {
		put("SIGCTX BUG-ILL-WAIT\n");
		return (11);
	}
	if (r != sizeof (v)) {
		put("SIGCTX BUG-ILL-NO-CODE\n");
		return (12);
	}
	/*
	 * T_RESOPFLT -- 2 -- is the code for an invalid opcode.
	 *
	 * Not 6, which is the INTEL vector: 4.3BSD's sf_code is a T_* value
	 * in the VAX's numbering, and signal.h derives ILL_RESOP_FAULT from
	 * that same constant, so a handler comparing against it must be given
	 * the T_* number.  The kernel translates; this is the check that it
	 * translates rather than passing the vector through.
	 *
	 * Zero here would mean sendsig() did not consult u.u_code at all,
	 * which is exactly the defect this covers.
	 */
	if (v != T_RESOPFLT_CODE) {
		put("SIGCTX BUG-CODE-NOT-TRAPCODE\n");
		return (13);
	}

	put("SIGCTX DONE\n");
	return (0);
}
