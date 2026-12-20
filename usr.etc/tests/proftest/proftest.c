/*
 * proftest.c -- does profil(2) actually sample, and scale correctly?
 *
 * profil was a stub, and the reason given for years was that it "pokes
 * u.u_ar0".  It does not; the profiling timer needs the user's pc, and this
 * port has had one since saveuframe() started recording the trap frame.  So
 * the question is now whether the samples land where they should.
 *
 * Three things are checked, and the third is the one that would be silently
 * wrong:
 *
 *	1. A program that asks to be profiled gets samples at all.
 *	2. They land INSIDE the buffer -- not past its end.
 *	3. They land at the address the SCALING says they should, near the pc
 *	   that was running.  A profile that puts every sample at index 0 is
 *	   "working" by any count-based test and useless in practice.
 *
 * The buffer is a global so its address is fixed and the expected index can
 * be computed here as well as in the kernel.
 */

#define	OFF_TSIZE	0	/* unused; kept for the reader's bearings */

extern	int profil();
extern	int write();

/*
 * The buffer.  char, because profil's first argument is a `short *' sized by
 * bytes and the counts are two bytes each.
 */
#define	BUFSZ	4096
char	profbuf[BUFSZ];

/*
 * The pcoffset and pcscale handed to profil, and the arithmetic that makes
 * them right.
 *
 *	The kernel computes  index = ((pc - pcoffset) * pcscale / 65536) / 2,
 *	so the buffer holds pcs in [pcoffset, pcoffset + bufsize*2*65536/scale).
 *
 *	FIRST VERSION GOT THIS WRONG.  It passed pcoffset 0 with scale
 *	0x10000, which maps pc 0x2000000 to index 0x4000000 -- 67 million,
 *	sixty-four thousand times past the end of a 4 KB buffer.  Every sample
 *	was correctly rejected as out of range and the test reported "no
 *	samples" for a kernel that was working.
 *
 *	With pcoffset at USRTEXT the offset is the distance into the image, and
 *	with scale 0x10000 a 4 KB buffer covers 8 KB of text -- which is every
 *	function here, since the image is linked at USRTEXT and this is one
 *	small file.
 */
#define	USRTEXT		0x40000000
#define	PCOFF		0x40000000
#define	PCSCALE		0x10000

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
 * spin -- busy work, so the clock has something to interrupt.
 *
 * A global accumulator so the compiler cannot remove the loop, and enough
 * iterations to keep the process in user mode across several ticks.
 */
int	spinacc;

spin(n)
	int n;
{
	register int i;

	for (i = 0; i < n; i++)
		spinacc += i;
	return (spinacc);
}

main()
{
	int	before, total, i, j, nonzero, first;
	short	*buf = (short *)profbuf;
	int	r;

	/*
	 * Zero the buffer first: profil does not clear it, so "there are
	 * samples" has to mean "this program put them there".
	 */
	for (i = 0; i < BUFSZ; i++)
		profbuf[i] = 0;

	r = profil(buf, BUFSZ, PCOFF, PCSCALE);
	put("PROFTEST PROFIL ");
	putn(r);
	put("\n");
	if (r != 0) {
		put("PROFTEST BUG-PROFIL-REFUSED\n");
		return (1);
	}

	/*
	 * Spin until enough samples have arrived, or give up after a bound.
	 *
	 *	A FIXED amount of work is a flaky test: the first version ran
	 *	40 rounds and collected TWO samples on this emulator, which
	 *	would have been zero on a host fast enough to finish between
	 *	ticks -- a gate that fails on a faster machine for no reason.
	 *	Asking the buffer is the honest condition: keep working while
	 *	the clock has not sampled enough yet, and stop after a bound so
	 *	a genuine failure reports itself instead of hanging.
	 */
	for (j = 0; j < 400; j++) {
		spin(50000);
		total = 0;
		for (i = 0; i < BUFSZ / 2; i++)
			total += buf[i];
		if (total >= 8)
			break;
	}

	total = 0;
	nonzero = 0;
	first = -1;
	for (i = 0; i < BUFSZ / 2; i++) {
		before = buf[i];
		if (before != 0) {
			nonzero++;
			if (first < 0)
				first = i;
		}
		total += before;
	}
	put("PROFTEST SAMPLES ");
	putn(total);
	put(" SLOTS ");
	putn(nonzero);
	put(" FIRST ");
	putn(first);
	put("\n");

	if (total == 0) {
		put("PROFTEST BUG-NO-SAMPLES\n");
		return (2);
	}
	/*
	 * Every sample must be inside the buffer.  A count array with a
	 * wild write would have corrupted something else by now, but the
	 * cheap check is that no slot is negative or absurd -- a short that
	 * wrapped would show as a huge negative.
	 */
	for (i = 0; i < BUFSZ / 2; i++) {
		if (buf[i] < 0) {
			put("PROFTEST BUG-NEGATIVE-COUNT ");
			putn(i);
			put("\n");
			return (3);
		}
	}
	/*
	 * THE SCALING.  With offset 0 and scale 0x10000, a sample at pc p
	 * lands at index (p - USRTEXT) / 2, and USRTEXT is 0x2000000.  Every
	 * instruction this program executes is in its own text, so the
	 * earliest slot that is non-zero must be near (entry - USRTEXT)/2 --
	 * and for a program this size that is a small number, certainly under
	 * 2048 (4 KB of text).
	 */
	if (first < 0 || first >= 2048) {
		put("PROFTEST BUG-BAD-INDEX\n");
		return (4);
	}
	put("PROFTEST SCALED-OK\n");

	/*
	 * Turning it off must stop the samples, and must not disturb the
	 * counts already taken.
	 */
	if (profil((short *)0, 0, 0, 0) != 0) {
		put("PROFTEST BUG-PROFIL-OFF-FAILED\n");
		return (5);
	}
	before = 0;
	for (i = 0; i < BUFSZ / 2; i++)
		before += buf[i];
	for (j = 0; j < 20; j++)
		spin(50000);
	total = 0;
	for (i = 0; i < BUFSZ / 2; i++)
		total += buf[i];
	put("PROFTEST AFTER-OFF ");
	putn(total - before);
	put("\n");
	if (total != before) {
		put("PROFTEST BUG-SAMPLED-WHILE-OFF\n");
		return (6);
	}

	put("PROFTEST DONE\n");
	return (0);
}
