/*
 * Copyright (c) 1994, Matthew E. Kimmel.
 *
 * Permission is hereby granted to use, copy, modify and distribute this
 * software provided that both the copyright notice and this permission
 * notice appear in all copies of the software, derivative works or
 * modified versions, and any portions thereof.
 */

/*
 * el.c -- the 3Com EtherLink (3C501) ethernet interface.
 *
 * The hardware model is NetBSD's: the register layout, the reset, the
 * transmit and receive sequences and the collision retry are from Matthew
 * E. Kimmel's sys/arch/i386/isa/if_el.c (and if_elreg.h, next door).  What
 * this port has to run it on is VirtualBox's 3C501 emulation
 * (src/VBox/Devices/Network/Dev3C501.cpp), which was read alongside the
 * NetBSD driver to confirm that each register access means what the driver
 * believes.  The software interface is 4.3BSD's, from vaxif/if_ec.c, the
 * same way we.c is written: 4.3BSD's ifnet has no if_start, so each driver
 * carries its own output routine and hands received packets to the
 * protocols by ethertype.
 *
 * The card is the simplest Ethernet interface a PC ever had, and the
 * reason it is here is that it is the ISA NIC VirtualBox emulates.  It is
 * also the oddest: one 2K packet buffer is shared between transmit and
 * receive, the buffer pointer is programmed by hand, and the receive
 * length is read back from the same pointer after a frame arrives.
 *
 * What is different from NetBSD's driver:
 *
 * 1. **No insb/outsb.**  This toolchain has no string I/O instructions
 *    (see the note in we.c), so the buffer window is read and written one
 *    byte at a time with inb()/outb().
 *
 * 2. **The probe reads the PROM but does not demand 3Com's vendor code.**
 *    A real 3C501 has 02:60:8c in the first three PROM bytes, and NetBSD's
 *    probe rejects a card that does not.  VirtualBox's 3C501 reports the
 *    VM's configured MAC address in the same PROM -- the VM run-vbox.sh
 *    makes has VirtualBox's 08:00:27 prefix -- so a vendor-code test would
 *    never pass there.  Presence is proved instead by the GP buffer
 *    pointer: it is a read/write register pair, and an empty ISA slot
 *    reads 0xff from every port and swallows every write.  The PROM is
 *    read after that test and anything but all-ones is believed.
 *
 * 3. **Transmit is synchronous.**  The transmit command is written with
 *    its detect bits clear, so the card raises no transmit interrupt; the
 *    driver writes the frame into the card's buffer, starts the transmit
 *    and waits for the transmit-busy bit to clear, with a bound, as
 *    NetBSD's el_xmit() does.  elstart() drains the output queue one frame
 *    at a time and puts the card back in receive mode after each.
 *
 * 4. **The boot self-test knows the card.**  The interrupt line the config
 *    gives (irq 5 here, chosen to stay clear of the NE2000 at 0x300; see
 *    KX386) is established from el_attach_all() next to we_attach_all(),
 *    and the probe's result is `el_present', which the self-test reads to
 *    decide which network lines it should expect.
 *
 * It is configured by the machine description's "device el0 at isa? port
 * 0x280 irq 5 flags 1".  No DMA is used: non-DMA transfers are the card's
 * normal mode.
 */

#include "param.h"
#include "systm.h"
#include "autoconf.h"		/* PROBE_OK / PROBE_ABSENT */
#include "mbuf.h"
#include "buf.h"
#include "socket.h"
#include "ioctl.h"
#include "errno.h"
#include "if.h"
#include "../netinet/in.h"
#include "../netinet/in_systm.h"
#include "../netinet/in_var.h"
#include "../netinet/ip.h"		/* struct ip, for the trailer length */
#include "../net/netisr.h"		/* NETISR_IP, schednetisr() */
#include "../netinet/if_ether.h"
#include "if_elreg.h"

/*
 * The ARP entry points and the loopback interface.  4.3BSD's if_ether.h
 * declares none of the arp functions -- each driver declares what it uses,
 * which is what if_ec.c does -- so the declarations live here for the same
 * reason.
 */
extern int	arpresolve();
extern int	arpinput();
extern int	arpwhohas();
extern struct ifnet loif;

/*
 * The driver's own entry points, declared before use, for the reason we.c
 * gives: this compiler has no implicit declaration of a function called
 * before it is defined when the function returns a pointer.
 */
