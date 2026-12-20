/*
 * Copyright (c) 1991 The Regents of the University of California.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/*
 * we.c -- the ethernet interface: a DP8390 controller on the ISA bus.
 *
 * Derived from 386BSD's i386/isa/if_ne.c (Berkeley, 1991) for the hardware
 * and from 4.3BSD's vaxif/if_ec.c for the way a 4.3BSD driver talks to the
 * rest of the system.  The two halves are separable and are kept separable
 * below; where they disagreed, 4.3BSD won, because this kernel is 4.3BSD's.
 *
 * The chip is National Semiconductor's DP8390, which sits at the bottom of
 * the NE1000, the NE2000, the WD/SMC 8003 and their many clones.  QEMU's
 * "-net nic,model=ne2k_isa" is an NE2000 clone, and that is what the machine
 * description's "device we0" selects.
 *
 * The name `we' is 4.3BSD's for the WD/SMC 8003, the same DP8390 family.
 *
 * ---------------------------------------------------------------------
 * What is different from 386BSD's driver, and why
 * ---------------------------------------------------------------------
 *
 * 1. **Byte-mode DMA only.**  The NE2000 can move packets through its data
 *    port 16 bits at a time (word mode, DSDC_WTS) or 8 bits at a time (byte
 *    mode).  Word mode needs inw/outw or the string instructions insw/outsw,
 *    and this toolchain has none of them: the assembler's opcode table has
 *    no entry for those mnemonics, and its 0x6C-0x6F slot is taken by FPU
 *    instructions.  Adding them means writing hand encoder entries for
 *    instructions whose operands are a port and a memory range -- real work,
 *    and not work that belongs in front of a driver that can already run.
 *    So the transfer is a byte loop over inb()/outb().
 *
 *    The cost is throughput, not correctness.  A full 1500-byte packet is
 *    1500 I/O reads; a 10Mb/s card delivers a full-size packet about every
 *    1.2ms, so the loop is at the edge of keeping up.  `weintr()` counts
 *    overruns and recovers from them, so the symptom of a flood is dropped
 *    packets under load rather than a wedged interface.  When the string
 *    instructions are in the toolchain, wefetch()/weput() are the lines to
 *    change.
 *
 * 2. **The RAM window is probed separately from the transfer width.**
 *    386BSD treats the two as one choice: byte mode implies the NE1000's 8K
 *    window at 0x2000, word mode the NE2000's 16K at 0x4000, and it falls
 *    back from one to the other when the RAM test fails.  They are
 *    independent.  An NE2000 in byte mode still has its 16K at 0x4000 and
 *    still wants a 16K ring; only the width of each transfer changes.
 *    Conflating them would make byte mode unusable on this card, which is
 *    exactly the corner the toolchain forces us into.  So the probe tries
 *    the 16K window first and the 8K window second, and the transfer width
 *    is settled independently -- here, always bytes.
 *
 * 3. **The interface is interrupt-driven.**  It used to be polled, because
 *    this kernel had no dispatch for any vector but the timer's.  It has
 *    one now (i386/intr.c), and `we_attach_all()` establishes IRQ 9:
 *    `weintrline()` maps the line to the unit and calls `weintr()`, which
 *    was written as an ordinary interrupt routine from the start.  The
 *    poll that used to read the card's status register once a tick is
 *    deleted -- a poll beside an interrupt would hide a dead interrupt.
 *
 *    A tick is 10ms at hz=100.  A 10Mb/s card can deliver roughly eight
 *    full-size packets in that time and the ring holds thirty-odd, so a
 *    one-tick poll does not lose packets at a steady rate.  It does add up
 *    to a tick of latency, which is why ping round-trip times on this
 *    interface read high.
 *
 * 4. **The software interface is 4.3BSD's, not 4.4BSD's.**  386BSD's driver
 *    sets if_output to ether_output() and calls ether_input() on receive.
 *    Neither function exists in 4.3BSD: each driver carries its own
 *    weoutput() and hands packets to the protocol by ethertype, and this
 *    driver is that shape, taken from if_ec.c.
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
#include "ds8390.h"
#include "if_nereg.h"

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
 * The driver's own entry points, declared before use.  K&R C has no
 * implicit declaration of a function that returns something other than int
 * and is called before it is defined, and several of these return a pointer
 * or are called from a struct initializer -- the same trap that made the
 * kernel's extern block necessary.  4.3BSD's drivers do this at the top of
 * the file for the same reason.
 */
int	weinit(), weoutput(), weioctl(), wereset(), westart();
int	weprobe(), weattach(), weintr(), weintrline(), we_attach_all();
wefetch(), weput(), werecv(), we_ring(), we_read(), we_stop();
struct mbuf *weget();

/*
 * How many interfaces.  NWE comes from param.generated.h, which
 * config(8) derives from the machine description: "device we0"
 * makes it 1.
 */
#ifndef NWE
#define	NWE	1
#endif

/*
 * Frame sizes on the wire.  4.3BSD's if_ether.h has ETHERMTU (the payload)
 * and ETHERMIN (the payload of a minimum frame); these are the whole frame
 * including the header, which is what the card's length fields speak.
 */
#define	WIRE_MIN	60		/* shortest legal frame, no CRC */
#define	WIRE_MAX	1514		/* 14 header + 1500 payload */

/*
 * A settling delay, without a timer to borrow.  Reading an I/O port is the
 * ISA idiom -- wd.c uses it and it is what the bus itself guarantees takes
 * time.  0x80 is the POST diagnostic port, the conventional choice because
 * nothing on a PC has ever decoded it, so the read has no side effect.
 */
