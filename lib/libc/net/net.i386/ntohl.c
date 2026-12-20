/*
 * ntohl.c -- convert between host and network byte order.
 *
 * 4.3BSD keeps these in the machine's directory (net/net.vax/ntohl.s,
 * net.tahoe/ntohl.s) because the conversion is the machine's byte order
 * against the network's fixed big-endian one.  The VAX assembly is a
 * rotate and an insert-byte; this compiler has no inline assembly to
 * express those, and a rotate by 8 is a multiply and a mask anyway.
 *
 * The i386 is little-endian like the VAX, so these are the same four-byte
 * reversal the VAX does -- not the identity.  Writing them as the identity
 * because "the machine is little-endian" would be wrong in exactly the way
 * that matters: ntohl exists to undo the network's big-endian order, not to
 * preserve the host's.
 *
 * htonl/htons are the same functions: a byte reversal is its own inverse,
 * which is why 4.3BSD defines them as the same code under two names.
 *
 * Assembled step by step rather than as one expression.  A single
 * expression here is four shifts, three masks and three ors touching the
 * same temporaries, and this compiler is young enough that splitting the
 * work costs nothing and removes a class of doubt.
 */

unsigned long
ntohl(x)
	unsigned long x;
{
	register unsigned long r;

	r = 0;
	r |= (x & 0x000000ff) << 24;
	r |= (x & 0x0000ff00) << 8;
	r |= (x & 0x00ff0000) >> 8;
	r |= (x & 0xff000000) >> 24;
	return (r);
}

unsigned long
htonl(x)
	unsigned long x;
{

	return (ntohl(x));
}

unsigned short
ntohs(x)
	unsigned short x;
{
	register unsigned int r;

	r = 0;
	r |= (x & 0x00ff) << 8;
	r |= (x & 0xff00) >> 8;
	return (r);
}

unsigned short
htons(x)
	unsigned short x;
{

	return (ntohs(x));
}