int	elinit(), eloutput(), elioctl(), elreset(), elstart();
int	elprobe(), elattach(), elintr(), elintrline(), el_attach_all();
int	el_stop();
int	el_hardreset(), el_rxmode(), el_xmit(), el_read();
struct mbuf *elget();

/*
 * How many interfaces.  NEL comes from param.generated.h, which
 * config(8) derives from the machine description: "device el0"
 * makes it 1.
 */
#ifndef NEL
#define	NEL	1
#endif

/*
 * Frame sizes on the wire.  WIRE_MIN is NetBSD's ETHER_MIN_LEN: the
 * shortest frame the driver hands the card (the card appends the FCS).
 * WIRE_MAX is 14 header + 1500 payload + 4 FCS.
 */
#define	WIRE_MIN	64
#define	WIRE_MAX	1518

/*
 * A settling delay, without a timer to borrow.  Reading an I/O port is the
 * ISA idiom -- the same one we.c uses: 0x80 is the POST diagnostic port,
 * which nothing on a PC has ever decoded, so the read has no side effect.
 */
#define	el_delay(n)	{ register int el_i; \
			  for (el_i = 0; el_i < (n); el_i++) \
				(void) inb(0x80); }

struct el_softc {
	struct	arpcom el_ac;		/* interface + hardware address */
	int	el_port;		/* i/o base, as the config gave it */
	int	el_irq;			/* the line it raises */
	int	el_flags;		/* ELF_* below */
};

struct	el_softc el_softc[NEL];
int	el_present;

#define	ELF_PRESENT	0x01		/* probed and found */
#define	ELF_RUNNING	0x02		/* initialised */

/*
 * The staging buffers: one for a frame being received (the card's buffer
 * is read out before the driver does anything else with the card) and one
 * for a frame being transmitted (the card's buffer has to be loaded with
 * the frame contiguous before the transmit starts).  One per interface.
 */
static	u_char el_pbuf[NEL][WIRE_MAX];
static	u_char el_tbuf[NEL][WIRE_MAX];

/*
 * elprobe -- is there a 3C501 at this address?
 *
 * Reset the board, then prove that something answers by writing the GP
 * buffer pointer and reading it back.  An empty ISA slot reads 0xff from
 * every port and swallows every write, so the readback cannot pass there.
 * The station address is then read from the PROM window at EAW, which a
 * real card fills with 3Com's vendor code and VirtualBox with the VM's
 * configured MAC.
 */
elprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register struct el_softc *es = &el_softc[0];
	register int i;
	u_char addr[6];

	flags = flags;
	es->el_port = port;
	es->el_irq = irq;

	/* Reset the board, and take it out of reset. */
	outb(port + EL_AC, EL_AC_RESET);
	el_delay(200);
	outb(port + EL_AC, 0);
	el_delay(200);

	/*
	 * Presence: the GP buffer pointer is a read/write register pair.
	 * Use a value inside the 11 bits a real card implements and read
	 * both bytes back.
	 */
	outb(port + EL_GPBL, 0x34);
	outb(port + EL_GPBH, 0x02);
	if ((inb(port + EL_GPBL) & 0xff) != 0x34 ||
	    (inb(port + EL_GPBH) & 0xff) != 0x02)
		return (PROBE_ABSENT);

	/* The station address is in the PROM window, EAW. */
	outb(port + EL_GPBH, 0);
	for (i = 0; i < 6; i++) {
		outb(port + EL_GPBL, i);
		addr[i] = inb(port + EL_EAW) & 0xff;
	}
	if (addr[0] == 0xff && addr[1] == 0xff && addr[2] == 0xff)
		return (PROBE_ABSENT);
	bcopy((caddr_t)addr, (caddr_t)es->el_ac.ac_enaddr, (u_int)6);

	es->el_flags |= ELF_PRESENT;
	el_present = 1;
	return (PROBE_OK);
}

/*
 * elattach -- publish the interface.
 *
 * 4.3BSD's shape, from if_ec.c, as weattach is.
 */