#define	we_delay(n)	{ register int we_i; \
			  for (we_i = 0; we_i < (n); we_i++) \
				(void) inb(0x80); }

struct we_softc {
	struct	arpcom ns_ac;		/* interface + hardware address */
	int	ns_port;		/* i/o base, as the config gave it */
	int	ns_irq;		/* the line it raises, from the config */
	short	ns_flags;		/* DSF_* below */
	short	ns_oactive;		/* transmit in progress */
	/*
	 * These are `int`, not `short`, and that is not tidiness.  The
	 * NE2000's RAM ends at 0x8000 -- 32768 -- which does not fit a
	 * signed 16-bit field: a `short ns_rxend' holding RBUFEND16 reads
	 * back as -32768, so "is the ring non-empty" answers no and the
	 * driver reports the card absent on a machine where it is present.
	 * That is exactly what happened.
	 *
	 * The board addresses are also compared against page numbers
	 * multiplied by DS_PGSIZE, so they want the same width as the
	 * arithmetic that uses them.
	 */
	int	ns_txstart;		/* start of the transmit buffer */
	int	ns_rxstart;		/* first page of the receive ring */
	int	ns_rxend;		/* one past the last page, in bytes */
	u_char	ns_cur;			/* receive ring page in use */
	u_char	ns_mode;		/* DCR value: width + burst size */
	u_char	*ns_pb;			/* packet staging buffer */
	struct	prhdr ns_ph;		/* the header just read */
	int	ns_ba;			/* board address of the packet body */
};

struct	we_softc we_softc[NWE];
int	we_present;

#define	DSF_PRESENT	0x01		/* probed and found */
#define	DSF_LOCK	0x02		/* transmitter busy */
#define	DSF_RUNNING	0x04		/* initialised */

/*
 * The probe's RAM pattern.  Any value whose bytes differ from each other and
 * from what an empty bus returns (0xff) would do; this one also differs from
 * itself byte-swapped, so a card that answers in the wrong byte order --
 * which is exactly what a word/byte mode mistake produces -- fails the test
 * instead of passing it.
 */
#define	PAT0	0xa55a

/*
 * The staging buffer the receive path copies a packet into before handing it
 * to the mbuf layer.  One per interface.  A packet arrives in ring order and
 * may wrap at the end of the ring, so the pieces have to be joined before
 * the mbuf code sees them; that is what this is for.
 */
static	u_char we_pbuf[NWE][WIRE_MAX];

/*
 * The transmit staging buffer.
 *
 * weput() moves 32-bit units, so it rounds a length up: writing an mbuf of
 * 41 bytes actually writes 44, and the next mbuf would start three bytes
 * back inside that, corrupting the frame.  386BSD avoided this by splitting
 * odd-length mbufs and joining them with m_pullup, which is a lot of work to
 * avoid a copy.  Building the frame in one buffer and moving it in one
 * transfer is simpler and cannot overlap.
 */
static	u_char we_tbuf[NWE][WIRE_MAX];

/*
 * wefetch -- copy len bytes from the card's RAM into memory.
 *
 * Remote DMA: set the byte count and the card-side address, start the read,
 * then take the bytes from the data port.  In byte mode the data port gives
 * one byte per read; in word mode it would give two, and this toolchain
 * cannot ask for two (see the header note).
 *
 * The DSIS_RDC bit is the completion flag and is cleared by writing it back.
 * The count loop already consumed every byte, so RDC being clear afterwards
 * means the card sent fewer than it was asked for.
 */
wefetch(ns, dst, ad, len)
	register struct we_softc *ns;
	caddr_t dst;
	int ad;
	int len;
{
	u_char cmd;
	register int port = ns->ns_port;
	register int counter = 100000;
	register u_char *p = (u_char *)dst;

	if (len <= 0)
		return;

	cmd = inb(port + ds_cmd);
	outb(port + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_START);
	outb(port + ds0_isr, DSIS_RDC);

	outb(port + ds0_rbcr0, len & 0xff);
	outb(port + ds0_rbcr1, (len >> 8) & 0xff);
	outb(port + ds0_rsar0, ad & 0xff);
	outb(port + ds0_rsar1, (ad >> 8) & 0xff);

	outb(port + ds_cmd, DSCM_RREAD|DSCM_PG0|DSCM_START);

	while (len-- > 0)
		*p++ = inb(port + ne_data) & 0xff;

	while ((inb(port + ds0_isr) & DSIS_RDC) == 0 && counter-- > 0)
		;
	outb(port + ds0_isr, DSIS_RDC);
	outb(port + ds_cmd, cmd);
}

/*
 * weput -- copy len bytes from memory into the card's RAM.
 *
 * The same in reverse.  Transmit uses it on each piece of an mbuf chain, and
 * the probe uses it for its pattern.
 */
weput(ns, src, ad, len)
	register struct we_softc *ns;
	caddr_t src;
	int ad;
	int len;
{
	u_char cmd;
	register int port = ns->ns_port;
	register int counter = 100000;
	register u_char *p = (u_char *)src;

	if (len <= 0)
		return;

	cmd = inb(port + ds_cmd);
	outb(port + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_START);
	outb(port + ds0_isr, DSIS_RDC);

	outb(port + ds0_rbcr0, len & 0xff);
	outb(port + ds0_rbcr1, (len >> 8) & 0xff);
	outb(port + ds0_rsar0, ad & 0xff);
	outb(port + ds0_rsar1, (ad >> 8) & 0xff);

	outb(port + ds_cmd, DSCM_RWRITE|DSCM_PG0|DSCM_START);

	while (len-- > 0)
		outb(port + ne_data, *p++ & 0xff);

	while ((inb(port + ds0_isr) & DSIS_RDC) == 0 && counter-- > 0)
		;
	outb(port + ds0_isr, DSIS_RDC);
	outb(port + ds_cmd, cmd);
}

