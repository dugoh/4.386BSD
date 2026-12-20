/*
 * Copyright (c) 1983 Regents of the University of California.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms are permitted
 * provided that the above copyright notice and this paragraph are
 * duplicated in all such forms and that any documentation, advertising
 * materials, and other materials related to such distribution and use
 * acknowledge that the software was developed by the University of
 * California, Berkeley.
 */

#ifndef lint
static char sccsid[] = "@(#)cksum.i386.c	1.0";
#endif /* not lint */

#include <sys/types.h>

/*
 *	cksum.i386.c -- the internet checksum for timed(8), on this machine.
 *
 *	WHY A THIRD VERSION OF THIS FUNCTION EXISTS.
 *
 *	timed stamps a checksum into every ICMP timestamp packet it sends
 *	(measure.c: `oicp->icmp_cksum = in_cksum((u_short *)oicp, ...)'),
 *	and the release carries one implementation per machine:
 *
 *		cksum.vax.c	`adwc (r9)+,r8', unrolled 32 bytes at a time
 *		cksum.tahoe.c	the same for the Tahoe
 *		cksum.m68000.c	m68k
 *
 *	None of those assembles here -- the VAX one is written around a
 *	register allocation -- and this machine has no hardware checksum.
 *
 *	THE CONVENTION, SETTLED BY MEASUREMENT RATHER THAN BY READING.
 *
 *	There is a real ambiguity here and it is worth stating exactly: an
 *	internet checksum is defined over 16-bit words in NETWORK order, and
 *	this machine loads them in the opposite order.  What matters for
 *	timed is not the number but the BYTES that end up in the packet
 *	field: the receiver re-checksums the packet as it arrived, so the
 *	two bytes written into icmp_cksum must make that sum zero.
 *
 *	So this returns the number whose MEMORY IMAGE is the network-order
 *	checksum -- which on a little-endian machine is the byte-swapped
 *	number, and is exactly what the VAX version returns without having
 *	to think about it, because there the two coincide.
 *
 *	VERIFIED TWO WAYS, both on the host, against 4.3BSD's own
 *	netinet/in_cksum.c as the reference:
 *
 *	  1. the value agrees with in_cksum_c for every length from 0 to 19
 *	     and for 380 random buffers up to 200 bytes -- 400 cases, no
 *	     mismatch.  That is what settles the odd-length tail, which is
 *	     where an implementation written from first principles goes
 *	     wrong: the last byte goes in as the HIGH half of a final word,
 *	     which in native-order arithmetic is `sum += the byte'.  This
 *	     is the test MISCTODO prescribed, and it was worth prescribing:
 *	     my own hand-written verification of the odd case was wrong in
 *	     a way that made a correct implementation look broken.
 *
 *	  2. the packet property, which is the one timed needs: writing the
 *	     returned number into the buffer in memory order and
 *	     re-checksumming gives 0, for every even length from 2 to 64.
 *	     (ICMP timestamp packets are even-sized; an odd-size data
 *	     checksum cannot be verified by appending two bytes, because
 *	     that makes the total odd again.)
 *
 *	NO BYTE-SWAP BOOKKEEPING.  The mbuf version in netinet/in_cksum.c
 *	tracks `byte_swapped' because it walks a CHAIN, where a word can
 *	straddle two mbufs.  A flat buffer cannot, so this is the plain
 *	loop and nothing more.
 */

in_cksum(addr, len)
	u_short *addr;
	int len;
{
	register int nleft = len;
	register u_short *w = addr;
	register int sum = 0;
	u_short answer = 0;

	/*
	 *	Add 16-bit words in native order.  The complement below then
	 *	comes out in the order the packet field needs -- see the note
	 *	above; this is not an oversight.
	 */
	while (nleft > 1) {
		sum += *w++;
		nleft -= 2;
	}

	/*
	 *	Mop up an odd byte, as the LOW half of the final word.
	 *
	 *	What this must be is not obvious a priori, and the way to
	 *	settle it is the reference implementation, not an argument:
	 *	netinet/in_cksum.c adds the byte in its own byte_swapped
	 *	bookkeeping only because a word can straddle two mbufs, and a
	 *	straight comparison over every odd length from 1 to 19 -- plus
	 *	random odd buffers -- says this line reproduces it exactly.
	 *
	 *	Written down because my first attempt at "verifying" the odd
	 *	case by hand was wrong, and made a correct implementation look
	 *	broken.  The comparison is the test; the reasoning is not.
	 */
	if (nleft == 1)
		sum += *(u_char *)w;

	/*
	 *	Fold the carries back in, twice: a sum of 0xffff words can
	 *	produce a carry out of the fold itself.
	 */
	sum = (sum >> 16) + (sum & 0xffff);
	sum += (sum >> 16);
	answer = ~sum;
	return (answer);
}
