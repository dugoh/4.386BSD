/*
 * gettytest -- does getty actually run, on a real terminal?
 *
 *	Installing /etc/getty proves nothing.  This machine had no multi-user
 *	path at all until /dev/tty and the pty pair existed, so the question
 *	is whether the whole chain works: a pty pair, getty on the slave, its
 *	login prompt coming out of the controller.
 *
 *	getty is started with no arguments, which is its old-style path
 *	(main.c:132 -- `if (argc <= 2 || strcmp(argv[2], "-") == 0)`): it
 *	takes the terminal from ttyname(0) and never calls vhangup().  That
 *	path exists upstream as the J. Gettys work-around for window systems
 *	and it is the right one here for the same reason -- the descriptors
 *	are already set up.  The other path opens the line itself, sleeps
 *	two seconds for DTR, and hangs up, none of which a pty needs.
 *
 *	What is checked:
 *
 *	1. /etc/getty exists and is executable.
 *	2. It can be exec'd on a pty slave at all (a program that dies on
 *	   its first ioctl would show as an empty read).
 *	3. The login prompt arrives on the controller.  "login: " is
 *	   getty's built-in default for the `lm' capability
 *	   (getty/init.c:27), so seeing it means getty parsed its gettytab
 *	   table far enough to apply the default.
 *
 *	The read is bounded by select(), because a getty that opens the pty
 *	and then blocks would otherwise hang the boot check for ever -- the
 *	same failure shape the serial work kept meeting.
 */

#include <sys/types.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <signal.h>

extern	int errno;
extern	int wait3();

char	buf[512];

static char *find();
static int poll_kid();