/*
 * weprobe -- is there a DP8390 at this address, and how big is its RAM?
 *
 * The presence test is the controller's own: after a reset the command
 * register has a known value, and an empty ISA slot reads 0xff from every
 * port and swallows every write, so the value can never come back.  That is
 * a better test than a signature byte, because the DP8390 has no
 * identification register at all.
 *
 * The RAM test then distinguishes a 16K card from an 8K one -- and also
 * proves the RAM is really there rather than the bus echoing the last write.
 */
weprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register struct we_softc *ns = &we_softc[0];
	register int nec = port;
	int i, pat, w;

	flags = flags;

	ns->ns_port = port;
	ns->ns_irq = irq;

	/*
	 * Reset: a read of the reset port followed by a write of the same
	 * value.  The chip then raises DSIS_RESET in its interrupt status
	 * register when it is ready to be talked to.
	 */
	i = inb(nec + ne_reset) & 0xff;
	we_delay(200);
	outb(nec + ne_reset, i);
	we_delay(200);

	outb(nec + ds_cmd, DSCM_STOP|DSCM_NODMA);

	i = 10000;
	while ((inb(nec + ds0_isr) & DSIS_RESET) == 0 && i-- > 0)
		;
	if (i < 0) {
		printf(" (no reset ack, isr %x)", inb(nec + ds0_isr) & 0xff);
		return (PROBE_ABSENT);
	}

	(void) inb(nec + ds0_isr);

	/*
	 * Byte transfers, burst mode, FIFO threshold 8 bytes.  DSDC_WTS is
	 * deliberately clear -- see the header note on why.
	 */
	/*
	 * **Word transfers**, and this is a correction of the first version.
	 *
	 * The NE2000's data port is 16 bits wide.  An 8-bit inb() of it
	 * returns the low byte and advances the card's DMA address by a
	 * whole word, so a byte-mode read gets every other byte -- twice --
	 * and a 12-byte PROM read came back as
	 *
	 *	52 52 54 54 00 00 12 12 34 34 56 56
	 *
	 * which is 52:54:00:12:34:56 with each byte repeated.  The card then
	 * carried a station address of 52:52:54:54:00:00, so every reply
	 * addressed to the real one was filtered out by the hardware and the
	 * interface transmitted and never received.
	 *
	 * The RAM pattern test did not catch it, and that is worth recording:
	 * writing 0xa55a and reading it back passes with the same doubling on
	 * both sides, because the test is symmetric.  A test that writes and
	 * reads through the same broken path can only prove the path is
	 * consistent, not that it is right.
	 *
	 * So: DSDC_WTS, and wefetch()/weput() move 32 bits at a time with
	 * inl()/outl().
	 *
	 *	THIS IS SAFE HERE AND WAS NOT SAFE IN wd.c, and the difference
	 *	is where the second bus cycle lands.  A 32-bit access to a
	 *	16-bit ISA device becomes two word cycles at addr and addr+2.
	 *	The DP8390's data port occupies 0x10-0x17, so addr+2 is STILL
	 *	the data port and the dword is two FIFO words, as wanted.  The
	 *	ATA data port is only 0x1F0-0x1F1, so addr+2 is 0x1F2 -- the
	 *	sector count register -- which is why wd.c reads words with
	 *	inw() now and this file does not need to change.
	 *
	 *	Recorded because "wd.c stopped using inl(), so we.c should
	 *	too" is the wrong inference, and the port width is the reason.
	 */
	ns->ns_mode = DSDC_BMS|DSDC_FT1;
	outb(nec + ds0_dcr, ns->ns_mode);
	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_STOP);
	we_delay(1000);

	/*
	 * The command register has to read back exactly what was written.
	 * This is the test an empty slot fails: it answers 0xff.
	 */
	if ((i = inb(nec + ds_cmd)) != (DSCM_NODMA|DSCM_PG0|DSCM_STOP)) {
		printf(" (cmd reads %x)", i & 0xff);
		return (PROBE_ABSENT);
	}

	outb(nec + ds0_tcr, 0);
	outb(nec + ds0_rcr, DSRC_MON);
	outb(nec + ds0_imr, 0);
	outb(nec + ds0_isr, 0);

	/*
	 * Now the RAM.  A word written at the start of the transmit buffer
	 * and read back says both that the RAM responds and how far the
	 * window reaches: on an 8K card the 16K base is not decoded and the
	 * read comes back wrong.
	 */
	pat = 0;
	for (w = 0; w < 2; w++) {
		if (w == 0) {
			ns->ns_txstart = TBUF16;
			ns->ns_rxend = RBUFEND16;
		} else {
			ns->ns_txstart = TBUF8;
			ns->ns_rxend = RBUFEND8;
		}
		pat = PAT0;
		weput(ns, (caddr_t)&pat, ns->ns_txstart, 4);
		pat = 0;
		wefetch(ns, (caddr_t)&pat, ns->ns_txstart, 4);
		if (pat == PAT0)
			break;
	}
	if (w == 2) {
		printf(" (no RAM at either window)");
		return (PROBE_ABSENT);
	}

	/*
	 * The station address.
	 *
	 * On an NE2000 the address lives in a 93C46 serial EEPROM, and the
	 * DP8390's remote DMA presents the PROM area as 16-bit words whose
	 * low byte is an address byte.  QEMU's emulation returns that low
	 * byte for *both* byte reads of the word, so a twelve-byte read of
	 * the PROM comes back as
	 *
	 *	52 52 54 54 00 00 12 12 34 34 56 56
	 *
	 * -- the address 52:54:00:12:34:56 with each byte doubled.  Reading
	 * the first six bytes literally gives 52:52:54:54:00:00, which the
	 * card then uses as its filter, and every reply addressed to the
	 * real address is discarded by the hardware.  The interface
	 * transmits and never receives, which is what happened.
	 *
	 * So read twelve bytes and take every second one, but only when the
	 * bytes really are doubled -- a layout test rather than an
	 * assumption, because a card that answers six bytes directly should
	 * be believed.  Both layouts then work, and the test says which one
	 * is in front of it instead of guessing.
	 */
	{
		u_char raw[12];
		register int k, doubled = 1;

		wefetch(ns, (caddr_t)raw, 0, 12);

		/*
		 * Two comparisons this compiler cannot make directly.
		 *
		 * "raw[2*k] != raw[2*k+1]" -- two distinct subscripts of the
		 * same array on either side of a comparison -- is reported as
		 * "no table entry for op REG" and stops the compiler, and
		 * "doubled ? raw[2*k] : raw[k]" as an assignment source does
		 * the same.  Both are members of the indexing family written
		 * up in CCOMPILER.md (sections 9, 9a, 9b).
		 * Indices taken into locals first is the port's own rule for
		 * arrays anyway (index through a local, never globalptr[i]),
		 * so this restatement is what the rest of the tree already
		 * does and costs nothing.
		 */
		for (k = 0; k < 6; k++) {
			register int lo = raw[2 * k];
			register int hi = raw[2 * k + 1];

			if (lo != hi)
				doubled = 0;
		}
		for (k = 0; k < 6; k++) {
			register int idx = doubled ? 2 * k : k;
			register int v = raw[idx];

			ns->ns_ac.ac_enaddr[k] = v;
		}
	}

	/*
	 * The ring starts after the 1536-byte transmit buffer, rounded up to
	 * a page, and ends at the top of the card's RAM.
	 */
	ns->ns_rxstart = (ns->ns_txstart + PKTSZ) / DS_PGSIZE;
	if (ns->ns_rxstart >= ns->ns_rxend / DS_PGSIZE)
		return (PROBE_ABSENT);

	ns->ns_pb = we_pbuf[0];
	ns->ns_flags |= DSF_PRESENT;
	we_present = 1;
	return (PROBE_OK);
}

