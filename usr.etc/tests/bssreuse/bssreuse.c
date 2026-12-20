/*
 * bssreuse -- dirty the physical pages a new image will be given, then
 * exec something that reports whether its BSS is still zero.
 *
 *	A BSS that is not zeroed is invisible on a machine that has just
 *	booted: every page in the pool reads as zero because nothing has
 *	written to it yet.  It shows up only when the page being handed out
 *	is one somebody used and gave back, which is what exec does to the
 *	image it replaces.
 *
 *	So this fills 64KB of its own memory with 0xa5 -- that is the "last
 *	owner's contents" -- and then execs bssprobe, whose image will be
 *	built out of whatever the window released.  A byte of 0xa5 in
 *	bssprobe's BSS is the bug, and the count says how far it spreads.
 */

extern	int	write();
extern	int	execl();
extern	void	exit();

char	dirty[65536];		/* our own BSS, filled and then given back */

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
	register unsigned i;

	put("BSSREUSE START\n");
	for (i = 0; i < sizeof(dirty); i++)
		dirty[i] = (char)0xa5;
	put("BSSREUSE DIRTIED ");
	put("65536\n");
	put("BSSREUSE EXEC\n");
	execl("/bin/bssprobe", "bssprobe", (char *)0);
	put("BSSREUSE EXEC-FAILED\n");
	exit(1);
}
