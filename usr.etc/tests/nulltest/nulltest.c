/*
 * nulltest.c -- does write(2) to /dev/null report what it consumed?
 *
 * This exists because the answer was NO, and nothing said so.
 *
 * rwuio() computes write(2)'s return value as `count - uio->uio_resid', and
 * nullwrite() returned 0 without touching uio_resid -- so every write to
 * /dev/null claimed to have written zero bytes.  It did not fail, which is
 * what made it bad: `cp file /dev/null' printed a write error, a loop of the
 * form `while (n > 0) n -= write(...)' spun for ever, and stderr redirected
 * to /dev/null -- which is in every shell script on the machine, this
 * project's own `2>/dev/null' included -- went through the same path.
 *
 * So the question is asked directly and the answer is a number:
 *
 *	write(fd, buf, n) == n		or the bug is back
 *	a bounded consume loop ends	or the loop cannot end
 *	writev sums the iovecs		or the walk is wrong
 *	read(fd) == 0			and does not block
 *
 * Nothing here can hang: every loop has a guard, and read() on /dev/null
 * returns without waiting because nullread() does not sleep.  A gate that
 * hangs has no message, and this test is supposed to produce one.
 *
 * No headers.  The medium's headers are the VAX's, and this program needs
 * two small structs and four externs -- declaring them here is more honest
 * than depending on which header happened to be installed.
 */

/*
 * struct iovec, from sys/h/uio.h: a base and a length, two ints.  Declared
 * locally for the same reason as timeval in systest.
 */
struct iovec {
	char	*iov_base;
	int	iov_len;
};

extern	int open();
extern	int close();
extern	int read();
extern	int write();
extern	int writev();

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

/*
 * A buffer with something in it.  /dev/null discards the bytes, so their
 * value is irrelevant -- but the buffer must be real memory, because a
 * driver that choked on an unmapped address would fail for the wrong
 * reason on the very first write.
 */
char	buf[4096];

/*
 * iovec total -- the sum, for the writev check.
 */
itotal(iv, n)
	struct iovec *iv;
	int n;
{
	register int i, t;

	t = 0;
	for (i = 0; i < n; i++)
		t += iv[i].iov_len;
	return (t);
}

main()
{
	struct iovec iv[2];
	int fd, r, n, guard;

	/*
	 * 0 is O_RDONLY in 4.3BSD, 1 is O_WRONLY, 2 is O_RDWR.
	 */
	fd = open("/dev/null", 1, 0);
	put("NULLTEST OPEN ");
	putn(fd);
	put("\n");
	if (fd < 0)
		return (1);

	/*
	 * THE BUG.  A single small write must report every byte.  Zero here
	 * is the exact signature of the old nullwrite().
	 */
	r = write(fd, buf, 42);
	put("NULLTEST WRITE42 ");
	putn(r);
	put("\n");
	if (r != 42) {
		if (r == 0)
			put("NULLTEST BUG-WRITE-RETURNS-ZERO\n");
		else
			put("NULLTEST BUG-SHORT-WRITE\n");
		return (2);
	}

	/*
	 * And the largest single transfer, which is where an off-by-one in
	 * the iovec walk would show: a driver that consumed iov_len - 1 or
	 * stopped one short would pass the 42-byte test and fail this one.
	 */
	r = write(fd, buf, sizeof (buf));
	put("NULLTEST WRITE4096 ");
	putn(r);
	put("\n");
	if (r != (int)sizeof (buf)) {
		put("NULLTEST BUG-WRITE4096\n");
		return (3);
	}

	/*
	 * THE LOOP THAT MUST END.  This is the shape a copy program uses,
	 * and the shape the old bug turned into an infinite loop.  The guard
	 * is what turns "hangs for ever" into "reports how many rounds it
	 * took": consuming 1000 bytes at 64 at a time is 16 rounds, so more
	 * than 50 means something never advanced.
	 */
	n = 1000;
	guard = 0;
	while (n > 0) {
		r = write(fd, buf, n < 64 ? n : 64);
		if (r <= 0) {
			put("NULLTEST BUG-LOOP-STALLED ");
			putn(n);
			put("\n");
			return (4);
		}
		n -= r;
		if (++guard > 50) {
			put("NULLTEST BUG-LOOP-NO-PROGRESS ");
			putn(n);
			put("\n");
			return (5);
		}
	}
	put("NULLTEST LOOP-ROUNDS ");
	putn(guard);
	put("\n");

	/*
	 * writev.  Two iovecs, so the walk has to move to the second one;
	 * with a single iovec an implementation that stopped after the first
	 * would still pass.  3 bytes then 4.
	 */
	iv[0].iov_base = buf;
	iv[0].iov_len = 3;
	iv[1].iov_base = buf + 3;
	iv[1].iov_len = 4;
	r = writev(fd, iv, 2);
	put("NULLTEST WRITEV ");
	putn(r);
	put(" OF ");
	putn(itotal(iv, 2));
	put("\n");
	if (r != 7) {
		put("NULLTEST BUG-WRITEV\n");
		return (6);
	}

	/*
	 * And a read: /dev/null is always at end of file, so this must
	 * return 0 and must not block.  It is here because the same file
	 * holds both halves, and a fix to the write half that broke the read
	 * half would otherwise pass.
	 */
	close(fd);
	fd = open("/dev/null", 2, 0);		/* O_RDWR */
	put("NULLTEST OPEN-RDWR ");
	putn(fd);
	put("\n");
	if (fd < 0)
		return (7);
	r = read(fd, buf, sizeof (buf));
	put("NULLTEST READ ");
	putn(r);
	put("\n");
	if (r != 0) {
		put("NULLTEST BUG-READ-NOT-EOF\n");
		return (8);
	}
	close(fd);

	put("NULLTEST DONE\n");
	return (0);
}
