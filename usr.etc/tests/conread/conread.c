/*
 * conread.c -- read a line from /dev/console and echo it back.
 *
 * The console's read path has no test that can run without a human or a
 * timer: everything else in this kernel is driven by the boot itself.  This
 * program is the other end of the harness's input pipe -- it opens the
 * console, reads one line, and writes it back with a marker, so a boot log
 * containing "GOT:..." proves that
 *
 *	read(2) -> rdwri -> cdevsw[0].d_read -> console_read -> the UART
 *
 * works end to end, and not merely that the function pointers are non-zero.
 */

#define	O_RDWR	2

char	buf[128];

main()
{
	register int n, fd;

	write(1, "CONSOLE-READY\n", 14);
	fd = open("/dev/console", O_RDWR);
	if (fd < 0) {
		write(1, "OPEN-FAILED\n", 12);
		return (1);
	}
	n = read(fd, buf, 64);
	if (n <= 0) {
		write(1, "READ-FAILED\n", 12);
		return (2);
	}
	write(1, "GOT:", 4);
	write(1, buf, n);
	write(1, "\n", 1);
	return (0);
}
