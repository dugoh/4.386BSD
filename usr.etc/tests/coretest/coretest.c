/*
 * coretest.c -- does a fatal signal leave a core file behind?
 *
 * adb's postmortem half is `adb program core', and until this existed there
 * was nothing to open: a fatal signal just called exit(sig).  The file's
 * layout is upstream's, so it is worth checking the parts that make it
 * readable rather than merely present:
 *
 *	size	the u area, then data, then stack
 *	head	`struct user', whose register block adb reads first
 *	regs	pc, esp and the general registers, non-zero and sane
 *
 * The program forks a child that raises SIGSEGV deliberately (a null
 * pointer), sets RLIMIT_CORE first so the check does not depend on the
 * default, and then reads back the file the child left.
 *
 * The child must not be the one doing the reading: a process that dumps core
 * is dead.
 */

#define	SIGSEGV		11
#define	RLIMIT_CORE	4

#define	SIG_DFL		0

/*
 * struct rlimit, from sys/h/resource.h: two ints.
 */
struct rlimit {
	int	rlim_cur;
	int	rlim_max;
};

/*
 * Where the register block sits in struct user, and how far into it PC, PS
 * and ESP are.  From sys/h/user.h and machine/pcb.h: struct user begins with
 * `struct pcb u_pcb', and struct pcb begins with pcb_ksp, pcb_cr3, then
 * pcb_reg[NIPCREG].  PC is index 7, PS 8, ESP 9 of that array.
 */
/*
 * The window, from machine/vmparam.h: USER_VA is where an image is linked,
 * USER_SZ is how much address space the process has.
 */
#define	TEXTBASE	0x40000000	/* USRTEXT / USER_VA */
#define	WINDOWTOP	0x40800000	/* USER_VA + USER_SZ: at 1GB */
#define	NBPG		4096

#define	OFF_PCB_REGS	8
#define	OFF_PC		(OFF_PCB_REGS + 7 * 4)
#define	OFF_PS		(OFF_PCB_REGS + 8 * 4)
#define	OFF_ESP		(OFF_PCB_REGS + 9 * 4)

extern	int fork();
extern	int wait();
extern	int setrlimit();
extern	int getrlimit();
extern	int open();
extern	int read();
extern	int close();
extern	int unlink();
extern	int getpid();
extern	int write();
extern	int exit();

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
 * worth -- the address of a word whose contents the child changes and the
 * parent can still read in the core.  A global so both name it the same way.
 */
int	worth;

