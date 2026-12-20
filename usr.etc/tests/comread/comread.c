/*
 * comread.c -- read a line from the second serial line and echo it back.
 *
 *	The companion of conread, for /dev/tty01 instead of /dev/console.
 *	serialtest proves the TRANSMIT path carries 4KB; this proves the
 *	RECEIVE path delivers what the host writes to the line, which is the
 *	half that only works if the UART's receive interrupt is wired and
 *	serviced.
 *
 *	It says COMREAD-READY on the console first, because the harness waits
 *	for that before writing to the other end of the line: a byte sent
 *	before the port is opened sits in the UART with its interrupt
 *	disabled, and a test that depended on that would pass for the wrong
 *	reason.
 *
 *	A polled driver would also pass this -- it would collect the character
 *	at the next clock tick.  That is why the harness also reads the
 *	kernel's interrupt count: this test proves the byte ARRIVED, and the
 *	count proves it arrived BY INTERRUPT.
 */

#define	O_RDWR	2

char	buf[128];

main()
{
	register int n, fd;

	write(1, "COMREAD-READY\n", 14);
	fd = open("/dev/tty01", O_RDWR);
	if (fd < 0) {
		write(1, "COMREAD-OPEN-FAILED\n", 20);
		return (1);
	}
	n = read(fd, buf, 64);
	if (n <= 0) {
		write(1, "COMREAD-FAILED\n", 15);
		return (2);
	}
	write(1, "COMGOT:", 7);
	write(1, buf, n);
	write(1, "\n", 1);
	return (0);
}
