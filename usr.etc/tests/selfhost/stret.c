/*
 * stret.c -- does a struct-returning call leave the caller's frame alone?
 *
 * ccom cleaned up after a call by max(argument bytes, struct size).  On the
 * VAX that is right: the caller reserves the struct-return area in its own
 * frame and pops it.  This port returns a struct as a POINTER IN %eax and
 * pushes nothing for it, so the extra pop takes back bytes the caller never
 * took.  %esp climbs 4 bytes at every such call.
 *
 * That would be harmless if the frame had slack.  It does not: ccom sets the
 * frame size to the deepest local, so %esp sits exactly AT the lowest local.
 * Once %esp climbs past it, the next pushl writes its argument over a local.
 *
 * awk's print() is exactly this shape -- `char s[RECSIZE]' declared first,
 * `y = execute(x)' per field, and a push right after it -- and it printed
 * four bytes of that buffer's own address in front of every line.
 *
 * So the shape is copied from print() deliberately:
 *
 *	- the big array is the first local, so it is the deepest;
 *	- a struct-returning call in a loop, so %esp climbs each time;
 *	- a call in the SAME iteration right after it, which is what pushes
 *	  into the buffer.  Without that push the drift is invisible until
 *	  something else pushes, and this test would pass while the bug lives.
 *
 * The pushing call is write(2, "", 0): three arguments, twelve bytes, and
 * nothing printed, so it cannot itself disturb anything it is measuring.
 *
 * STRE-BAD means a byte of the buffer was overwritten.  If the program prints
 * nothing at all it died in the loop, which is the same fault taken further.
 */

struct o { char *p; int t; };

struct o g(n)
	int n;
{
	static struct o r;

	r.p = 0;
	r.t = n;
	return (r);
}

main()
{
	char b[1024];
	struct o y;
	register int i;

	for (i = 0; i < 1023; i++)
		b[i] = 'A';
	b[1023] = '\0';

	for (i = 0; i < 8; i++) {
		y = g(i);
		write(2, "", 0);
	}

	/*
	 * Every byte must still be 'A'.  The drift writes an INT, so a byte
	 * in the middle of the array is as likely to be hit as the first one;
	 * checking all of them is the difference between catching this and
	 * catching it only when the layout happens to favour the test.
	 */
	for (i = 0; i < 1023; i++)
		if (b[i] != 'A') {
			write(2, "STRE-BAD\n", 9);
			return (1);
		}
	write(2, "STRE-OK\n", 8);
	for (;;)
		pause();
}