elattach(port, unit)
	int port;
	int unit;
{
	register struct el_softc *es = &el_softc[unit];
	register struct ifnet *ifp = &es->el_ac.ac_if;

	port = port;
	ifp->if_unit = unit;
	ifp->if_name = "el";
	ifp->if_mtu = ETHERMTU;
	printf(" ethernet address %s", ether_sprintf(es->el_ac.ac_enaddr));
	ifp->if_flags = IFF_BROADCAST | IFF_NOTRAILERS;
	ifp->if_init = elinit;
	ifp->if_output = eloutput;
	ifp->if_ioctl = elioctl;
	ifp->if_reset = elreset;
	ifp->if_watchdog = 0;
	{
		extern int ifqmaxlen;

		ifp->if_snd.ifq_maxlen = ifqmaxlen;
	}
	if_attach(ifp);
}

/*
 * elreset -- reset the interface, as if_reset asks.
 */
elreset(unit)
	int unit;
{

	el_softc[unit].el_ac.ac_if.if_flags &= ~IFF_RUNNING;
	elinit(unit);
}

/*
 * el_stop -- take the interface down.
 */
el_stop(unit)
	int unit;
{
	register struct el_softc *es = &el_softc[unit];

	outb(es->el_port + EL_AC, EL_AC_HOST);
	es->el_flags &= ~ELF_RUNNING;
	es->el_ac.ac_if.if_flags &= ~IFF_RUNNING;
}

/*
 * el_hardreset -- reset the board and upload the station address.
 *
 * The card forgets the programmed address when it is reset; the driver
 * writes it back to the six address registers, which is what NetBSD's
 * el_hardreset does.
 */
el_hardreset(es)
	register struct el_softc *es;
{
	register int iobase = es->el_port;
	register int i;

	outb(iobase + EL_AC, EL_AC_RESET);
	el_delay(200);
	outb(iobase + EL_AC, 0);
	el_delay(200);
	for (i = 0; i < 6; i++)
		outb(iobase + i, es->el_ac.ac_enaddr[i]);
	return (0);
}

/*
 * el_rxmode -- program the receive command register for the interface's
 * mode.  Promiscuous accepts every address; otherwise own address and
 * broadcast.  The error conditions are enabled so a bad frame is reported
 * by the status register rather than silently accepted.
 */
el_rxmode(es)
	register struct el_softc *es;
{
	register int iobase = es->el_port;

	if (es->el_ac.ac_if.if_flags & IFF_PROMISC)
		outb(iobase + EL_RXC, EL_RXC_AGF | EL_RXC_DSHORT |
		    EL_RXC_DDRIB | EL_RXC_DOFLOW | EL_RXC_PROMISC);
	else
		outb(iobase + EL_RXC, EL_RXC_AGF | EL_RXC_DSHORT |
		    EL_RXC_DDRIB | EL_RXC_DOFLOW | EL_RXC_ABROAD);
	return (0);
}

/*
 * elinit -- program the card and start the receiver.
 *
 * Nothing to configure until an address has been assigned, as weinit says;
 * and a second init while running would throw away the card's state.
 */
elinit(unit)
	int unit;
{
	register struct el_softc *es = &el_softc[unit];
	register struct ifnet *ifp = &es->el_ac.ac_if;
	register int iobase = es->el_port;

	if (ifp->if_addrlist == (struct ifaddr *)0)
		return;
	if (ifp->if_flags & IFF_RUNNING)
		return;

	(void)el_hardreset(es);
	(void)el_rxmode(es);
	outb(iobase + EL_RBC, 0);
	outb(iobase + EL_TXC, 0);
	outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);

	es->el_flags |= ELF_RUNNING;
	ifp->if_flags |= IFF_RUNNING;
	elstart(ifp);
}

/*
 * eloutput -- hand a packet to the interface.
 *
 * 4.3BSD's idiom, from if_ec.c, exactly as weoutput.  The trailer path is
 * kept for the same reason: it is the only user of the ETHERTYPE_TRAIL
 * range.
 */
eloutput(ifp, m0, dst)
	register struct ifnet *ifp;
	struct mbuf *m0;
	struct sockaddr *dst;
{
	int type, s, error;
	u_char edst[6];
	struct in_addr idst;
	register struct el_softc *es = &el_softc[ifp->if_unit];
	register struct mbuf *m = m0;
	register struct ether_header *ec;
	register int off;
	struct mbuf *mcopy = (struct mbuf *)0;
	int usetrailers;

	if ((ifp->if_flags & (IFF_UP|IFF_RUNNING)) != (IFF_UP|IFF_RUNNING)) {
		error = ENETDOWN;
		goto bad;
	}

