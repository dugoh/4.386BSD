/*
 * fpucore -- does adb's $f show a core's x87 control word?
 *
 *	The kernel saves 108 bytes of fnsave image in u_fpsave, and the core
 *	contains struct user whole.  adb's $f reads that image; this checks
 *	that it reads the RIGHT bytes.
 *
 *	The program sets round-toward-zero (0x0f7f), then crashes, so the core
 *	carries that control word.  The measurement is adb's output against a
 *	value this program never tells the shell: if $f prints 0f7f, it read
 *	the process's own saved state; if it prints 037f, it read the default
 *	-- which is what a core written before fpu_flush() would contain.
 */

#include <stdio.h>

extern	void	fpu_setcw();
extern	int	creat();
extern	int	write();
extern	int	close();
extern	int	execl();
extern	int	fork();
extern	int	wait();
extern	int	chdir();
extern	void	exit();

int	cw;
int	touched;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

main()
{
	int pid, st, fd;
	double d;

	put("FPUCORE START\n");

	if (chdir("/tmp") < 0) {
		put("FPUCORE BUG-CHDIR\n");
		exit(1);
	}
	/*
	 *	Clear children from before this program ran: the boot self-test
	 *	leaves init with a reapable child, and wait() would take that.
	 */
	for (;;) {
		int d2 = 0;

		if (wait(&d2) < 0)
			break;
	}

	pid = fork();
	if (pid < 0) {
		put("FPUCORE BUG-FORK\n");
		exit(1);
	}
	if (pid == 0) {
		/*
		 *	The control word, set through the x87 itself, and a
		 *	float operation so the state is live rather than merely
		 *	stored -- the kernel flushes it at the crash.
		 */
		cw = 0x0f7f;
		fpu_setcw(&cw);
		d = 1.0;
		d = d / 3.0;
		touched = (int)d;
		*(int *)0 = touched;	/* SIGSEGV: the core this is about */
		exit(2);
	}
	st = 0;
	if (wait(&st) != pid) {
		put("FPUCORE BUG-WAIT\n");
		exit(1);
	}
	if ((st & 0x7f) != 11) {
		put("FPUCORE BUG-NOT-SIGSEGV\n");
		exit(1);
	}
	put("FPUCORE CORED\n");

	fd = creat("/tmp/fpucmd", 0644);
	if (fd >= 0) {
		(void) write(fd, "$f\n", 3);
		(void) close(fd);
	}
	execl("/bin/sh", "sh", "-c",
	    "cd /tmp && echo FPUCORE-ADB; /bin/adb /etc/init core < fpucmd; echo FPUCORE-DONE",
	    (char *)0);
	put("FPUCORE BUG-EXEC\n");
	exit(1);
}
