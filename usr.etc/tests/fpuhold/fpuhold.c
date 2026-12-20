/*
 * fpuhold -- do values held in the x87 stack survive a clock tick?
 *
 *	The port switches the FPU lazily.  CR0.TS is set at every context
 *	switch, the first x87 instruction then takes #NM, and fpu_nm()
 *	restores the process's 108 saved bytes from u_fpsave.  Between two
 *	switches the FPU registers ARE the process's live state and nothing
 *	saves them.
 *
 *	The clock, however, runs kernel code that uses the x87 itself:
 *	schedcpu() computes `double ccpu1 = (1.0 - ccpu)/hz` and then
 *	`p->p_pctcpu = ccpu*p->p_pctcpu + ccpu1*p->p_cpticks`, and its helper
 *	updatepri() computes `float scale`.  schedcpu re-arms itself from
 *	hardclock once a second, so it runs on whatever process is current.
 *	After this process has touched the FPU, TS is clear -- that is what
 *	fpu_nm() does -- so no #NM fires when the tick interrupts it.
 *
 *	The measurement: fill the x87 stack, spin in USER mode for more than
 *	two seconds, read it back, compare bit for bit.
 *
 *	WHY THE STACK IS FILLED COMPLETELY, WHICH IS A MEASUREMENT.  The
 *	first version of this test loaded six of the eight registers and
 *	PASSED on the buggy kernel.  The reason is worth recording: pcc
 *	compiles a double multiply with a MEMORY operand (`fmull cone'), so
 *	schedcpu's expressions never exceed a depth of two rather than the
 *	three a push/pair reading of the C would suggest.  Six values plus
 *	two pushes is exactly eight, so nothing was lost and the test proved
 *	nothing.  With all eight loaded, the first push overwrites the
 *	bottom register and the loss is immediate and visible.
 *
 *	WHY NO TOLERANCE.  The values are exact binary fractions, so a
 *	correct machine returns them bit for bit.  Nothing here is rounded,
 *	summed or compared approximately.
 *
 *	WHY THE SPIN IS CHUNKED.  Something has to report how much time
 *	passed, and time(2) is the cheapest thing that can.  It is called
 *	only BETWEEN chunks and never inside one, so every chunk is a
 *	stretch of pure user-mode execution with the FPU live -- which is the
 *	thing under test.  If two seconds cannot be reached the test says
 *	TOO-SHORT and fails rather than passing by accident.
 */

#include <stdio.h>

extern	void	fpuload();	/* fpuhold.s: fill the stack */
extern	void	fpuspin();	/* fpuhold.s: burn iterations, touch nothing */
extern	void	fpuget();	/* fpuhold.s: pop it all into the globals */
extern	long	time();
extern	void	exit();

double	fpout0, fpout1, fpout2, fpout3;
double	fpout4, fpout5, fpout6, fpout7;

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
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n <= 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

/*
 * same -- bit for bit, through integers.
 *
 *	Comparing the two doubles directly would work, but it puts the
 *	comparison itself in the FPU, and this test is about the FPU.  Two
 *	32-bit words say the same thing without touching an x87 register.
 */
int
same(p, w)
	double *p, *w;
{
	register long *a, *b;

	a = (long *)p;
	b = (long *)w;
	return (a[0] == b[0] && a[1] == b[1]);
}

report(name, got, want)
	char *name;
	double *got, *want;
{

	put("FPUHOLD ");
	put(name);
	put(" ");
	if (same(got, want))
		put("ok\n");
	else
		put("BAD\n");
	(void)want;
}

main()
{
	double want0, want1, want2, want3;
	double want4, want5, want6, want7;
	long t0, t1, el;
	int bad, chunks;

	want0 = 128.5;
	want1 = 64.5;
	want2 = 32.5;
	want3 = 16.5;
	want4 = 8.5;
	want5 = 4.5;
	want6 = 2.5;
	want7 = 1.5;

	put("FPUHOLD START\n");

	fpuload();
	t0 = time((long *)0);
	t1 = t0;
	/*
	 *	The budget is 16 chunks of 100M iterations, measured: this
	 *	guest burns about 400M iterations a second, so eight chunks of
	 *	50M were one second and the run stopped as TOO-SHORT before a
	 *	second tick could land.
	 */
	for (chunks = 0; chunks < 16; chunks++) {
		fpuspin(100000000L);
		t1 = time((long *)0);
		if (t1 - t0 >= 2)
			break;
	}
	el = t1 - t0;
	fpuget();

	put("FPUHOLD ELAPSED ");
	putn(el);
	put("\n");
	if (el < 2) {
		put("FPUHOLD TOO-SHORT\n");
		put("FPUHOLD DONE\n");
		exit(1);
	}

	bad = 0;
	if (!same(&fpout0, &want0)) bad++;
	if (!same(&fpout1, &want1)) bad++;
	if (!same(&fpout2, &want2)) bad++;
	if (!same(&fpout3, &want3)) bad++;
	if (!same(&fpout4, &want4)) bad++;
	if (!same(&fpout5, &want5)) bad++;
	if (!same(&fpout6, &want6)) bad++;
	if (!same(&fpout7, &want7)) bad++;

	report("R0", &fpout0, &want0);
	report("R1", &fpout1, &want1);
	report("R2", &fpout2, &want2);
	report("R3", &fpout3, &want3);
	report("R4", &fpout4, &want4);
	report("R5", &fpout5, &want5);
	report("R6", &fpout6, &want6);
	report("R7", &fpout7, &want7);

	put("FPUHOLD RESULT ");
	put(bad ? "corrupt\n" : "ok\n");
	put("FPUHOLD DONE\n");
	exit(bad ? 1 : 0);
}