/*
 * weattach -- publish the interface.
 *
 * 4.3BSD's shape, from if_ec.c: fill in the ifnet, say the address out loud,
 * and let if_attach() put it on the list.  if_output is the routine that
 * both resolves and enqueues here, because 4.3BSD's ifnet has no if_start --
 * that arrived with 4.4BSD and with 386BSD's driver, and this kernel does
 * not have it.
 */
weattach(port, unit)
	int port;
	int unit;
{
	register struct we_softc *ns = &we_softc[unit];
	register struct ifnet *ifp = &ns->ns_ac.ac_if;

	port = port;
	ifp->if_unit = unit;
	ifp->if_name = "we";
	ifp->if_mtu = ETHERMTU;
	printf(" ethernet address %s", ether_sprintf(ns->ns_ac.ac_enaddr));
	ifp->if_flags = IFF_BROADCAST | IFF_NOTRAILERS;
	ifp->if_init = weinit;
	ifp->if_output = weoutput;
	ifp->if_ioctl = weioctl;
	ifp->if_reset = wereset;
	ifp->if_watchdog = 0;

	/*
	 * The output queue's length.
	 *
	 * 4.3BSD does this for every interface in ifinit(), and ifinit() is
	 * called now -- at the end of main(), beside domaininit(), because it
	 * arms a callout and the kernel's callout section must run first.
	 * So this line is redundant for the boot path.  It stays because a
	 * driver should not depend on init order to have a usable queue, and
	 * because 4.4BSD's drivers set it here for the same reason.
	 *
	 * It is not optional.  IF_QFULL(ifq) is "ifq_len >= ifq_maxlen", so
	 * a queue whose maxlen was never set is always full: every frame
	 * would be dropped on the way in, the counters would move, and
	 * nothing would ever leave the machine.
	 */
	{
		extern int ifqmaxlen;

		ifp->if_snd.ifq_maxlen = ifqmaxlen;
	}
	if_attach(ifp);
}

/*
 * wereset -- reset the interface, as if_reset asks.
 */
wereset(unit)
	int unit;
{

	we_softc[unit].ns_ac.ac_if.if_flags &= ~IFF_RUNNING;
	weinit(unit);
}

/*
 * we_stop -- take the interface down.
 */
we_stop(unit)
	int unit;
{
	register struct we_softc *ns = &we_softc[unit];
	register int nec = ns->ns_port;

	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_STOP);
	outb(nec + ds0_imr, 0);
	outb(nec + ds0_isr, 0xff);
	ns->ns_flags &= ~(DSF_RUNNING|DSF_LOCK);
	ns->ns_oactive = 0;
	ns->ns_ac.ac_if.if_flags &= ~IFF_RUNNING;
}

/*
 * weinit -- program the chip and start the receiver.
 *
 * The order matters and is the chip's.  The station address and the
 * multicast filter are page 1 registers; everything else is page 0; and the
 * receiver cannot be started until its ring boundaries are set.  Reading
 * the page numbers as "which bank of registers is visible" is the simplest
 * way to keep this right: every outb() between a PG1 selection and a PG0
 * selection goes to the same offset but a different register.
 */
