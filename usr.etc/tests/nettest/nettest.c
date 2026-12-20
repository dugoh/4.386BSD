/*
 * nettest -- does a datagram actually travel the loopback interface?
 *
 *	INET has been compiled into this kernel since early on, and until
 *	this program nothing ever sent a packet.  "The networking code
 *	compiles" and "a packet arrives" are different claims, and only the
 *	second one is worth making.
 *
 *	What has to be true for this to pass, and each of which has been
 *	false at some point in a port like this:
 *
 *	  - loattach() ran and lo0 is an attached interface (init_main.c
 *	    calls it under NLOOP);
 *	  - ifconfig can put an address on it, which means SIOCSIFADDR
 *	    reaches in_ioctl and builds an in_ifaddr;
 *	  - bind(2) finds that address in in_ifaddr (in_pcbbind checks it);
 *	  - sendto(2) routes 127.0.0.1 to lo0, so ip_output's route lookup
 *	    succeeds;
 *	  - looutput() queues the mbuf on ipintrq and schedules NETISR_IP;
 *	  - the software interrupt runs ip_input -> udp_input and the
 *	    datagram reaches the socket;
 *	  - recvfrom(2) returns it with the payload and the source address
 *	    intact.
 *
 *	A byte-for-byte comparison is the assertion.  select(2) with a
 *	timeout is what turns "it hung" into "it printed why": this program
 *	is run as init by the gate, and a hang there looks like a dead
 *	machine rather than a failed test.
 *
 *	NO htons/htonl: this release's libc has neither, and getting the
 *	byte order wrong would be invisible on a little-endian machine
 *	until the port moved.  Addresses and ports are written as bytes,
 *	which is what network order means.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <errno.h>

/*
 * This release's <errno.h> gives the E* names but does not declare errno
 * itself, so a program that wants to print it has to say so.  (4.3BSD
 * programs do exactly this; it is not a port workaround.)
 */
extern int errno;

char	inbuf[64];
char	outbuf[] = "the quick brown fox jumps over the lazy dog";

/*
 * Put a dotted-quad into an in_addr, byte by byte.  in_addr's first byte is
 * the first octet in network order whatever the host's byte order is.
 */
setaddr(ap, a, b, c, d)
	struct in_addr *ap;
	int a, b, c, d;
{
	char *p;

	p = (char *)ap;
	p[0] = a; p[1] = b; p[2] = c; p[3] = d;
}

setport(sp, port)
	unsigned short *sp;
	int port;
{
	char *p;

	p = (char *)sp;
	p[0] = (port >> 8) & 0xFF;
	p[1] = port & 0xFF;
}

/*
 * Give lo0 an address.
 *
 *	The kernel attaches the interface with IFF_LOOPBACK and NO address,
 *	and in_pcbbind() refuses outright while in_ifaddr is empty -- so
 *	without this every socket call fails with EADDRNOTAVAIL and the
 *	failure says nothing about whether a packet could have travelled.
 *
 *	Done here with ioctl(2) rather than by running ifconfig.  ifconfig
 *	is the friendlier path, but it reports only its own failures and a
 *	silent one leaves nothing to read; this prints the ioctl number it
 *	used, the return value, errno, and the address read back out of the
 *	kernel, which is enough to tell "the ioctl never arrived" from "the
 *	address did not stick" from "the address is there and routing is
 *	what failed".
 *
 *	SIOCSIFADDR is _IOW('i', 12, struct ifreq), so its value encodes
 *	sizeof(struct ifreq).  Printing it means a header that disagrees
 *	with the kernel (a different struct, a different encoding) shows up
 *	as a number rather than as a mystery.
 */
