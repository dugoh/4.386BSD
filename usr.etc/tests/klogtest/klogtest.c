/*
 * klogtest.c -- /dev/klog returns the kernel's own boot messages.
 *
 * printf() wrote only to the console, so every kernel message existed for
 * exactly as long as the screen held it.  It now copies into msgbuf as
 * well, and this reads that buffer back.
 *
 * THE NEEDLES HAVE TO BE LATE ONES.  msgbuf is a 4 KB RING, so by the time a
 * program runs the earliest boot messages have been overwritten -- the first
 * version of this test looked for "idt loaded" and "KX386", found neither,
 * and reported a failure for a buffer that was full of the right text (it
 * printed that text in the very next line).  What is certainly present at
 * this point is the END of the kernel's boot report: the self-test summary.
 */

#include <sys/ioctl.h>

extern	int open();
extern	int close();
extern	int read();
extern	int ioctl();
extern	int write();

/*
 * Needles, any one of which is proof.  All are things the kernel prints
 * AFTER the bulk of its boot report, so all survive the ring.
 */
static char	*needles[] = {
	"KERNEL CHECKS",
	"KERNEL PASS",
	"KERNEL FAIL",
	"checks,",
	"ok    ",
	0
};

static char	buf[8192];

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
 * find -- offset of `needle' in the first `len' bytes, or -1.
 */
find(p, len, needle)
	char *p;
	int len;
	char *needle;
{
	register int i, j;

	for (i = 0; i + 1 < len; i++) {
		for (j = 0; needle[j]; j++)
			if (i + j >= len || p[i + j] != needle[j])
				break;
		if (needle[j] == 0)
			return (i);
	}
	return (-1);
}

/*
 * printable -- how many bytes are text or newline.
 *
 *	A count rather than an all-or-nothing test: the ring's ends meet, so
 *	one or two bytes of noise where the oldest meets the newest is
 *	expected and harmless.
 */
printable(p, len)
	char *p;
	int len;
{
	register int i, n;

	n = 0;
	for (i = 0; i < len; i++) {
		register int c = p[i] & 0xff;

		if ((c >= 0x20 && c < 0x7f) || c == '\n')
			n++;
	}
	return (n);
}

main()
{
	int	fd, n, i, off, avail;

	fd = open("/dev/klog", 0);
	put("KLOGTEST open ");
	putn(fd);
	put("\n");
	if (fd < 0) {
		put("KLOGTEST BUG-NO-DEVICE\n");
		return (1);
	}

	/*
	 * FIONREAD FIRST, and it is the check that found a real bug.
	 *
	 *	It used to return -1 for a correct command, because
	 *	logioctl() was declared with three parameters while the
	 *	cdevsw dispatcher passes four -- so the ioctl arrived with the
	 *	DEVICE NUMBER in `com' and no case ever matched.  Fixed in
	 *	subr_log.c; this is the regression test for it.
	 *
	 *	It also makes the read below exact rather than a guess, which
	 *	is why it belongs in the test rather than being worked around.
	 */
	avail = 0;
	if (ioctl(fd, FIONREAD, (char *)&avail) < 0) {
		put("KLOGTEST BUG-NO-FIONREAD\n");
		return (2);
	}
	put("KLOGTEST available ");
	putn(avail);
	put("\n");
	if (avail <= 0) {
		put("KLOGTEST BUG-BUFFER-EMPTY\n");
		return (3);
	}
	if (avail > (int)sizeof (buf))
		avail = (int)sizeof (buf);

	n = read(fd, buf, avail);
	close(fd);
	put("KLOGTEST read ");
	putn(n);
	put("\n");
	if (n <= 0) {
		put("KLOGTEST BUG-READ-FAILED\n");
		return (2);
	}

	put("KLOGTEST first: ");
	{
		register int k;

		k = 0;
		while (k < n && k < 60 && buf[k] != '\n') {
			write(1, buf + k, 1);
			k++;
		}
	}
	put("\n");

	i = printable(buf, n);
	put("KLOGTEST printable ");
	putn(i);
	put(" of ");
	putn(n);
	put("\n");
	if (i < n - n / 20) {
		put("KLOGTEST BUG-NOT-TEXT\n");
		return (3);
	}

	for (i = 0; needles[i]; i++) {
		off = find(buf, n, needles[i]);
		if (off >= 0) {
			put("KLOGTEST found: ");
			put(needles[i]);
			put(" at ");
			putn(off);
			put("\n");
			put("KLOGTEST DONE\n");
			return (0);
		}
	}
	put("KLOGTEST BUG-NO-KERNEL-TEXT\n");
	return (4);
}
