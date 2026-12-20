/*
 * zorkinit -- run mainframe ZORK as /etc/init, so the boot stage can play it.
 *
 *	DORMANT.  Nothing here runs unless ./postcommit.sh zork is asked for;
 *	see vax386/ZORK.md.
 *
 *	THIS PROGRAM DOES ALMOST NOTHING, which is the point.  The game is
 *	built by the port's own f77 during the VAX build stage and arrives on
 *	the boot medium at /zork/dungeon with its text base beside it.  The
 *	game opens that text base by a RELATIVE name, so all that is needed is
 *	to run it from the directory holding it -- which is what /zork/run
 *	does, and this program hands the console to that script.
 *
 *	An earlier version of this file copied the data to an absolute path
 *	and built the directories for it, because upstream opens one.  The
 *	build now rewrites the path to a bare name instead, so the copy, the
 *	mkdir chain and the byte counting are all gone.  Measured: the same
 *	game, one less moving part.
 *
 *	WHY NOT BOOT THE SCRIPT ITSELF.  A `#!` script as /etc/init would work --
 *	but it would also make the first thing tested whether this kernel's
 *	exec handles `#!', and a failure there would read as a Zork failure.
 *	One variable at a time: fcvsinit has already proved a program can exec
 *	/bin/sh and be replaced by it, and this copies that shape.
 *
 *	THE MARKERS.  ZORK-START before the exec; the script prints ZORK-END.
 *	Without the pair a stage that died in the middle would be
 *	indistinguishable from one still working.
 */

char	*shargv[] = { "/bin/sh", "/zork/run", 0 };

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
	int fd;

	say("ZORK-START\n");

	/*
	 *	Say whether the game and its data actually arrived, and say it
	 *	in a word.  A boot stage that reports "did not start" with
	 *	nothing else sends the reader to the game, which is usually the
	 *	wrong place: the build succeeded and the medium was wrong.
	 */
	fd = open("/zork/dungeon", 0);
	if (fd < 0) {
		say("ZORK-NO-BINARY\n");
		say("ZORK-END\n");
		return (1);
	}
	(void)close(fd);
	fd = open("/zork/dindx.dat", 0);
	if (fd < 0) {
		say("ZORK-NO-DATA\n");
		say("ZORK-END\n");
		return (1);
	}
	(void)close(fd);
	say("ZORK-STAGED\n");

	execv("/bin/sh", shargv);
	say("ZORK-EXEC-FAILED\n");
	say("ZORK-END\n");
	return (1);
}