configlo()
{
	int s, r;
	struct ifreq ifr;
	struct sockaddr_in *sin;
	char *p;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) {
		printf("NETTEST CFG-SOCKET ERRNO %d\n", errno);
		return (-1);
	}
	printf("NETTEST IOCTLNUM %x IFREQ %d\n", SIOCSIFADDR, sizeof(ifr));

	bzero((char *)&ifr, sizeof(ifr));
	strcpy(ifr.ifr_name, "lo0");
	sin = (struct sockaddr_in *)&ifr.ifr_addr;
	sin->sin_family = AF_INET;
	setaddr(&sin->sin_addr, 127, 0, 0, 1);

	r = ioctl(s, SIOCSIFADDR, (char *)&ifr);
	printf("NETTEST SIFADDR %d ERRNO %d\n", r, r < 0 ? errno : 0);
	if (r < 0) {
		close(s);
		return (-1);
	}

	/*
	 * Read it back.  The ioctl returning zero means in_ifaddr was
	 * allocated; reading the address means in_ifinit's assignment
	 * survived its call into the interface's own ioctl -- which for lo0
	 * is loioctl, and which is where 4.3BSD's own in_ifinit restores
	 * the old (zero) address if the driver refuses SIOCSIFADDR.
	 */
	bzero((char *)&ifr, sizeof(ifr));
	strcpy(ifr.ifr_name, "lo0");
	r = ioctl(s, SIOCGIFADDR, (char *)&ifr);
	sin = (struct sockaddr_in *)&ifr.ifr_addr;
	p = (char *)&sin->sin_addr;
	printf("NETTEST GIFA %d ERRNO %d ADDR %d.%d.%d.%d\n",
	    r, r < 0 ? errno : 0,
	    p[0] & 0xFF, p[1] & 0xFF, p[2] & 0xFF, p[3] & 0xFF);
	close(s);
	if (r < 0)
		return (-1);
	if ((p[0] & 0xFF) != 127 || (p[1] & 0xFF) != 0 ||
	    (p[2] & 0xFF) != 0 || (p[3] & 0xFF) != 1)
		return (-1);
	return (0);
}

/*
 * What does ifconfig actually do?  Reported, not asserted.
 *
 *	`ifconfig lo0 127.0.0.1' exits 0, prints nothing, and leaves
 *	in_ifaddr empty -- the bind below then fails EADDRNOTAVAIL.  The
 *	same ioctl issued from this program works, so the kernel path and
 *	the ioctl encoding are both right and the fault is inside ifconfig.
 *
 *	Three variants, because the difference between them is the
 *	diagnosis and guessing at it has already cost one boot:
 *
 *	  ifconfig lo0                 should print the status line
 *	  ifconfig lo0 inet 127.0.0.1  the address with the family named
 *	  ifconfig lo0 127.0.0.1       the address alone
 *
 *	Each is followed by a read-back, so "it said nothing" cannot be
 *	mistaken for "it worked".
 */
runifconfig(av)
	char **av;
{
	int pid, st;

	pid = fork();
	if (pid < 0)
		return (-1);
	if (pid == 0) {
		/*
		 * /etc/ifconfig, WHICH IS WHERE 4.3BSD PUTS IT.
		 *
		 * ifconfig is one of the privileged tools -- it changes an
		 * interface's address -- and a 4.3BSD system has it in
		 * /etc beside route, ping and the daemons.  This test execs
		 * it by absolute path, so the path is part of the test.
		 */
		execvp("/etc/ifconfig", av);
		exit(127);
	}
	if (wait(&st) < 0)
		return (-1);
	return (st);
}

readlo()
{
	int s, r;
	struct ifreq ifr;
	struct sockaddr_in *sin;
	char *p;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return (-1);
	bzero((char *)&ifr, sizeof(ifr));
	strcpy(ifr.ifr_name, "lo0");
	r = ioctl(s, SIOCGIFADDR, (char *)&ifr);
	sin = (struct sockaddr_in *)&ifr.ifr_addr;
	p = (char *)&sin->sin_addr;
	if (r == 0)
		printf("NETTEST READLO %d ADDR %d.%d.%d.%d\n",
		    r, p[0] & 0xFF, p[1] & 0xFF, p[2] & 0xFF, p[3] & 0xFF);
	else
		printf("NETTEST READLO %d ERRNO %d\n", r, errno);
	close(s);
	return (r);
}