main()
{
	register int cfd, sfd, n, status;
	struct stat sb;
	int pid;
	char *p;

	printf("GETTYTEST START\n");

	/*
	 * 1. The program.
	 */
	if (stat("/etc/getty", &sb) < 0) {
		printf("GETTYTEST FAIL no /etc/getty errno %d\n", errno);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	if ((sb.st_mode & 0111) == 0) {
		printf("GETTYTEST FAIL /etc/getty is not executable\n");
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	printf("GETTYTEST BINARY %d\n", (int)sb.st_size);

	/*
	 * 2. A terminal for it to run on.  Controller first: opening it is
	 *    what brings the pair into existence.
	 */
	cfd = open("/dev/ptyp0", O_RDWR, 0);
	if (cfd < 0) {
		printf("GETTYTEST FAIL no /dev/ptyp0 errno %d\n", errno);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	sfd = open("/dev/ttyp0", O_RDWR, 0);
	if (sfd < 0) {
		printf("GETTYTEST FAIL no /dev/ttyp0 errno %d\n", errno);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	printf("GETTYTEST PTY %d %d\n", cfd, sfd);

	pid = fork();
	if (pid < 0) {
		printf("GETTYTEST FAIL fork errno %d\n", errno);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	if (pid == 0) {
		/*
		 * The child is the terminal's user: getty must own
		 * descriptors 0, 1 and 2, and must NOT still hold the
		 * controller -- it is the machine side, not the human side.
		 */
		close(cfd);
		close(0);
		close(1);
		close(2);
		if (dup(sfd) < 0 || dup(sfd) < 0 || dup(sfd) < 0) {
			printf("GETTYTEST FAIL dup\n");
			_exit(1);
		}
		close(sfd);
		signal(SIGHUP, SIG_IGN);
		signal(SIGINT, SIG_IGN);
		execl("/etc/getty", "getty", (char *)0);
		_exit(1);			/* exec failed */
	}

	/*
	 * 3. The parent reads the machine side.
	 */
	{
		struct timeval tv;
		fd_set rfds;

		FD_ZERO(&rfds);
		FD_SET(cfd, &rfds);
		tv.tv_sec = 10;
		tv.tv_usec = 0;
		n = select(cfd + 1, &rfds, (fd_set *)0, (fd_set *)0, &tv);
		printf("GETTYTEST SELECT %d\n", n);
		if (n <= 0) {
			printf("GETTYTEST FAIL getty said nothing\n");
			kill(pid, SIGKILL);
			wait(&status);
			printf("GETTYTEST DONE\n");
			exit(1);
		}
	}

	n = read(cfd, buf, sizeof(buf) - 1);
	printf("GETTYTEST READ %d\n", n);
	if (n <= 0) {
		printf("GETTYTEST FAIL read returned %d errno %d\n", n, errno);
		kill(pid, SIGKILL);
		wait(&status);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	buf[n] = '\0';

	/*
	 * Show what came back, raw.  A prompt that is present but mangled is
	 * a different fault from no prompt at all, and the transcript should
	 * say which -- the byte values are the evidence either way.
	 */
	{
		register int i;

		/*
		 * Hex, not a printable filter.  The first version of this
		 * replaced everything outside printable ASCII with '.', so
		 * a byte with the high bit set and a byte that is simply
		 * not there looked identical -- and the prompt read
		 * "lo.i.:" with no way to tell which it was.
		 */
		printf("GETTYTEST HEX");
		for (i = 0; i < n && i < 64; i++)
			printf(" %02x", buf[i] & 0377);
		printf("\n");
	}

	/*
	 * The stream is 7-bit data with an odd-parity bit, because that is
	 * what gettytab's `default' entry asks for: ":ap:" is auto-parity,
	 * and getty applies it to the line.  On a pty, where parity means
	 * nothing, the bit still arrives -- 0x34 '4' comes back as 0xb4,
	 * 0x20 as 0xa0 -- and the first version of this test reported the
	 * prompt as missing because "login:" had become "lo\347i\356:".
	 *
	 * The parity is not a defect and it is not something to "fix" in
	 * the driver: 4.3BSD's tty output path sets that bit when PARENB is
	 * on, and a real serial terminal with odd parity needs it.  So the
	 * reader strips the parity bit, which is exactly how a 7-bit
	 * terminal stream is read.
	 */
	{
		register int i;

		for (i = 0; i < n; i++)
			buf[i] &= 0177;
	}
	p = find(buf, "login:");
	if (p == (char *)0) {
		printf("GETTYTEST FAIL no login prompt\n");
		kill(pid, SIGKILL);
		wait(&status);
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	printf("GETTYTEST PROMPT OK\n");

	/*
	 * getty must still be alive: a getty that printed a prompt and then
	 * exited has not handed the line to anybody, and the next reader is
	 * a shell with no session.
	 */
	n = poll_kid(pid);		/* once: a second call would reap nothing */
	printf("GETTYTEST POLL %d\n", n);
	if (n != 0) {
		printf("GETTYTEST FAIL getty exited after prompting\n");
		printf("GETTYTEST DONE\n");
		exit(1);
	}
	printf("GETTYTEST ALIVE OK\n");

	kill(pid, SIGKILL);
	wait(&status);
	printf("GETTYTEST STATUS %d\n", status);

	printf("GETTYTEST OK\n");
	printf("GETTYTEST DONE\n");
	close(sfd);
	close(cfd);
	exit(0);
}

/*
 * find -- is `want' in `s'?
 *
 *	Written out rather than using strstr(): this libc is 4.3BSD's plus
 *	the pieces the port needed, and strstr is not one of them.  Adding a
 *	library function to satisfy a test is backwards -- the test should
 *	not be the reason libc grows.
 */
static char *
find(s, want)
	register char *s;
	register char *want;
{
	register char *p, *q, *r;

	for (p = s; *p; p++) {
		for (q = p, r = want; *r && *q == *r; q++, r++)
			;
		if (*r == '\0')
			return (p);
	}
	return ((char *)0);
}

/*
 * Is the child gone?  0 = still running, 1 = exited.
 *
 *	wait3 with WNOHANG, which is the port's own code path and returns 0
 *	rather than blocking when there is nothing to reap.  A blocking
 *	wait() here would deadlock the test against the thing it is testing.
 */
static
poll_kid(pid)
	int pid;
{
	int st;

	if (wait3(&st, 1, (struct rusage *)0) == pid)
		return (1);
	return (0);
}