	switch (dst->sa_family) {

#ifdef INET
	case AF_INET:
		idst = ((struct sockaddr_in *)dst)->sin_addr;
		if (!arpresolve(&es->el_ac, m, &idst, edst, &usetrailers))
			return (0);		/* not resolved yet */
		if (!bcmp((caddr_t)edst, (caddr_t)etherbroadcastaddr,
		    sizeof (edst)))
			mcopy = m_copy(m, 0, (int)M_COPYALL);
		off = ntohs((u_short)mtod(m, struct ip *)->ip_len) - m->m_len;
		if (usetrailers && off > 0 && (off & 0x1ff) == 0 &&
		    m->m_off >= MMINOFF + 2 * sizeof (u_short)) {
			type = ETHERTYPE_TRAIL + (off>>9);
			m->m_off -= 2 * sizeof (u_short);
			m->m_len += 2 * sizeof (u_short);
			*mtod(m, u_short *) = ntohs((u_short)ETHERTYPE_IP);
			*(mtod(m, u_short *) + 1) = ntohs((u_short)m->m_len);
			goto gottrailertype;
		}
		type = ETHERTYPE_IP;
		off = 0;
		goto gottype;
#endif

	case AF_UNSPEC:
		ec = (struct ether_header *)dst->sa_data;
		bcopy((caddr_t)ec->ether_dhost, (caddr_t)edst, sizeof (edst));
		type = ec->ether_type;
		goto gottype;

	default:
		printf("el%d: can't handle af%d\n", ifp->if_unit,
		    dst->sa_family);
		error = EAFNOSUPPORT;
		goto bad;
	}

gottrailertype:
	/* Sent as a trailer: move the control packet to the end. */
	while (m->m_next)
		m = m->m_next;
	m->m_next = m0;
	m = m0->m_next;
	m0->m_next = 0;
	m0 = m;

gottype:
	/*
	 * Add the link-level header, allocating an mbuf for it if the first
	 * one has no room in front of its data.
	 */
	if (m->m_off > MMAXOFF ||
	    MMINOFF + sizeof (struct ether_header) > m->m_off) {
		m = m_get(M_DONTWAIT, MT_HEADER);
		if (m == 0) {
			error = ENOBUFS;
			goto bad;
		}
		m->m_next = m0;
		m->m_off = MMINOFF;
		m->m_len = sizeof (struct ether_header);
	} else {
		m->m_off -= sizeof (struct ether_header);
		m->m_len += sizeof (struct ether_header);
	}
	ec = mtod(m, struct ether_header *);
	bcopy((caddr_t)edst, (caddr_t)ec->ether_dhost, sizeof (edst));
	bcopy((caddr_t)es->el_ac.ac_enaddr, (caddr_t)ec->ether_shost,
	    sizeof (ec->ether_shost));
	ec->ether_type = htons((u_short)type);

	/* Queue it and start the transmitter. */
	s = splimp();
	if (IF_QFULL(&ifp->if_snd)) {
		IF_DROP(&ifp->if_snd);
		error = ENOBUFS;
		goto qfull;
	}
	IF_ENQUEUE(&ifp->if_snd, m);
	elstart(ifp);
	splx(s);
	return (mcopy ? looutput(&loif, mcopy, dst) : 0);

qfull:
	m0 = m;
	splx(s);
bad:
	m_freem(m0);
	if (mcopy)
		m_freem(mcopy);
	return (error);
}

/*
 * el_xmit -- start the transmit of a frame already in the card's buffer.
 *
 * The GP pointer is set to the start of the frame (the top of the 2K
 * buffer, 2048 - len, which is how the card learns the length), and the
 * aux command is written with "transmit then receive".  The transmit-busy
 * bit is then polled with a bound, as NetBSD's el_xmit does: the card has
 * no transmit-complete interrupt a driver can use here.
 *
 * Returns 0 when the card reports it is no longer busy, -1 on timeout
 * (the error is counted here, once per attempt).
 */
el_xmit(es, len)
	register struct el_softc *es;
	int len;
{
	register int iobase = es->el_port;
	register int gpl;
	int i;

	gpl = EL_BUFSIZ - len;
	outb(iobase + EL_GPBL, gpl & 0xff);
	outb(iobase + EL_GPBH, (gpl >> 8) & 0xff);
	outb(iobase + EL_AC, EL_AC_TXFRX);
	i = 20000;
	while ((inb(iobase + EL_AS) & EL_AS_TXBUSY) && i > 0)
		i--;
	if (i == 0) {
		es->el_ac.ac_if.if_oerrors++;
		return (-1);
	}
	return (0);
}