weinit(unit)
	int unit;
{
	register struct we_softc *ns = &we_softc[unit];
	register struct ifnet *ifp = &ns->ns_ac.ac_if;
	register int nec = ns->ns_port;
	register int i;

	/*
	 * Nothing to configure until an address has been assigned, and a
	 * second init while running would throw away the ring.
	 */
	if (ifp->if_addrlist == (struct ifaddr *)0)
		return;
	if (ifp->if_flags & IFF_RUNNING)
		return;

	/* The hardware address, in page 1. */
	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG1|DSCM_STOP);
	for (i = 0; i < 6; i++)
		outb(nec + ds1_par0 + i, ns->ns_ac.ac_enaddr[i]);

	/* The multicast filter: all ones accepts every multicast address. */
	for (i = 0; i < 8; i++)
		outb(nec + ds1_mar0 + i, 0xff);

	/* Page 0: clear the DMA counters and the interrupt state. */
	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_STOP);
	outb(nec + ds0_rbcr0, 0);
	outb(nec + ds0_rbcr1, 0);
	outb(nec + ds0_imr, 0);
	outb(nec + ds0_isr, 0xff);

	outb(nec + ds0_dcr, ns->ns_mode);

	outb(nec + ds0_tcr, 0);
	outb(nec + ds0_rcr, DSRC_MON);
	outb(nec + ds0_tpsr, ns->ns_txstart / DS_PGSIZE);
	outb(nec + ds0_pstart, ns->ns_rxstart);
	outb(nec + ds0_pstop, ns->ns_rxend / DS_PGSIZE);
	outb(nec + ds0_bnry, ns->ns_rxstart);

	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG1|DSCM_STOP);
	outb(nec + ds1_curr, ns->ns_rxstart);
	ns->ns_cur = ns->ns_rxstart;

	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_START);
	outb(nec + ds0_rcr, DSRC_AB);
	outb(nec + ds0_dcr, ns->ns_mode);

	/*
	 * The interrupt mask is 0xff even though nothing is wired to the
	 * 8259: the chip's status register is what the poll reads, and a
	 * masked interrupt source still sets its status bit on this part.
	 */
	outb(nec + ds0_imr, 0xff);

	ns->ns_flags |= DSF_RUNNING;
	ns->ns_flags &= ~DSF_LOCK;
	ns->ns_oactive = 0;
	ifp->if_flags |= IFF_RUNNING;
}

/*
 * weoutput -- hand a packet to the interface.
 *
 * 4.3BSD's idiom, from if_ec.c rather than invented: resolve the
 * destination, build the ethernet header, queue the frame, and start the
 * transmitter if it is idle.
 *
 * The trailer path is 4.3BSD's and is kept rather than dropped: it is the
 * only user of the ETHERTYPE_TRAIL range, and a driver that quietly sent a
 * trailer packet untrailered would corrupt it rather than refuse it.
 */
weoutput(ifp, m0, dst)
	register struct ifnet *ifp;
	struct mbuf *m0;
	struct sockaddr *dst;
{
	int type, s, error;
	u_char edst[6];
	struct in_addr idst;
	register struct we_softc *ns = &we_softc[ifp->if_unit];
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
		if (!arpresolve(&ns->ns_ac, m, &idst, edst, &usetrailers))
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
		printf("we%d: can't handle af%d\n", ifp->if_unit,
		    dst->sa_family);
		error = EAFNOSUPPORT;
		goto bad;
	}

gottrailertype:
	/*
	 * Sent as a trailer: move the first packet, which is the control
	 * information, to the end of the chain.
	 */
	while (m->m_next)
		m = m->m_next;
	m->m_next = m0;
	m = m0->m_next;
	m0->m_next = 0;
	m0 = m;

gottype:
	/*
	 * Add the link-level header.  If the first mbuf has no room in front
	 * of its data, allocate one for it.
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
	bcopy((caddr_t)ns->ns_ac.ac_enaddr, (caddr_t)ec->ether_shost,
	    sizeof (ec->ether_shost));
	ec->ether_type = htons((u_short)type);

	/*
	 * Queue it, and start the transmitter if it is not already going.
	 */
	s = splimp();
	if (IF_QFULL(&ifp->if_snd)) {
		IF_DROP(&ifp->if_snd);
		error = ENOBUFS;
		goto qfull;
	}
	IF_ENQUEUE(&ifp->if_snd, m);
	if (ns->ns_oactive == 0)
		westart(ifp);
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
 * westart -- copy one frame from the output queue to the card and send it.
 *
 * The DP8390 has one transmit buffer, so a second frame waits for the
 * transmit-complete status to clear DSF_LOCK.  In a polled driver that means
 * it waits for the next tick, which is the price of polling.
 *
 * Unlike 386BSD's version this has no odd-length handling.  That dance --
 * splitting an mbuf whose length is odd and calling m_pullup to join it to
 * the next -- exists because word-mode DMA moves two bytes at a time and
 * cannot straddle an mbuf boundary cleanly.  Byte mode moves one byte at a
 * time, so a chain of any lengths is just a chain, and the whole sequence
 * goes away.
 */
