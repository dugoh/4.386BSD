/*
 * ptracetest.c -- does ptrace work, end to end, from user mode?
 *
 * ptrace is the one kernel facility whose correctness cannot be shown from
 * inside the kernel: a debugger is a process that stops another process and
 * then reads and writes its state through a system call.  So this forks a
 * child, traces it, and walks the whole sequence a real debugger walks:
 *
 *	PT_TRACE_ME	the child declares itself traced
 *	wait		the parent is told when the child stops
 *	PT_READ_U	the child's registers, including its PC
 *	PT_READ_D	the child's memory
 *	PT_WRITE_D	a write the child can then see
 *	PT_STEP		one instruction, then stop again
 *	PT_CONTINUE	let it run
 *	wait		and reap the exit
 *
 * The stop after PT_TRACE_ME is produced with a signal, not by exec: 4.3BSD
 * stops a traced child for any signal, so kill(getpid(), SIGTRAP) is the
 * shortest way to hand control to the debugger without needing a second
 * program on the medium.
 *
 * IT ALSO TESTS SOMETHING THAT IS EASY TO GET WRONG.  A single-step trap
 * leaves the trap flag SET in the frame the CPU pushed, and the VAX does
 * not -- its hardware clears the T-bit as the trap is taken.  If the port
 * forgets to clear it, the child traps after every instruction for ever and
 * PT_CONTINUE never gets it running again: the second wait() would never
 * return.  PT_STEP followed by PT_CONTINUE and an exit is exactly the
 * sequence that catches it.
 */

/*
 * The register block indices, mirroring machine/reg.h.  Kept as literals
 * rather than included because this program is compiled against the guest's
 * headers, not the kernel's -- and because a drift here FAILS LOUDLY: the
 * only writable u-area offsets are the register block, so a wrong offset
 * comes back as EIO from PT_WRITE_U instead of corrupting the kernel.
 */
#define	PC	7
#define	PS	8

/*
 * struct pcb's layout up to the register array: pcb_ksp then pcb_cr3, two
 * ints.  See machine/pcb.h, which keeps pcb_ksp first on purpose because
 * locore.s indexes it at 0.
 */
#define	PCB_REGS	8
#define	OFF_PC		(PCB_REGS + PC * 4)

#define	PT_TRACE_ME	0
#define	PT_READ_I	1
#define	PT_READ_D	2
#define	PT_READ_U	3
#define	PT_WRITE_I	4
#define	PT_WRITE_D	5
#define	PT_WRITE_U	6
#define	PT_CONTINUE	7
#define	PT_KILL		8
#define	PT_STEP		9

#define	WSTOPPED	0177

extern	int ptrace();
extern	int fork();
extern	int wait();
extern	int kill();
extern	int getpid();
extern	int write();
extern	int exit();
extern	int errno;

/*
 * The word the child touches, so the parent has an address to read and
 * write.  A global, so both processes name it by the same virtual address:
 * they are the same image, loaded at the same place.
 */
int	shared;

/*
 * hitme -- a function the child calls, so the parent has an address in TEXT
 * that certainly executes.
 */
int	hitme_sink;

int
hitme(v)
	int v;
{
	hitme_sink = v;
	return (v + 1);
}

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
 * waitfor -- wait until THIS child reports, ignoring any other.
 *
 * 4.3BSD's wait() reaps whichever child changed state, and this program
 * runs as init -- which can already have a dead child left by the kernel's
 * own boot self-test.  Measured: a plain wait() returned pid 7 with status
 * 0 while this program's own child was pid 9, and the test failed for a
 * reason that had nothing to do with ptrace.
 *
 * The bound matters as much as the loop: a child that never reports must
 * fail the test rather than hang the boot, because a bootcheck timeout
 * prints no reason at all and a count does.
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
		put("PTRACETEST REAPED-OTHER ");
		putn(r);
		put("\n");
	}
	return (-1);
}