/*
 * elstart -- copy one frame from the output queue to the card and send it.
 *
 * The 3C501 has one buffer for everything: the frame is assembled in
 * the transmit staging buffer, the card is put into host-buffer mode, the
 * frame is written into the top of the 2K buffer, and el_xmit() starts the
 * transmit.  A collision
 * is retried up to 15 times, as NetBSD's el_start does.  The receiver is
 * back on before the next frame, and the loop ends when the queue is
 * empty.
 */
elstart(ifp)
	register struct ifnet *ifp;
{
	register struct el_softc *es = &el_softc[ifp->if_unit];
	register int iobase = es->el_port;
	register u_char *tb = el_tbuf[ifp->if_unit];
	struct mbuf *m, *m0;
	int i, len, retries, done;

	if ((ifp->if_flags & IFF_RUNNING) == 0)
		return;

	for (;;) {
		IF_DEQUEUE(&ifp->if_snd, m0);
		if (m0 == 0)
			return;

		/* Disable the receiver: the shared buffer is ours now. */
		outb(iobase + EL_AC, EL_AC_HOST);
		outb(iobase + EL_RBC, 0);

		/* Build the frame in one contiguous buffer. */
		len = 0;
		for (m = m0; m != 0; m = m->m_next) {
			register int n = m->m_len;

			if (len + n > WIRE_MAX)
				n = WIRE_MAX - len;
			if (n > 0) {
				bcopy(mtod(m, caddr_t),
				    (caddr_t)(tb + len), (u_int)n);
				len += n;
			}
			if (len >= WIRE_MAX)
				break;
		}
		m_freem(m0);

		if (len <= 0)
			continue;
		if (len < WIRE_MIN) {
			for (i = len; i < WIRE_MIN; i++)
				tb[i] = 0;
			len = WIRE_MIN;
		}

		/* Load the frame into the top of the card's buffer. */
		i = EL_BUFSIZ - len;
		outb(iobase + EL_GPBL, i & 0xff);
		outb(iobase + EL_GPBH, (i >> 8) & 0xff);
		for (i = 0; i < len; i++)
			outb(iobase + EL_BUF, tb[i]);

		/* Transmit; a collision is retried. */
		retries = 0;
		done = 0;
		while (!done) {
			if (el_xmit(es, len) < 0) {
				done = -1;
				break;
			}
			i = inb(iobase + EL_TXS) & 0xff;
			if ((i & EL_TXS_READY) == 0) {
				ifp->if_oerrors++;
				if ((i & (EL_TXS_COLL | EL_TXS_COLL16)) != 0 &&
				    (i & EL_TXS_COLL16) == 0 && retries < 15) {
					retries++;
					outb(iobase + EL_AC, EL_AC_HOST);
				} else
					done = 1;
			} else {
				ifp->if_opackets++;
				done = 1;
			}
		}
		if (done == -1)
			continue;

		/*
		 * Back to receive: the status read clears the interrupt, and
		 * the command puts the card in receive mode with the
		 * interrupt enabled.
		 */
		(void)inb(iobase + EL_AS);
		outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
	}
}

/*
 * elintr -- the controller's interrupt service routine.
 *
 * From NetBSD's elintr, with the string I/O replaced by a byte loop.  The
 * card is in receive mode with its interrupt enabled; a completed receive
 * lowers the receive-busy bit and raises the line.  The receive status is
 * read (which clears the interrupt and lets the card receive again), the
 * length is the receive buffer pointer, and the frame is read out of the
 * buffer window.
 */