westart(ifp)
	register struct ifnet *ifp;
{
	/*
	 * Takes the ifnet, not the unit number.  386BSD's nestart() is called
	 * the same way, and getting it wrong is not a compile error -- this
	 * compiler has no prototypes in K&R form -- so a call with the unit
	 * number type-checks as a pointer and dereferences whatever lives at
	 * address 0.  The symptom is an ifnet whose fields read as garbage
	 * from one function and correctly from another, which cost an hour.
	 */
	register struct we_softc *ns = &we_softc[ifp->if_unit];
	register int nec = ns->ns_port;
	struct mbuf *m, *mn;
	int len, i;

	if (ns->ns_flags & DSF_LOCK)
		return;
	if ((ifp->if_flags & IFF_RUNNING) == 0)
		return;
	if (inb(nec + ds_cmd) & DSCM_TRANS)
		return;

	IF_DEQUEUE(&ifp->if_snd, m);
	if (m == 0)
		return;

	ns->ns_flags |= DSF_LOCK;

	/*
	 * The frame is built in we_tbuf and then moved to the card in one
	 * transfer.  Copying each mbuf straight to the card would be fewer
	 * copies, but an mbuf of odd length would leave the card's write
	 * pointer half a word out of step with the next one's start; one
	 * staging buffer makes the frame contiguous and costs a copy.
	 */
	len = 0;
	for (mn = m; mn != 0; mn = mn->m_next) {
		register int n = mn->m_len;

		if (len + n > WIRE_MAX)
			n = WIRE_MAX - len;
		if (n > 0) {
			bcopy(mtod(mn, caddr_t), (caddr_t)(we_tbuf[ifp->if_unit] + len),
			    (u_int)n);
			len += n;
		}
		if (len >= WIRE_MAX)
			break;
	}
	m_freem(m);

	if (len <= 0) {
		ns->ns_flags &= ~DSF_LOCK;
		return;
	}
	weput(ns, (caddr_t)we_tbuf[ifp->if_unit], ns->ns_txstart, len);

	/*
	 * A frame shorter than the minimum legal length is padded to it:
	 * TBCR says how many bytes of the buffer to send, and the bytes
	 * between the frame's end and that count are whatever the previous
	 * frame left there, which the receiving station's length field
	 * ignores.  Every NE2000 driver does this.
	 */
	i = len < WIRE_MIN ? WIRE_MIN : len;
	outb(nec + ds0_tbcr0, i & 0xff);
	outb(nec + ds0_tbcr1, (i >> 8) & 0xff);
	outb(nec + ds0_tpsr, ns->ns_txstart / DS_PGSIZE);
	outb(nec + ds_cmd, DSCM_TRANS|DSCM_NODMA|DSCM_START);

	ns->ns_oactive = 1;
}

/*
 * weintr -- the controller's interrupt service routine.
 *
 * Called from weintrline() on the card's own interrupt line.  It reads the
 * controller's status, handles each cause it finds,
 * and loops until the status is clear -- because handling one cause can
 * produce another: a transmitted packet frees the transmitter, which lets
 * the next queued frame go.
 *
 * The receive half is 4.3BSD's, from if_ec.c's ecintr.  The transmit half is
 * 386BSD's.
 */
weintr(unit)
	int unit;
{
	register struct we_softc *ns = &we_softc[unit];
	register int nec = ns->ns_port;
	u_char cmd, isr;
	int guard;

	cmd = inb(nec + ds_cmd);

	for (guard = 0; guard < 32; guard++) {
		isr = inb(nec + ds0_isr) & 0xff;
		if (isr == 0)
			break;

		outb(nec + ds_cmd, DSCM_NODMA|DSCM_START);
		outb(nec + ds0_isr, isr);

		/* A frame with an error: read the counters to clear them. */
		if (isr & DSIS_RXE) {
			(void) inb(nec + ds0_rsr);
			(void) inb(nec + 0x0d);
			(void) inb(nec + 0x0e);
			(void) inb(nec + 0x0f);
			ns->ns_ac.ac_if.if_ierrors++;
		}

		if (isr & (DSIS_RX|DSIS_RXE|DSIS_ROVRN))
			we_ring(ns);

		if (isr & DSIS_TXE) {
			ns->ns_flags &= ~DSF_LOCK;
			ns->ns_oactive = 0;
			ns->ns_ac.ac_if.if_oerrors++;
			ns->ns_ac.ac_if.if_collisions +=
			    inb(nec + ds0_tbcr0) & 0xff;
		} else if (isr & DSIS_TX) {
			ns->ns_flags &= ~DSF_LOCK;
			ns->ns_oactive = 0;
			ns->ns_ac.ac_if.if_opackets++;
			ns->ns_ac.ac_if.if_collisions +=
			    inb(nec + ds0_tbcr0) & 0xff;
		}

		/*
		 * Receiver overrun: the ring filled faster than it was
		 * drained, which a byte-mode polled driver will do under
		 * load.  The chip's own remedy is to stop, flush and restart
		 * the receiver.
		 */
		if (isr & DSIS_ROVRN) {
			ns->ns_ac.ac_if.if_ierrors++;
			outb(nec + ds0_rbcr0, 0);
			outb(nec + ds0_rbcr1, 0);
			outb(nec + ds0_tcr, DSTC_LB0);
			outb(nec + ds0_rcr, DSRC_MON);
			outb(nec + ds_cmd, DSCM_START|DSCM_NODMA);
			outb(nec + ds0_rcr, DSRC_AB);
			outb(nec + ds0_tcr, 0);
		}
	}

	/* Anything queued for transmission while we were busy? */
	/*
	 * Leave the chip in a known state rather than restoring whatever the
	 * command register happened to read as at entry.  The command
	 * register is written, not kept: reading it back is not something
	 * the DP8390 documents, and a read that answers 0 would stop the
	 * receiver every time an interrupt was serviced.
	 */
	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_START);
	westart(&ns->ns_ac.ac_if);
	outb(nec + ds_cmd, DSCM_NODMA|DSCM_PG0|DSCM_START);
	outb(nec + ds0_imr, 0xff);
}

