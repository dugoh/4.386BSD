/*
 * orphan -- does an orphaned grandchild come back to init?
 *
 *	4.3BSD hands a dying process's children to init (kern_exit.c:146),
 *	which is the only process guaranteed to be sitting in wait() for
 *	them.  The port used to hand them to process 0, the kernel's own,
 *	because the machine ran a single-user console shell and an orphan
 *	reparented to init was never reaped -- its slot stayed a zombie for
 *	ever.  That reason expired when init started running /etc/ttys in
 *	multi-user mode, so the handoff is back and this is what proves it.
 *
 *	Run as /etc/init, which is process 1, so a grandchild's ppid says the
 *	answer directly:
 *
 *	    0	still reparented to the kernel's idle process
 *	    1	reparented to init, which is what upstream does
 *
 *	And the second half is the reason it matters: init must be able to
 *	REAP a child it never forked.  If wait() will not return it, the
 *	zombie is permanent -- one slot of the process table per orphan,
 *	which is the leak that made this code get reverted once already.
 */

extern	int	write();
extern	int	fork();
extern	int	wait();
extern	int	getpid();
extern	int	getppid();
extern	int	sleep();
extern	void	exit();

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

main()
{
	int c, g, st;

	put("ORPHAN START pid ");
	putn(getpid());
	put(" ppid ");
	putn(getppid());
	put("\n");

	/*
	 *	Three generations: this process forks C, C forks G, C dies.
	 *	G is then an orphan, and where it goes is the whole question.
	 *
	 *	Note the limit this program cannot get past: this runs as
	 *	/etc/init, which in a stage boot is a CHILD of process 1, not
	 *	process 1 itself.  So the orphan is reparented to process 1
	 *	either way, and what is observable here is G's ppid -- 1 for
	 *	upstream's handoff, 0 for the kernel's idle process.  Whether
	 *	init then REAPS it is checked where init is a real reaper: the
	 *	login boot, where init runs multiple() in wait().
	 */
	c = fork();
	if (c == 0) {
		g = fork();
		if (g == 0) {
			sleep(2);
			put("ORPHAN GRANDCHILD ppid ");
			putn(getppid());
			put("\n");
			if (getppid() == 1)
				put("ORPHAN GRANDCHILD REPARENTED\n");
			else if (getppid() == 0)
				put("ORPHAN GRANDCHILD LEFTWITH-KERNEL\n");
			else
				put("ORPHAN GRANDCHILD OTHER-PARENT\n");
			exit(0);
		}
		put("ORPHAN CHILD forked grandchild ");
		putn(g);
		put(", exiting\n");
		exit(0);
	}

	/*
	 *	Reap the child, which is ours.  The grandchild is not, and
	 *	never will be again.
	 */
	st = 0;
	if (wait(&st) < 0) {
		put("ORPHAN BUG-NO-CHILD\n");
		exit(1);
	}
	put("ORPHAN REAPED CHILD\n");

	/*
	 *	Let the grandchild report before this process leaves: the
	 *	stage ends when the console says ORPHAN DONE.
	 */
	sleep(3);
	put("ORPHAN DONE\n");
	exit(0);
}
