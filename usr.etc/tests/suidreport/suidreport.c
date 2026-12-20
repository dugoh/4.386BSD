/*
 * suidreport -- say what user and effective user this process is running as.
 *
 *	Three lines of evidence, and nothing else.  The kernel is what is
 *	under test, so this program must not have an opinion: it prints, and
 *	the gate decides.
 *
 *	It is reached three ways, and the difference between them is the
 *	whole point:
 *
 *	  /usr/bin/suidreport            run directly by root   -> 0, 0
 *	  /usr/bin/suidlocked   (4755)   exec'd by uid 1        -> 1, 0
 *	  /usr/bin/suidscript   (4755)   a #! script, uid 1     -> 1, 1
 *
 *	The second line is exec() applying S_ISUID.  The third is exec()
 *	REFUSING to, because 4.3BSD resets uid and gid when it follows a
 *	`#!' line -- a 4755 script whose interpreter ran as root would be a
 *	privilege escalation for anyone who can write in a setuid directory.
 *
 *	It writes with write(2) rather than stdio: the exit path of a
 *	setuid program is exactly where a buffered stream can be lost, and
 *	this program's job is to be believed.
 */

extern	int	getuid();
extern	int	geteuid();
extern	int	write();
extern	void	exit();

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

	put("SUIDREPORT UID ");
	putnum(getuid());
	put(" EUID ");
	putnum(geteuid());
	put("\n");
	/*
	 *	The EXIT STATUS is the machine-checkable answer, and the reason
	 *	it exists: the printed line cannot be attributed to a case.
	 *
	 *	The test needs to know which of two execs produced which ids,
	 *	and the obvious way -- have the child print a label before
	 *	exec'ing -- does not survive this compiler: pcc dropped the
	 *	label from the child branch twice, in two different shapes.
	 *	The parent knows which case it is running, so the parent
	 *	prints the label, and this exit status is what it prints
	 *	beside it.
	 *
	 *	0 means euid-root; 1 means not.  Under 4.3BSD's wait status
	 *	convention those arrive as 0 and 256.
	 */
	exit(geteuid() == 0 ? 0 : 1);
}
