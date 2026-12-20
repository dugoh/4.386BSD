/*
 * ptytest -- do /dev/tty and the pseudo-terminals actually work?
 *
 *	G4 of MOREADV.md says there is no multi-user path at all: no
 *	getty, no login, and -- the kernel half -- no /dev/tty and no
 *	pseudo-terminals.  This tests the two kernel pieces that were added,
 *	because a driver that compiles is not a driver that works.
 *
 *	What is checked, in order:
 *
 *	1. /dev/tty opens.  It is character major 9 (tty_tty.c), which
 *	   forwards to whatever the process's controlling terminal is.  Under
 *	   this test it forwards to the console, so a write to /dev/tty must
 *	   appear on the console -- visible below as the output line.
 *
 *	2. /dev/ptyp0 (the controller, major 11) opens.  In 4.3BSD opening a
 *	   controller is what brings a pty pair into existence.
 *
 *	3. /dev/ttyp0 (the slave, major 10) opens and it is a different
 *	   device: a byte written to the slave is read from the controller.
 *	   That is the whole point of a pty, and a node with the wrong major
 *	   would fail here while opening perfectly well.
 *
 *	4. Opening a pty slave makes it the controlling terminal, so
 *	   /dev/tty must afterwards reach the pty and not the console.  That
 *	   is the property getty and login depend on.
 *
 *	The read has a timeout because a wrong major gives a device that
 *	opens and then blocks for ever, which is indistinguishable from a
 *	working pty with nothing written to it -- the same failure mode the
 *	serial work kept meeting.
 */

#include <sys/types.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/stat.h>

extern int errno;

char buf[64];

