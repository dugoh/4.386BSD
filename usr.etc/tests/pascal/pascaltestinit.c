/*
 * pascaltestinit -- run the Berkeley Pascal tstpx suite as /etc/init.
 *
 *	The same shape as fcvsinit: announce a start marker and hand the
 *	console to /bin/sh on a script the stage placed on the medium.  The
 *	script is /ptst.run and the packed suite is /ptst.tar, both from
 *	postcommit.sh's boot_pascalsuite.
 *
 *	No shell function, no copying here: the script untars into /tmp
 *	itself and runs every program through the INSTALLED /usr/ucb/pi,
 *	/usr/lib/px_header and /usr/ucb/px.
 */

char	*shargv[] = { "/bin/sh", "/ptst.run", 0 };

say(s)
	char *s;
{
	int n;

	for (n = 0; s[n]; n++)
		;
	(void)write(1, s, n);
}

main()
{
	say("PTST-START\n");
	execv("/bin/sh", shargv);
	say("PTST-EXEC-FAILED\n");
	return (1);
}