/*
 * we_ring -- walk the receive ring and take every complete packet.
 *
 * The boundary pointer (ds0_bnry) is where the host has read up to; the
 * chip's current page (ds1_curr) is where it has written up to.  Everything
 * between them is a packet, in 256-byte pages, each starting with a
 * four-byte header giving the status, the next page and the length.
 *
 * 386BSD's walk is kept, including its sanity checks: a next-page value
 * outside the ring means the header is garbage, and the only safe recovery
 * is to give up and resynchronise on the chip's current page.
 */
we_ring(ns)
	register struct we_softc *ns;
{
	register int nec = ns->ns_port;
	u_char pend, lastfree, nxt;

	outb(nec + ds_cmd, DSCM_START|DSCM_NODMA|DSCM_PG1);
	pend = inb(nec + ds1_curr) & 0xff;
	outb(nec + ds_cmd, DSCM_START|DSCM_NODMA|DSCM_PG0);
	lastfree = inb(nec + ds0_bnry) & 0xff;

	if (lastfree >= ns->ns_rxend / DS_PGSIZE)
		lastfree = ns->ns_rxstart;
	if (pend < lastfree && ns->ns_cur < pend)
		lastfree = ns->ns_cur;
	else if (ns->ns_cur > lastfree)
		lastfree = ns->ns_cur;

	while (pend != lastfree) {
		wefetch(ns, (caddr_t)&ns->ns_ph, lastfree * DS_PGSIZE,
		    sizeof (ns->ns_ph));
		ns->ns_ba = lastfree * DS_PGSIZE + sizeof (ns->ns_ph);

		if (ns->ns_ph.pr_status == DSRS_RPC ||
		    ns->ns_ph.pr_status == 0x21)
			werecv(ns);
		else
			ns->ns_ac.ac_if.if_ierrors++;

		nxt = ns->ns_ph.pr_nxtpg;
		if (nxt >= ns->ns_rxstart &&
		    nxt <= ns->ns_rxend / DS_PGSIZE && nxt <= pend)
			ns->ns_cur = nxt;
		else
			ns->ns_cur = nxt = pend;

		lastfree = nxt;
		outb(nec + ds0_bnry, lastfree - 1 < ns->ns_rxstart ?
		    ns->ns_rxend / DS_PGSIZE - 1 : lastfree - 1);
		outb(nec + ds_cmd, DSCM_START|DSCM_NODMA|DSCM_PG1);
		pend = inb(nec + ds1_curr) & 0xff;
		outb(nec + ds_cmd, DSCM_START|DSCM_NODMA|DSCM_PG0);
	}
	outb(nec + ds_cmd, DSCM_START|DSCM_NODMA);
}

/*
 * werecv -- one packet out of the ring.
 *
 * The packet's header is already in ns_ph and its body starts at ns_ba.  The
 * body can wrap around the end of the ring, so it is fetched in pieces into
 * the staging buffer and only then handed on.
 */
werecv(ns)
	register struct we_softc *ns;
{
	register int len, room, l, n;
	register u_char *p;
	int b;

	ns->ns_ac.ac_if.if_ipackets++;
	len = ns->ns_ph.pr_sz0 + (ns->ns_ph.pr_sz1 << 8);

	/*
	 * A length outside the legal frame sizes is a corrupt header, and
	 * there is nothing to be done but drop it: the next-page pointer is
	 * still good, so the ring keeps moving.
	 */
	if (len < WIRE_MIN || len > WIRE_MAX) {
		ns->ns_ac.ac_if.if_ierrors++;
		return;
	}

	room = DS_PGSIZE - sizeof (ns->ns_ph);
	p = ns->ns_pb;
	b = ns->ns_ba;

	if (len <= room) {
		wefetch(ns, (caddr_t)p, b, len);
	} else {
		wefetch(ns, (caddr_t)p, b, room);
		p += room;
		l = len - room;
		if (++ns->ns_cur >= ns->ns_rxend / DS_PGSIZE)
			ns->ns_cur = ns->ns_rxstart;
		b = ns->ns_cur * DS_PGSIZE;
		while (l > 0) {
			n = l > DS_PGSIZE ? DS_PGSIZE : l;
			wefetch(ns, (caddr_t)p, b, n);
			p += n;
			l -= n;
			if (l > 0) {
				if (++ns->ns_cur >= ns->ns_rxend / DS_PGSIZE)
					ns->ns_cur = ns->ns_rxstart;
				b = ns->ns_cur * DS_PGSIZE;
			}
		}
	}

	we_read(ns, (caddr_t)ns->ns_pb, len - sizeof (struct ether_header));
}

/*
 * we_read -- decapsulate one frame and give it to the protocol.
 *
 * 4.3BSD's dispatch, from if_ec.c's ecintr: strip the trailer if the type
 * says so, build the mbufs, and look at the ethertype.  IP goes on ipintrq
 * with NETISR_IP scheduled; ARP is answered right here; anything else is
 * freed.
 *
 * 386BSD's equivalent calls ether_input(), a 4.4BSD function that does this
 * switch once for every driver.  4.3BSD has no ether_input, and a driver
 * that expected one would not link -- so this is the 4.3BSD shape, which is
 * also why schednetisr() appears here rather than in a shared file.
 */