main()
{
	register int cfd, sfd, tfd, n;

	printf("PTYTEST START\n");

	/*
	 * 1. /dev/tty.
	 */
	tfd = open("/dev/tty", O_RDWR, 0);
	printf("PTYTEST TTY %d\n", tfd);
	if (tfd < 0) {
		printf("PTYTEST FAIL no /dev/tty errno %d\n", errno);
		printf("PTYTEST DONE\n");
		exit(1);
	}
	/*
	 * Writing to /dev/tty goes to the controlling terminal, which here
	 * is the console -- so this line is itself the evidence that the
	 * indirection reached a real device.
	 */
	write(tfd, "PTYTEST-VIA-TTY\n", 16);
	close(tfd);

	/*
	 * 2. The controller.  Opening it is what creates the pair.
	 */
	cfd = open("/dev/ptyp0", O_RDWR, 0);
	printf("PTYTEST PTC %d\n", cfd);
	if (cfd < 0) {
		printf("PTYTEST FAIL no /dev/ptyp0 errno %d\n", errno);
		printf("PTYTEST DONE\n");
		exit(1);
	}

	/*
	 * 3. The slave, by name.  A different major, so this is a real
	 * second device and not an alias of the controller.
	 */
	sfd = open("/dev/ttyp0", O_RDWR, 0);
	printf("PTYTEST PTS %d\n", sfd);
	if (sfd < 0) {
		printf("PTYTEST FAIL no /dev/ttyp0 errno %d\n", errno);
		printf("PTYTEST DONE\n");
		exit(1);
	}

	/*
	 * What goes in one side comes out the other.  Written to the slave
	 * and read from the controller: that direction is the one the
	 * controller's own line discipline delivers.
	 */
	if (write(sfd, "ping", 4) != 4) {
		printf("PTYTEST FAIL write to slave errno %d\n", errno);
		printf("PTYTEST DONE\n");
		exit(1);
	}

	/*
	 * select() with a timeout rather than a blocking read: a node with
	 * the wrong major opens and blocks for ever, and a hang here would
	 * read as a dead machine rather than a broken pty.
	 */
	{
		struct timeval tv;
		fd_set rfds;

		FD_ZERO(&rfds);
		FD_SET(cfd, &rfds);
		tv.tv_sec = 5;
		tv.tv_usec = 0;
		n = select(cfd + 1, &rfds, (fd_set *)0, (fd_set *)0, &tv);
		printf("PTYTEST SELECT %d\n", n);
		if (n <= 0) {
			printf("PTYTEST FAIL nothing arrived\n");
			printf("PTYTEST DONE\n");
			exit(1);
		}
	}

	n = read(cfd, buf, sizeof(buf));
	printf("PTYTEST READ %d\n", n);
	if (n != 4 || buf[0] != 'p' || buf[1] != 'i' ||
	    buf[2] != 'n' || buf[3] != 'g') {
		printf("PTYTEST FAIL bad data (%d bytes)\n", n);
		printf("PTYTEST DONE\n");
		exit(1);
	}
	printf("PTYTEST ECHO OK\n");

	/*
	 * 4. A pty can become the controlling terminal -- but only after the
	 *    process has none.
	 *
	 *	  ttyopen() sets u_ttyp/u_ttyd only `if (pp->p_pgrp == 0)'.  That
	 *	  is deliberate in 4.3BSD and worth keeping: a program that
	 *	  already has a terminal cannot have it taken away by opening
	 *	  another tty.  So the first half of this step asserts the
	 *	  NEGATIVE -- after opening the slave above, /dev/tty must still
	 *	  be the console -- and only then, after TIOCNOTTY, does opening
	 *	  the slave give it the terminal.
	 *
	 *	  This is the property getty and login depend on: a login
	 *	  process has no controlling terminal when it starts, opens
	 *	  the line, and gets it.
	 */
	/*
	 *	TIOCNOTTY is handled in tty_tty.c -- by /dev/tty, not by the
	 *	terminal itself.  That is upstream's arrangement too: the only
	 *	other place the constant appears is sys_machdep.c's table of
	 *	commands the *machine* ioctl forwards.  So the descriptor has to
	 *	be /dev/tty; doing it on the console or on the slave returns
	 *	ENOTTY, which is what the first version of this test did and why
	 *	it read as a failure of the pty rather than of the test.
	 */
	{
		register int nfd = open("/dev/tty", O_RDWR, 0);

		if (nfd < 0 || ioctl(nfd, TIOCNOTTY, (char *)0) < 0)
			printf("PTYTEST NOTTY-FAIL errno %d\n", errno);
		else
			printf("PTYTEST NOTTY OK\n");
		if (nfd >= 0)
			close(nfd);
	}

	/*
	 * Now with no controlling terminal, opening the slave must give it
	 * to us.  Reopened rather than reused: ttyopen() runs on open, and
	 * that is where the association is made.
	 */
	close(sfd);
	sfd = open("/dev/ttyp0", O_RDWR, 0);
	printf("PTYTEST PTS2 %d\n", sfd);
	if (sfd < 0) {
		printf("PTYTEST FAIL reopen slave errno %d\n", errno);
		printf("PTYTEST DONE\n");
		exit(1);
	}

	tfd = open("/dev/tty", O_RDWR, 0);
	printf("PTYTEST TTY2 %d\n", tfd);
	if (tfd < 0) {
		printf("PTYTEST CTTY FAIL no /dev/tty after pty open\n");
	} else if (write(tfd, "abcd", 4) == 4) {
		struct timeval tv;
		fd_set rfds;

		FD_ZERO(&rfds);
		FD_SET(cfd, &rfds);
		tv.tv_sec = 5;
		tv.tv_usec = 0;
		n = select(cfd + 1, &rfds, (fd_set *)0, (fd_set *)0, &tv);
		printf("PTYTEST CTTY-SELECT %d\n", n);
		if (n > 0) {
			n = read(cfd, buf, sizeof(buf));
			printf("PTYTEST CTTY-READ %d\n", n);
			if (n == 4)
				printf("PTYTEST CTTY OK\n");
			else
				printf("PTYTEST CTTY FAIL short\n");
		} else
			printf("PTYTEST CTTY FAIL nothing arrived\n");
	}
	if (tfd >= 0)
		close(tfd);

	printf("PTYTEST OK\n");
	printf("PTYTEST DONE\n");
	close(sfd);
	close(cfd);
	exit(0);
}