elintr(unit)
	int unit;
{
	register struct el_softc *es = &el_softc[unit];
	register int iobase = es->el_port;
	register struct ifnet *ifp = &es->el_ac.ac_if;
	register u_char *pb = el_pbuf[unit];
	int stat, rxstat, len, done, i;

	stat = inb(iobase + EL_AS) & 0xff;
	if (stat & EL_AS_RXBUSY) {
		/* Nothing received yet: just re-arm. */
		(void)inb(iobase + EL_RXC);
		outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
		return (0);
	}

	done = 0;
	while (!done) {
		rxstat = inb(iobase + EL_RXS) & 0xff;
		if (rxstat & EL_RXS_STALE) {
			(void)inb(iobase + EL_RXC);
			outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
			return (1);
		}

		/* Overflow: reset the board and start receiving again. */
		if ((rxstat & EL_RXS_NOFLOW) == 0) {
			(void)el_hardreset(es);
			(void)el_rxmode(es);
			(void)inb(iobase + EL_AS);
			outb(iobase + EL_RBC, 0);
			(void)inb(iobase + EL_RXC);
			outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
			return (1);
		}

		/* Incoming packet.  The length is the receive pointer. */
		len = inb(iobase + EL_RBL) & 0xff;
		len |= (inb(iobase + EL_RBH) & 0xff) << 8;
		outb(iobase + EL_AC, EL_AC_HOST);

		if (len <= sizeof (struct ether_header) || len > WIRE_MAX) {
			(void)el_rxmode(es);
			(void)inb(iobase + EL_AS);
			outb(iobase + EL_RBC, 0);
			(void)inb(iobase + EL_RXC);
			outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
			return (1);
		}

		ifp->if_ipackets++;

		/* Read the frame out of the card's buffer. */
		outb(iobase + EL_GPBL, 0);
		outb(iobase + EL_GPBH, 0);
		for (i = 0; i < len; i++)
			pb[i] = inb(iobase + EL_BUF) & 0xff;
		outb(iobase + EL_RBC, 0);
		outb(iobase + EL_AC, EL_AC_RX);

		/*
		 * Give the frame to the protocols.  el_read() is we_read()'s
		 * shape: the length passed is what follows the ethernet
		 * header, which is how weintr() calls it too.
		 */
		el_read(es, (caddr_t)pb,
		    len - sizeof (struct ether_header));

		/* Another packet may have arrived while this one was read. */
		stat = inb(iobase + EL_AS) & 0xff;
		if ((stat & EL_AS_RXBUSY) == 0)
			done = 0;		/* rescan */
		else
			done = 1;
	}

	(void)inb(iobase + EL_RXC);
	outb(iobase + EL_AC, EL_AC_IRQE | EL_AC_RX);
	return (1);
}

/*
 * el_read -- decapsulate one frame and give it to the protocol.
 *
 * 4.3BSD's dispatch, from if_ec.c's ecintr via we.c's we_read: strip the
 * trailer if the type says so, build the mbufs, and look at the ethertype.
 */
el_read(es, buf, len)
	register struct el_softc *es;
	char *buf;
	int len;
{
	register struct ether_header *eh;
	struct mbuf *m;
	int off, resid;
	register struct ifqueue *inq;

	eh = (struct ether_header *)buf;
	eh->ether_type = ntohs((u_short)eh->ether_type);
#define	eldataaddr(eh, off, type)	((type)(((caddr_t)((eh)+1)+(off))))
	if (eh->ether_type >= ETHERTYPE_TRAIL &&
	    eh->ether_type < ETHERTYPE_TRAIL+ETHERTYPE_NTRAILER) {
		off = (eh->ether_type - ETHERTYPE_TRAIL) * 512;
		if (off >= ETHERMTU)
			return;			/* sanity */
		eh->ether_type = ntohs(*eldataaddr(eh, off, u_short *));
		resid = ntohs(*(eldataaddr(eh, off+2, u_short *)));
		if (off + resid > len)
			return;			/* sanity */
		len = off + resid;
	} else
		off = 0;

	if (len == 0)
		return;

	m = elget(buf, len, off, &es->el_ac.ac_if);
	if (m == 0)
		return;

	if (off) {
		register struct ifnet *ifp;

		ifp = *(mtod(m, struct ifnet **));
		m->m_off += 2 * sizeof (u_short);
		m->m_len -= 2 * sizeof (u_short);
		*(mtod(m, struct ifnet **)) = ifp;
	}

	switch (eh->ether_type) {

#ifdef INET
	case ETHERTYPE_IP:
		schednetisr(NETISR_IP);
		inq = &ipintrq;
		break;

	case ETHERTYPE_ARP:
		arpinput(&es->el_ac, m);
		return;
#endif

	default:
		m_freem(m);
		return;
	}

	if (IF_QFULL(inq)) {
		IF_DROP(inq);
		m_freem(m);
		return;
	}
	IF_ENQUEUE(inq, m);
}

/*
 * elget -- build an mbuf chain from a received frame.
 *
 * 4.3BSD's ecget, from we.c: MGET/MCLGET with m_off, and the interface
 * pointer prepended to the first mbuf because that is what 4.3BSD's input
 * path expects to find.
 */