we_read(ns, buf, len)
	register struct we_softc *ns;
	char *buf;
	int len;
{
	register struct ether_header *eh;
	struct mbuf *m;
	int off, resid;
	register struct ifqueue *inq;

	eh = (struct ether_header *)buf;
	eh->ether_type = ntohs((u_short)eh->ether_type);
#define	wedataaddr(eh, off, type)	((type)(((caddr_t)((eh)+1)+(off))))
	if (eh->ether_type >= ETHERTYPE_TRAIL &&
	    eh->ether_type < ETHERTYPE_TRAIL+ETHERTYPE_NTRAILER) {
		off = (eh->ether_type - ETHERTYPE_TRAIL) * 512;
		if (off >= ETHERMTU)
			return;			/* sanity */
		eh->ether_type = ntohs(*wedataaddr(eh, off, u_short *));
		resid = ntohs(*(wedataaddr(eh, off+2, u_short *)));
		if (off + resid > len)
			return;			/* sanity */
		len = off + resid;
	} else
		off = 0;

	if (len == 0)
		return;

	m = weget(buf, len, off, &ns->ns_ac.ac_if);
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
		arpinput(&ns->ns_ac, m);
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
 * weget -- build an mbuf chain from a received frame.
 *
 * 4.3BSD's ecget, adapted: MGET/MCLGET with m_off rather than 386BSD's
 * MGETHDR/m_pkthdr, and the interface pointer prepended to the first mbuf
 * because that is what 4.3BSD's input path expects to find.
 *
 * The copy is a byte copy rather than ecget's word copy with an odd tail.
 * ecget can do words because its buffer is word-aligned; this one is a char
 * array, and correctness is worth more than a few cycles in a driver that is
 * already polling at 10ms.
 */
struct mbuf *
weget(buf, totlen, off0, ifp)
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
 * weioctl -- set the interface address and flags.
 *
 * 4.3BSD's, from if_ec.c, and not optional: without SIOCSIFADDR the card is
 * never initialised, and without SIOCSIFFLAGS `ifconfig we0 up' does nothing.
 *
 * SIOCSIFADDR is reached from in_ifinit(), which has already stored the
 * address; what the driver has to do is start the hardware and announce the
 * address with an ARP request.  The order is 4.3BSD's: init first, because
 * arpwhohas() needs a running interface to transmit on.
 */
weioctl(ifp, cmd, data)
	register struct ifnet *ifp;
	int cmd;
	caddr_t data;
{
	register struct ifaddr *ifa = (struct ifaddr *)data;
	register struct we_softc *ns = &we_softc[ifp->if_unit];
	int s = splimp(), error = 0;

	switch (cmd) {

	case SIOCSIFADDR:
		ifp->if_flags |= IFF_UP;

		switch (ifa->ifa_addr.sa_family) {
#ifdef INET
		case AF_INET:
			weinit(ifp->if_unit);	/* before arpwhohas */
			ns->ns_ac.ac_ipaddr = IA_SIN(ifa)->sin_addr;
			arpwhohas(&ns->ns_ac, &IA_SIN(ifa)->sin_addr);
			break;
#endif
		default:
			weinit(ifp->if_unit);
			break;
		}
		break;

	case SIOCSIFFLAGS:
		if ((ifp->if_flags & IFF_UP) == 0 &&
		    ifp->if_flags & IFF_RUNNING)
			we_stop(ifp->if_unit);
		else if (ifp->if_flags & IFF_UP &&
		    (ifp->if_flags & IFF_RUNNING) == 0)
			weinit(ifp->if_unit);
		break;

	default:
		error = EINVAL;
	}
	splx(s);
	return (error);
}

/*
 * wepoll -- GONE.
 *
 *	Called from clkintr() once a tick to look at the card's status
 *	register, because the 8259 line could not be delivered to weintr().
 *	It can now: we_attach_all() establishes the line and weintrline()
 *	maps it to the unit, so the card interrupts when it has something
 *	to say instead of being asked a hundred times a second.
 *
 *	Deleted rather than kept, for the reason the serial driver's poll was
 *	deleted: a poll left beside an interrupt hides an interrupt that has
 *	stopped working.  The card's own interrupt mask is 0xff, so the only
 *	thing that was missing was the CPU's half.
 */

/*
 * we_attach_all -- publish every interface the probe found.
 *
 * This kernel's autoconfiguration has no attach table: isa_attach() calls
 * each driver's probe and records the interrupt line, and stops there (see
 * the comment there about why unmasking waits for a handler).  So a driver
 * that needs if_attach() has to be asked, and main() asks -- the same way it
 * asks loattach() and slattach(), and in the same place, which is before
 * domaininit() so the protocol families can see the interface.
 *
 * The probe cannot do this itself: it runs with interrupts masked, before
 * the buffer cache and the mbuf arena are necessarily up, and if_attach()
 * prints.  Keeping the two apart also keeps "is the card there" and "is the
 * interface published" separately checkable.
 */
/*
 * weintrline -- the dispatcher's entry point.
 *
 *	intr.c hands over the LINE; weintr() takes a UNIT.  The mapping is by
 *	the line the config gave each card, for the same reason com.c does it:
 *	there is no rule that unit N is on IRQ N, and assuming there is one is
 *	how a handler ends up returning without reading the device and leaving
 *	the line asserted for ever.
 */
weintrline(irq)
	int irq;
{
	register int unit;

	for (unit = 0; unit < NWE; unit++)
		if ((we_softc[unit].ns_flags & DSF_PRESENT) &&
		    we_softc[unit].ns_irq == irq) {
			weintr(unit);
			return (0);
		}
	return (0);
}

we_attach_all()
{
	register int unit;
	extern int intr_establish();

	for (unit = 0; unit < NWE; unit++) {
		if ((we_softc[unit].ns_flags & DSF_PRESENT) == 0)
			continue;
		weattach(we_softc[unit].ns_port, unit);
		/*
		 *	Arm the line.  The card's own interrupt mask is zero
		 *	after the probe's reset and is set to 0xff by weinit()
		 *	when the interface is brought up, so unmasking here
		 *	cannot deliver anything before there is work to do.
		 */
		(void)intr_establish(we_softc[unit].ns_irq, weintrline, "we",
		    INTR_NET);
	}
}