main()
{
	struct rlimit rl;
	int pid, st, fd, n, v, sz;
	int	*w;

	/*
	 * A dump limit big enough that the file is written.  The default on a
	 * fresh system is 0, which means "no core" -- upstream's `>=' test.
	 */
	/*
	 * RLIM_INFINITY, not a round number.  core() sizes the dump as
	 * sizeof(u) + data + stack and refuses with `>=' -- and `data' and
	 * `stack' are CLICKS taken from the process, which on this machine
	 * can be a large fraction of the 1 MB window.  The first version of
	 * this test asked for 1 MB and got no dump at all for that reason;
	 * WAIT reported plain SIGSEGV with no core bit.
	 */
	rl.rlim_cur = 0x7fffffff;
	rl.rlim_max = 0x7fffffff;
	if (setrlimit(RLIMIT_CORE, &rl) < 0) {
		put("CORETEST BAD-SETRLIMIT\n");
		return (1);
	}
	/*
	 * Read it back: "the limit is what I asked for" is a fact worth
	 * printing when the next thing to fail may be the limit.
	 */
	rl.rlim_cur = 0;
	(void) getrlimit(RLIMIT_CORE, &rl);
	put("CORETEST LIMIT ");
	putn(rl.rlim_cur);
	put("\n");
	(void) unlink("core");

	worth = 0x1234;

	pid = fork();
	if (pid < 0) {
		put("CORETEST FORKFAIL\n");
		return (2);
	}
	if (pid == 0) {
		/*
		 * A SEQUENCE that the child executes, so the pc in the core
		 * is inside text and not somewhere impossible.  Then a null
		 * pointer write: a page fault on address 0, which
		 * pmap_fault() declines, so SIGSEGV with a core.
		 */
		worth = 0x5678;
		*(int *)0 = 1;
		exit(3);		/* NOTREACHED */
	}
	/*
	 * Wait for THIS child.  init can already have a dead child behind it --
	 * the boot's kernel self-test leaves one -- and a plain wait() reaps
	 * whatever is ready first.  Measured: the first version of this test
	 * reported WAITFAIL for exactly that reason, and the kernel was fine.
	 * Bounded, because a child that never reports must say so rather than
	 * hang the boot.
	 */
	{
		register int i, r;

		r = -1;
		for (i = 0; i < 20; i++) {
			r = wait(&st);
			if (r == pid || r < 0)
				break;
			put("CORETEST REAPED-OTHER ");
			putn(r);
			put("\n");
		}
		if (r != pid) {
			put("CORETEST WAITFAIL ");
			putn(r);
			put("\n");
			return (4);
		}
	}
	put("CORETEST STATUS ");
	putx(st);
	put("\n");
	/*
	 * A death status is the raw code, not a shifted one: the kernel's
	 * exit(rv) puts rv straight into p_xstat and wait returns it, and
	 * sendsig() has already added 0200 when a core was written.  So a
	 * SIGSEGV with a dump is 11 + 0200 = 139, low byte 0x8b -- whose bit
	 * 7 is w_coredump and whose low 7 bits are w_termsig, which is exactly
	 * what <sys/wait.h>'s WIFSIGNALED() and WCOREDUMP() read.
	 *
	 * The first version of this test expected (sig << 8), which is the
	 * encoding for a STOPPED child and not for a dead one, and reported a
	 * working core dump as a missing one.
	 */
	if (st != (SIGSEGV + 0200)) {
		put("CORETEST BUG-NO-CORE-STATUS\n");
		return (5);
	}
	put("CORETEST COREDUMP\n");

	fd = open("core", 0);
	put("CORETEST OPEN ");
	putn(fd);
	put("\n");
	if (fd < 0) {
		put("CORETEST BUG-NO-FILE\n");
		return (6);
	}
	sz = 0;
	{
		char	buf[512];

		while ((n = read(fd, buf, sizeof (buf))) > 0 && sz < 4000000)
			sz += n;
	}
	put("CORETEST SIZE ");
	putn(sz);
	put("\n");
	/*
	 * The smallest possible dump is the u area alone.  Anything smaller
	 * is not a core at all.
	 */
	if (sz < 1024) {
		put("CORETEST BUG-TOO-SMALL\n");
		return (7);
	}

	/*
	 * The register block.  adb reads the pc first: it has to be inside
	 * the image or there is nothing to disassemble.
	 */
	close(fd);
	fd = open("core", 0);
	if (fd < 0)
		return (8);
	{
		char	ub[4096];

		n = read(fd, ub, sizeof (ub));
		if (n < OFF_ESP + 4) {
			put("CORETEST BUG-SHORT-U\n");
			return (9);
		}
		v = *(int *)(ub + OFF_PC);
		put("CORETEST PC ");
		putx(v);
		put("\n");
		/*
		 *	The image is linked at TEXTBASE, so a real pc is in
		 *	the low part of the window and a garbage one almost
		 *	certainly is not.  One page of slack: the record holds
		 *	the pc of the instruction that faulted.
		 *
		 *	WINDOWTOP comes from machine/vmparam.h's USER_VA +
		 *	USER_SZ.  It was hard-coded at 0x2100000 when the
		 *	window was 1MB, and it silently became a test of the
		 *	old window rather than of the register.
		 */
		if (v < TEXTBASE || v > TEXTBASE + 0x10000) {
			put("CORETEST BUG-PC-NOT-TEXT\n");
			return (10);
		}
		v = *(int *)(ub + OFF_ESP);
		put("CORETEST ESP ");
		putx(v);
		put("\n");
		if (v < TEXTBASE || v > WINDOWTOP) {
			put("CORETEST BUG-ESP-NOT-STACK\n");
			return (11);
		}
		v = *(int *)(ub + OFF_PS);
		put("CORETEST PS ");
		putx(v);
		put("\n");
		if (v == 0) {
			put("CORETEST BUG-PS-ZERO\n");
			return (12);
		}
	}
	close(fd);

	/*
	 * And the DATA, which is the part that makes a core worth reading:
	 * the child set `worth' to 0x5678 just before it faulted, and the
	 * parent's own copy is still 0x1234.  Finding 0x5678 in the file
	 * proves the data segment was dumped and not re-read from the parent.
	 */
	fd = open("core", 0);
	if (fd < 0)
		return (13);
	{
		char	buf[1024];
		int	off, found, addr;

		addr = (int)&worth;
		off = 0;
		found = 0;
		while ((n = read(fd, buf, sizeof (buf))) > 0) {
			register int i;

			for (i = 0; i + 4 <= n; i++) {
				w = (int *)(buf + i);
				if (*w == 0x5678) {
					found = 1;
					break;
				}
			}
			if (found)
				break;
			off += n;
			if (off > 4000000)
				break;
		}
		put("CORETEST DATA-5678 ");
		putn(found);
		put(" AT ");
		putx(addr);
		put("\n");
		if (!found) {
			put("CORETEST BUG-DATA-NOT-DUMPED\n");
			close(fd);
			return (14);
		}
	}
	close(fd);
	(void) unlink("core");

	put("CORETEST DONE\n");
	return (0);
}