main()
{
	int s, n, r, fd;
	fd_set rfds;
	struct timeval tv;
	struct sockaddr_in sa, from;
	int fromlen;
	int i;

	printf("NETTEST START\n");

	/*
	 * Measure ifconfig first, then configure with ioctl(2) -- the
	 * network assertion must not depend on a broken userland tool.
	 */
	{
		static char *a1[] = { "ifconfig", "lo0", (char *)0 };
		static char *a2[] = { "ifconfig", "lo0", "inet",
		    "127.0.0.1", (char *)0 };
		static char *a3[] = { "ifconfig", "lo0", "127.0.0.1",
		    (char *)0 };

		/*
		 * Bare form FIRST, on an interface with no address.  Run
		 * after the "inet" form it would inherit that one's result
		 * and prove nothing -- which is exactly the confusion the
		 * first version of this probe produced.
		 */
		printf("NETTEST IFC-STATUS %d\n", runifconfig(a1));
		readlo();
		printf("NETTEST IFC-BARE %d\n", runifconfig(a3));
		readlo();
		printf("NETTEST IFC-INET %d\n", runifconfig(a2));
		readlo();
	}

	r = configlo();
	if (r != 0) {
		printf("NETTEST NOLO\n");
		printf("NETTEST DONE\n");
		exit(1);
	}

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) {
		printf("NETTEST SOCKET %d\n", s);
		printf("NETTEST DONE\n");
		exit(1);
	}
	printf("NETTEST SOCKET %d\n", s);

	for (i = 0; i < sizeof(sa); i++)
		((char *)&sa)[i] = 0;
	sa.sin_family = AF_INET;
	setport(&sa.sin_port, 4711);
	setaddr(&sa.sin_addr, 0, 0, 0, 0);

	/*
	 * Bound wildcard, not to 127.0.0.1.  in_pcbbind's address check
	 * (ifa_ifwithaddr) is a property of the interface list rather than
	 * of delivery, and binding a specific address would make this test
	 * fail for a reason that has nothing to do with whether a packet
	 * travels lo0.  The first line of in_pcbbind already refuses when
	 * in_ifaddr is empty, so "lo0 has no address" is still caught --
	 * as EADDRNOTAVAIL, which is printed.
	 *
	 * The size is reported because in_pcbbind compares nam->m_len with
	 * sizeof(struct sockaddr_in) exactly and returns EINVAL otherwise;
	 * a struct that disagrees between the headers used here and the
	 * kernel is otherwise indistinguishable from a routing failure.
	 */
	printf("NETTEST SOCKADDR %d\n", sizeof(sa));
	if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		printf("NETTEST BIND-FAILED ERRNO %d\n", errno);
		printf("NETTEST DONE\n");
		exit(1);
	}
	printf("NETTEST BIND OK\n");

	setaddr(&sa.sin_addr, 127, 0, 0, 1);

	/*
	 * Send to the address we are bound to, so the datagram is its own
	 * destination: the source address the receiver sees must equal the
	 * address it was sent to, which is checkable.
	 */
	n = sendto(s, outbuf, sizeof(outbuf), 0,
		   (struct sockaddr *)&sa, sizeof(sa));
	printf("NETTEST SENT %d ERRNO %d\n", n, n < 0 ? errno : 0);
	if (n != sizeof(outbuf)) {
		printf("NETTEST SEND-SHORT\n");
		printf("NETTEST DONE\n");
		exit(1);
	}

	/*
	 * Wait for it asynchronously, so a lost packet reports itself
	 * instead of hanging the machine the gate booted.
	 */
	FD_ZERO(&rfds);
	FD_SET(s, &rfds);
	tv.tv_sec = 10;
	tv.tv_usec = 0;
	r = select(s + 1, &rfds, (fd_set *)0, (fd_set *)0, &tv);
	printf("NETTEST SELECT %d\n", r);
	if (r <= 0) {
		printf("NETTEST NOARRIVAL\n");
		printf("NETTEST DONE\n");
		exit(1);
	}

	fromlen = sizeof(from);
	for (i = 0; i < sizeof(inbuf); i++)
		inbuf[i] = 0;
	n = recvfrom(s, inbuf, sizeof(inbuf), 0,
		     (struct sockaddr *)&from, &fromlen);
	printf("NETTEST RECV %d\n", n);
	if (n < 0) {
		printf("NETTEST RECV-FAILED\n");
		printf("NETTEST DONE\n");
		exit(1);
	}

	/*
	 * The payload, byte for byte.  sizeof(outbuf) includes the null,
	 * and sendto was given that many bytes, so the comparison is exact.
	 */
	if (n != sizeof(outbuf)) {
		printf("NETTEST SHORT %d WANT %d\n", n, sizeof(outbuf));
		printf("NETTEST DONE\n");
		exit(1);
	}
	for (i = 0; i < n; i++) {
		if (inbuf[i] != outbuf[i]) {
			printf("NETTEST CORRUPT AT %d\n", i);
			printf("NETTEST DONE\n");
			exit(1);
		}
	}
	printf("NETTEST PAYLOAD-OK\n");

	/*
	 * And the source address, which is a different claim: the payload
	 * can arrive while the address the kernel reports is wrong.
	 */
	{
		char *p;

		p = (char *)&from.sin_addr;
		printf("NETTEST FROM %d.%d.%d.%d\n",
		    p[0] & 0xFF, p[1] & 0xFF, p[2] & 0xFF, p[3] & 0xFF);
		if ((p[0] & 0xFF) != 127 || (p[1] & 0xFF) != 0 ||
		    (p[2] & 0xFF) != 0 || (p[3] & 0xFF) != 1) {
			printf("NETTEST BADSOURCE\n");
			printf("NETTEST DONE\n");
			exit(1);
		}
	}

	printf("NETTEST OK\n");
	printf("NETTEST DONE\n");
	exit(0);
}