struct mbuf *
elget(buf, totlen, off0, ifp)
	caddr_t buf;
	int totlen, off0;
	struct ifnet *ifp;
{
	register struct mbuf *m;
	struct mbuf *top = 0, **mp = &top;
	register int off = off0, len;
	register u_char *cp;

	buf += sizeof (struct ether_header);
	cp = (u_char *)buf;
	if (off) {
		cp += off + 2 * sizeof (u_short);
		totlen -= 2 * sizeof (u_short);
	}

	while (totlen > 0) {
		register u_char *mcp;

		MGET(m, M_DONTWAIT, MT_DATA);
		if (m == 0)
			goto bad;
		len = totlen;
		if (ifp)
			len += sizeof (ifp);
		if (len >= NBPG) {
			MCLGET(m);
			if (m->m_len == CLBYTES)
				m->m_len = len = MIN(len, CLBYTES);
			else
				m->m_len = len = MIN(MLEN, len);
		} else {
			m->m_len = len = MIN(MLEN, len);
			m->m_off = MMINOFF;
		}
		mcp = mtod(m, u_char *);
		if (ifp) {
			*(mtod(m, struct ifnet **)) = ifp;
			mcp += sizeof (ifp);
			len -= sizeof (ifp);
			ifp = (struct ifnet *)0;
		}
		bcopy((caddr_t)cp, (caddr_t)mcp, (u_int)len);
		cp += len;
		*mp = m;
		mp = &m->m_next;
		totlen -= len;
	}
	return (top);
bad:
	m_freem(top);
	return ((struct mbuf *)0);
}

/*
 * elioctl -- set the interface address and flags.
 *
 * 4.3BSD's, from if_ec.c via we.c's weioctl: without SIOCSIFADDR the card
 * is never initialised, and without SIOCSIFFLAGS ifconfig up does nothing.
 */
elioctl(ifp, cmd, data)
	register struct ifnet *ifp;
	int cmd;
	caddr_t data;
{
	register struct ifaddr *ifa = (struct ifaddr *)data;
	register struct el_softc *es = &el_softc[ifp->if_unit];
	int s = splimp(), error = 0;

	switch (cmd) {

	case SIOCSIFADDR:
		ifp->if_flags |= IFF_UP;

		switch (ifa->ifa_addr.sa_family) {
#ifdef INET
		case AF_INET:
			elinit(ifp->if_unit);	/* before arpwhohas */
			es->el_ac.ac_ipaddr = IA_SIN(ifa)->sin_addr;
			arpwhohas(&es->el_ac, &IA_SIN(ifa)->sin_addr);
			break;
#endif
		default:
			elinit(ifp->if_unit);
			break;
		}
		break;

	case SIOCSIFFLAGS:
		if ((ifp->if_flags & IFF_UP) == 0 &&
		    ifp->if_flags & IFF_RUNNING)
			el_stop(ifp->if_unit);
		else if (ifp->if_flags & IFF_UP &&
		    (ifp->if_flags & IFF_RUNNING) == 0)
			elinit(ifp->if_unit);
		break;

	default:
		error = EINVAL;
	}
	splx(s);
	return (error);
}

/*
 * el_attach_all -- publish every interface the probe found.
 *
 * This kernel's autoconfiguration has no attach table: isa_attach() calls
 * each driver's probe and stops there.  So a driver that needs if_attach()
 * has to be asked, and main() asks, alongside we_attach_all() and before
 * domaininit(), which is where 4.3BSD's config does it.
 */
el_attach_all()
{
	register int unit;
	extern int intr_establish();

	for (unit = 0; unit < NEL; unit++) {
		if ((el_softc[unit].el_flags & ELF_PRESENT) == 0)
			continue;
		elattach(el_softc[unit].el_port, unit);
		(void)intr_establish(el_softc[unit].el_irq, elintrline, "el",
		    INTR_NET);
	}
}

/*
 * elintrline -- the dispatcher's entry point.
 *
 * int(er)rupt.c hands over the LINE; elintr() takes a UNIT.  The mapping
 * is by the line the config gave each card, as weintrline does it.
 */
elintrline(irq)
	int irq;
{
	register int unit;

	for (unit = 0; unit < NEL; unit++)
		if ((el_softc[unit].el_flags & ELF_PRESENT) &&
		    el_softc[unit].el_irq == irq) {
			elintr(unit);
			return (0);
		}
	return (0);
}
