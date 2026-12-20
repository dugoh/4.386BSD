/*
 * trusstest.c -- the program truss(1) is asked to report on.
 *
 *	It exists so that the gate can assert a trace, and it is written to
 *	be TRACEABLE rather than useful: a known set of calls in a known
 *	order, ending in a known exit status.  Two runs:
 *
 *	  no argument	open("/etc/motd"), close it, write to fd 1, exit 7
 *	  'e'		open a name that cannot exist, exit 3
 *
 *	The second is the error path.  truss reports a failed call as
 *	Err#<n>, and the carry-flag convention it reads that from is worth
 *	a test of its own: a tracer that got it backwards would print every
 *	failure as a success with a large return value, which looks like a
 *	working trace.
 */

main(argc, argv)
	int argc;
	char **argv;
{
	register int fd;
	register char *msg;

	msg = "trusstest\n";		/* ten characters, counted below */
	if (argc > 1 && argv[1][0] == 'e') {
		fd = open("/no/such/file", 0);
		if (fd >= 0)
			(void)close(fd);
		return (3);
	}
	fd = open("/etc/motd", 0);
	if (fd >= 0)
		(void)close(fd);
	(void)write(1, msg, 10);
	return (7);
}
