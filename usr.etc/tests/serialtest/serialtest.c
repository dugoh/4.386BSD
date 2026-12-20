/*
 * serialtest -- does 4KB survive the second serial line, in order?
 *
 *	bootcheck proves COM2 accepts a marker byte and that the byte
 *	arrives.  That is not the failure mode of a polled UART: under load
 *	it drops bytes, and the dropped byte is invisible unless someone
 *	counts.  This writes 4096 bytes and the host counts them.
 *
 *	The pattern is chosen so the host can check it with awk and no
 *	arithmetic of its own: 256 lines of the same 16 characters.  A
 *	dropped byte shortens a line, a duplicated byte lengthens one, and a
 *	reordered byte breaks the alphabet -- so line-by-line comparison
 *	finds all three, and the line count finds a lost line.
 *
 *	No control characters in the payload: the line discipline's output
 *	processing may map '\n' to '\r\n', which would make a byte-exact
 *	comparison of the payload impossible.  The line terminator is
 *	explicit and the host strips the '\r's before comparing.
 *
 *	Writes with write(2) on the whole buffer rather than printf: printf
 *	through stdio may split the write, and a test of "the port carries
 *	4KB" should not also be a test of how stdio chunks it.
 */

#include <sys/types.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <errno.h>

/* <errno.h> here gives the E* names but not the variable; 4.3BSD programs
 * declare it themselves. */
extern int errno;

static char alpha[] = "0123456789ABCDEF";
char	buf[16 * 256 + 256 * 2];

main()
{
	int fd, i, n, off, len;
	char *p;

	printf("SERIALTEST START\n");

	fd = open("/dev/tty01", O_WRONLY, 0);
	if (fd < 0) {
		printf("SERIALTEST OPEN %d ERRNO %d\n", fd, errno);
		printf("SERIALTEST DONE\n");
		exit(1);
	}
	printf("SERIALTEST OPEN %d\n", fd);

	/*
	 * 256 lines of 16 characters, each line followed by CR LF.
	 */
	p = buf;
	for (i = 0; i < 256; i++) {
		int j;

		for (j = 0; j < 16; j++)
			*p++ = alpha[j];
		*p++ = '\r';
		*p++ = '\n';
	}
	len = p - buf;
	printf("SERIALTEST BUFLEN %d\n", len);

	/*
	 *	One write.  If the driver cannot take it all, the short count
	 *	is the finding.
	 */
	n = write(fd, buf, len);
	printf("SERIALTEST WROTE %d WANT %d ERRNO %d\n", n, len,
	    n < 0 ? errno : 0);

	/*
	 *	And again in 256 pieces, which is the shape a real program
	 *	produces: stdio flushes a line at a time.  A driver that
	 *	handles one 4KB write but drops bytes on many small ones is
	 *	exactly the bug a single write would hide.
	 *
	 *	The marker in between lets the host tell which half lost
	 *	anything.
	 */
	write(fd, "SERIALTEST-SPLIT\r\n", 19);
	off = 0;
	for (i = 0; i < 256; i++) {
		n = write(fd, buf + off, 18);
		if (n != 18) {
			printf("SERIALTEST SHORT %d AT %d ERRNO %d\n",
			    n, i, errno);
			break;
		}
		off += 18;
	}
	printf("SERIALTEST SPLIT-DONE %d\n", off);

	write(fd, "SERIALTEST-END\r\n", 16);
	printf("SERIALTEST OK\n");
	printf("SERIALTEST DONE\n");
	close(fd);
	exit(0);
}