main()
{
	int pid, status, pc, w, r, orig, bpfd[2], bprd[2];
	int *bp_addr;

	pid = fork();
	if (pid < 0) {
		put("PTRACE-FORK-FAILED\n");
		return (1);
	}
	if (pid == 0) {
		/*
		 * The child.  Declare, then take a signal -- any signal, so
		 * that the parent gets control at a known point.
		 *
		 * The markers are not decoration.  If the parent reports that
		 * wait() did not return this child, the question is whether
		 * the child got as far as declaring itself traced -- and
		 * whether the declaration succeeded -- and there is no other
		 * way to know: the child is stopped or dead by then, and
		 * these two lines are the only evidence it produces.
		 */
		put("PTRACETEST CHILD-ALIVE\n");
		r = ptrace(PT_TRACE_ME, 0, 0, 0);
		put("PTRACETEST CHILD-TRACE ");
		putn(r);
		put("\n");
		kill(getpid(), 5);		/* SIGTRAP */
		/*
		 * When the parent continues us, execution resumes here.
		 * These two assignments are what the parent single-steps
		 * over, and what it reads back.
		 */
		shared = 7;
		exit(0);
	}

	/*
	 * The first stop.  A traced child that takes a signal stops, and
	 * wait() reports it as WSTOPPED rather than as a death.
	 *
	 * The raw values are printed before any judgement: a failure here is
	 * either "wait did not return this child" or "it returned it, but not
	 * as a stop", and those are different bugs.  Printing the numbers
	 * first means the log says which without another round.
	 */
	status = -1;
	errno = 0;
	r = waitfor(pid, &status);
	put("PTRACETEST PID ");
	putn(pid);
	put(" WAIT1 ");
	putn(r);
	put(" STATUS ");
	putn(status);
	put(" ERRNO ");
	putn(errno);
	put("\n");
	if (r != pid) {
		put("PTRACE-WAIT1-FAILED\n");
		return (2);
	}
	put("PTRACETEST STOP1 ");
	putn(status & 0xff);
	put(" sig ");
	putn((status >> 8) & 0xff);
	put("\n");
	if ((status & 0xff) != WSTOPPED) {
		put("PTRACE-NOT-STOPPED\n");
		return (3);
	}

	/*
	 * The child's registers.  PC must be a user address -- the image is
	 * linked at 0x2000000 and nothing else could be there -- which is
	 * what says the block being read is the tracee's and not the
	 * debugger's.
	 */
	pc = ptrace(PT_READ_U, pid, (int *)OFF_PC, 0);
	put("PTRACETEST PC ");
	putx(pc);
	put("\n");
	if (pc < 0x40000000) {
		put("PTRACE-BAD-PC\n");
		return (4);
	}

	/*
	 * The child's memory, before it has run the assignment.
	 */
	w = ptrace(PT_READ_D, pid, &shared, 0);
	put("PTRACETEST SHARED0 ");
	putn(w);
	put("\n");

	/*
	 * A write the child will later see.  It writes a value the child
	 * never assigns, so reading it back proves the write landed in the
	 * child rather than in this process.
	 */
	if (ptrace(PT_WRITE_D, pid, &shared, 99) < 0) {
		put("PTRACE-WRITE-FAILED\n");
		return (5);
	}
	w = ptrace(PT_READ_D, pid, &shared, 0);
	put("PTRACETEST SHARED1 ");
	putn(w);
	put("\n");
	if (w != 99) {
		put("PTRACE-WRITE-NOT-VISIBLE\n");
		return (6);
	}

	/*
	 * One instruction.  The child is sitting just after the return from
	 * kill(), so a step takes it into the assignment above.
	 */
	if (ptrace(PT_STEP, pid, (int *)1, 0) < 0) {
		put("PTRACE-STEP-FAILED\n");
		return (7);
	}
	if (waitfor(pid, &status) != pid) {
		put("PTRACE-WAIT2-FAILED\n");
		return (8);
	}
	put("PTRACETEST STOP2 ");
	putn(status & 0xff);
	put(" sig ");
	putn((status >> 8) & 0xff);
	put("\n");
	if ((status & 0xff) != WSTOPPED) {
		put("PTRACE-STEP-NO-STOP\n");
		return (9);
	}
	/*
	 * The step's trap must carry SIGTRAP.  Vector 1 (#DB) is what the
	 * trap flag raises, and trap() has to turn that into SIGTRAP rather
	 * than a segmentation violation.
	 */
	if (((status >> 8) & 0xff) != 5) {
		put("PTRACE-STEP-WRONG-SIGNAL\n");
		return (10);
	}

	/*
	 * Let it finish.  If the trap flag were still set -- the mistake
	 * described at the top of this file -- this wait() would never
	 * return and the gate would time out instead of failing with a
	 * message, which is worse.  It is here for that reason.
	 */
	if (ptrace(PT_CONTINUE, pid, (int *)1, 0) < 0) {
		put("PTRACE-CONTINUE-FAILED\n");
		return (11);
	}
	if (waitfor(pid, &status) != pid) {
		put("PTRACE-WAIT3-FAILED\n");
		return (12);
	}
	put("PTRACETEST EXIT ");
	putn(status & 0xff);
	put("\n");
	/*
	 * A normal exit, not a stop.  4.3BSD encodes the status as a signal
	 * in the low byte and the exit code above it, so a process that
	 * exits 0 reports exactly 0 -- which is the one value this test can
	 * assert without also asserting a bit layout it does not control.
	 */
	if (status != 0) {
		put("PTRACE-BAD-EXIT\n");
		return (13);
	}

	/*
	 * And the parent's own copy of `shared' must still be untouched.
	 *
	 *	The two processes are the same image at the same address, and
	 *	that is exactly what makes this worth checking: PT_WRITE_D put
	 *	99 into the CHILD's word, and the child then wrote 7 into its
	 *	own.  Neither can reach this one.  A ptrace that wrote into the
	 *	caller's address space -- easy to get wrong if the write is
	 *	done from the parent's context by mistake -- would show up
	 *	here as 99 or 7 instead of 0.
	 */
	w = shared;
	put("PTRACETEST CALLER-COPY ");
	putn(w);
	put("\n");
	if (w != 0) {
		put("PTRACE-WROTE-INTO-CALLER\n");
		return (14);
	}

	/*
	 * A BREAKPOINT IN TEXT -- adb's whole run model, and the one thing
	 * that could not be done before PT_WRITE_I learned to make a text
	 * page private.
	 */
	if (pipe(bpfd) < 0 || pipe(bprd) < 0) {
		put("PTRACE-BP-PIPEFAIL\n");
		return (15);
	}
	pid = fork();
	if (pid < 0) {
		put("PTRACE-FORKFAIL2\n");
		return (16);
	}
	if (pid == 0) {
		char	c;

		/* Declare before the parent signals: an untraced SIGTRAP kills. */
		ptrace(PT_TRACE_ME, 0, 0, 0);
		c = 'R';
		(void) write(bprd[1], &c, 1);
		close(bpfd[1]);
		(void) read(bpfd[0], &c, 1);
		hitme(7);
		exit(0);
	}
	close(bprd[1]);
	{
		char	c;

		if (read(bprd[0], &c, 1) != 1) {
			put("PTRACE-BP-NO-READY\n");
			return (17);
		}
	}
	if (kill(pid, 5) < 0 || waitfor(pid, &status) != pid) {
		put("PTRACE-BP-PREP-FAILED\n");
		return (18);
	}
	if ((status & 0xff) != WSTOPPED) {
		put("PTRACE-BP-PREP-NOT-STOPPED ");
		putn(status);
		put("\n");
		return (19);
	}
	bp_addr = (int *)(int)hitme;
	orig = ptrace(PT_READ_I, pid, bp_addr, 0);
	put("PTRACETEST BP-ORIG ");
	putx(orig);
	put("\n");
	if (orig < 0) {
		put("PTRACE-BP-READ-FAILED\n");
		return (20);
	}
	if (ptrace(PT_WRITE_I, pid, bp_addr, (orig & ~0xff) | 0xcc) < 0) {
		put("PTRACE-BP-WRITE-FAILED\n");
		return (21);
	}
	w = ptrace(PT_READ_I, pid, bp_addr, 0);
	put("PTRACETEST BP-NOW ");
	putx(w);
	put("\n");
	if ((w & 0xff) != 0xcc) {
		put("PTRACE-BP-NOT-PLANTED\n");
		return (22);
	}
	if (ptrace(PT_CONTINUE, pid, (int *)1, 0) < 0) {
		put("PTRACE-BP-CONT-FAILED\n");
		return (23);
	}
	(void) close(bpfd[1]);		/* let it past the read */
	if (waitfor(pid, &status) != pid) {
		put("PTRACE-BP-NO-STOP\n");
		return (24);
	}
	put("PTRACETEST BP-STOP ");
	putn(status & 0xff);
	put(" sig ");
	putn((status >> 8) & 0xff);
	put("\n");
	if ((status & 0xff) != WSTOPPED || ((status >> 8) & 0xff) != 5) {
		w = ptrace(PT_READ_U, pid, (int *)(8 + 7 * 4), 0);
		put("PTRACETEST BP-PC ");
		putx(w);
		put("\n");
		put("PTRACE-BP-WRONG-STOP\n");
		return (25);
	}
	if (ptrace(PT_WRITE_I, pid, bp_addr, orig) < 0) {
		put("PTRACE-BP-RESTORE-FAILED\n");
		return (26);
	}
	(void) ptrace(PT_KILL, pid, 0, 0);
	(void) waitfor(pid, &status);

	put("PTRACETEST DONE\n");
	return (0);
}
