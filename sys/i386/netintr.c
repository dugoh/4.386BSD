/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * netintr.c -- the network software interrupts, on a machine that has none.
 *
 * 4.3BSD runs each protocol's input routine at a software interrupt level:
 * schednetisr(NETISR_IP) sets a bit in `netisr' and posts a software
 * interrupt, and the VAX's locore.s entry `netintr' calls ipintr() from
 * there.  The point of the indirection is that a device's interrupt handler
 * does the least possible work and the protocol runs outside it.
 *
 * This machine has no software interrupt in this kernel -- there is one
 * interrupt gate per hardware line and nothing that posts a deferred one --
 * so `setsoftnet()' is a no-op (see net/netisr.h) and the dispatch has to
 * happen somewhere.  It happens here, called from the clock once a tick, the
 * same arrangement as cnpoll() for the console and for the same reason: it is
 * the only periodic context the kernel has.
 *
 * **The bug this fixes**: without it the loopback interface was dead.  A
 * write to lo0 queued the packet on ipintrq and set the NETISR_IP bit, and
 * nothing ever read it -- so `ftp 127.0.0.1' hung in connect() and never got
 * as far as a refused connection.  A silently-dropped packet is the worst
 * kind of networking fault: TCP retries, so the symptom is a hang with no
 * error at all.
 *
 * The order and the spl discipline are the VAX's `netintr' verbatim: mask,
 * test one bit, drop the mask, call the handler, take it again.  The handler
 * runs at a low priority on purpose -- ipintr() may sleep -- and masking
 * around the test rather than the call is what 4.3BSD does.
 *
 * A tick is 10ms at hz=100, so a looped-back packet is delivered within one
 * tick.  For a real ethernet driver this would want to be driven by the
 * device's own interrupt; that is where it belongs when the driver exists.
 */

#include "param.h"
#include "systm.h"
#include "../net/netisr.h"

/*
 * `netisr' itself is declared by netisr.h above, which does
 * "int netisr;" under KERNEL -- a tentative definition that the linker
 * merges with every other translation unit that includes it.  So it is not
 * defined here; defining it twice would only add a second .comm entry for
 * the linker to reconcile.
 */

extern	int	ipintr();
extern	int	rawintr();

/*
 *	softintr -- deliver the network's software interrupt.
 *
 *	On the VAX, schednetisr() raises one with `mtpr(SIRR, 12)' and the
 *	hardware delivers it at the next `rei' whose IPL is below level 12:
 *	a real interrupt, taken on the way out of whatever was running, and
 *	running the SCB's netintr vector.
 *
 *	This machine has no priority ladder -- one interrupt-enable bit --
 *	so "the next rei with IPL below network level" is "the next return
 *	from a kernel entry".  That is where this is called from, and only
 *	there: locore.s calls it at the exit of the interrupt stubs (so a
 *	packet queued by a device handler is delivered before that handler
 *	returns to what it interrupted) and userret() calls it on the way
 *	back to user mode (so a packet queued by a system call is delivered
 *	too).  It is the same set of moments the VAX delivers at.
 *
 *	IT MUST NOT BE CALLED FROM THE CLOCK INSTEAD, which is what this
 *	port did while there was no such mechanism: that is a poll, it
 *	delivered a packet up to a tick late, and -- measured -- moving it
 *	to userret() alone deadlocked the network, because a process
 *	waiting for a packet is blocked INSIDE the kernel and never
 *	returns to user mode.  Delivery has to happen on the way out of the
 *	device interrupt that queued the packet, which is what the stubs do.
 *
 *	splnet() around the call because netintr() runs at network level
 *	upstream and must not be re-entered by an interrupt it enables.
 */
softintr()
{
	register int s;

	if (netisr == 0)
		return (0);
	s = splnet();
	netintr();
	splx(s);
	return (0);
}

netintr()
{
	register int s;

	if (netisr == 0)
		return;

	s = splimp();

	/*
	 * IP first, then raw.  The VAX tests them in the order its description
	 * lists the protocols; the order between these two does not matter,
	 * because they read different queues, but keeping the VAX's order
	 * keeps this recognisable.
	 */
	if (netisr & (1 << NETISR_IP)) {
		netisr &= ~(1 << NETISR_IP);
		(void) splx(s);
		ipintr();
		s = splimp();
	}
	if (netisr & (1 << NETISR_RAW)) {
		netisr &= ~(1 << NETISR_RAW);
		(void) splx(s);
		rawintr();
		s = splimp();
	}
	(void) splx(s);
}
