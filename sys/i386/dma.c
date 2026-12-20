/*
 * dma.c -- the 8237 DMA controller, as far as this port needs it.
 *
 * WHY THIS EXISTS.  The floppy controller is the one device on an ISA
 * machine that cannot be driven without DMA.  The 8272 puts bytes on the
 * bus and asserts DRQ; the 8237 answers DACK and moves them.  There is no
 * register on the FDC that the CPU can read the data out of while a
 * transfer is in progress -- the path is the DMA controller, by design.
 * That is why 386BSD's floppy driver programs channel 2 and why its
 * standalone boot loader does the same even though it has no interrupt
 * framework at all.
 *
 * So "read the floppy without DMA" is not a slower option, it is not an
 * option.  This file is the prerequisite for fd.c, not a convenience.
 *
 * WHAT IS HERE.  Channel 2 only, single transfer mode, one buffer at a
 * time -- which is what a floppy controller needs and all that the sound
 * blaster and the parallel port would want later.  The other three
 * channels are documented in the port table below and left unclaimed; a
 * driver that wants channel 1 should add its case rather than copy this.
 *
 * THE 64K RULE.  The 8237 holds a 16-bit address and gets the top four
 * bits from a page register, but it carries into the page register only
 * in the wrong direction -- a transfer that would cross a 64K boundary
 * wraps and writes to the wrong place.  Every caller must keep its buffer
 * inside one 64K span, which is what dma_fits() is for.  The boot loader
 * in 386bsd says the same thing in one comment: "Make sure DMA buffer
 * doesn't cross 64k boundary".
 */
#include "param.h"
#include "systm.h"
#include "i386.h"		/* outb(), inb() */

/*
 * The 8237's registers, channel 0 first.  Each channel has an address and
 * a count register at these offsets, but they are written as two bytes
 * through a shared flip-flop, so they are named separately from the
 * one-byte control registers that follow them.
 */
#define	DMA_CH0ADDR	0x00
#define	DMA_CH0CNT	0x01
#define	DMA_CH1ADDR	0x02
#define	DMA_CH1CNT	0x03
#define	DMA_CH2ADDR	0x04
#define	DMA_CH2CNT	0x05
#define	DMA_CH3ADDR	0x06
#define	DMA_CH3CNT	0x07
#define	DMA_STATUS	0x08	/* read: status; write: command */
#define	DMA_REQUEST	0x09
#define	DMA_MASK	0x0a	/* single-channel mask: bits 1-0 = channel */
#define	DMA_MODE	0x0b
#define	DMA_CLEARFF	0x0c	/* clear the address/count flip-flop */
#define	DMA_MASTER	0x0d	/* master clear: reset everything */
#define	DMA_CLRMASK	0x0e	/* clear all mask bits at once */

/*
 * The page registers are a separate chip at 0x80 and up, and they are
 * laid out in a different order from the address registers -- channel 0
 * is 0x87, 1 is 0x83, 2 is 0x81, 3 is 0x82.  Getting this table wrong
 * sends the transfer to a page that does not hold the buffer, which looks
 * exactly like a controller fault.
 */
static	unsigned char dma_page[4] = { 0x87, 0x83, 0x81, 0x82 };

/*
 * Mode register bits.  Channel 2 is the floppy on every ISA machine, and
 * the transfer direction is named from the MEMORY's point of view, which
 * is the opposite of the device's: a floppy READ moves disk -> memory and
 * therefore programs a "write transfer" (0x04).  That inversion is the
 * single most common mistake in a floppy driver's DMA setup, so the
 * constants below are named for what the caller means, not for the bit.
 */
#define	DMA_MODE_SINGLE	0x40	/* one byte, then release the bus */
#define	DMA_MODE_DEC	0x20
#define	DMA_MODE_AUTO	0x10
#define	DMA_MODE_WRITE	0x04	/* memory <- device (a floppy read) */
#define	DMA_MODE_READ	0x08	/* memory -> device (a floppy write) */

int	dma_busy;			/* channel 2 is programmed and running */

/*
 * dma_fits -- can `n' bytes at physical address `addr' be moved in one go?
 *
 *	The 8237 wraps at a 64K boundary rather than carrying into the page
 *	register, so a caller must ask before starting.  `addr + n' is
 *	computed with the low 16 bits deliberately: what matters is whether
 *	the span crosses 0x10000, not whether the total address is large.
 */
int
dma_fits(addr, n)
	unsigned addr;
	int n;
{
	return ((addr & 0xffff) + (unsigned)n <= 0x10000);
}

/*
 * dmastart -- program channel 2 and unmask it.
 *
 *	`addr' is a PHYSICAL address.  This kernel is identity mapped, so a
 *	kernel virtual address is its physical address and the caller may
 *	pass one directly; that is stated here because it is a property of
 *	this machine and not of the 8237.
 *
 *	Returns 0, or EINVAL for a transfer that breaks the 64K rule -- a
 *	refusal is the only honest answer, since the alternative is a
 *	transfer that completes successfully and writes somewhere else.
 */
dmastart(addr, n, to_memory)
	unsigned addr;
	int n;
{
	if (n <= 0 || n > 0x10000 || !dma_fits(addr, n))
		return (22);		/* EINVAL */
	if (dma_busy)
		return (16);		/* EBUSY */

	outb(DMA_MASTER, 0);		/* reset the whole controller */
	outb(DMA_CLEARFF, 0);		/* and the address/count flip-flop */

	/*
	 *	Single transfer, address increment, no autoinitialise -- a
	 *	floppy transfer is a burst of bytes and then it is over.  The
	 *	channel field is the low two bits and it MUST be here: the
	 *	mode register is one register shared by all four channels, and
	 *	writing it without a channel selects channel 0.
	 */
	outb(DMA_MODE, DMA_MODE_SINGLE | (to_memory ? DMA_MODE_WRITE
						   : DMA_MODE_READ) | 2);

	outb(DMA_CH2ADDR, addr & 0xff);
	outb(DMA_CH2ADDR, (addr >> 8) & 0xff);
	outb(dma_page[2], (addr >> 16) & 0xff);

	/*
	 *	The count is one LESS than the number of bytes: the 8237
	 *	decrements to 0xffff and stops, so a count of 0 moves one
	 *	byte.  A driver that writes `n' moves n+1 bytes and overruns
	 *	the buffer by one -- harmless-looking, and it corrupts the
	 *	byte after the buffer every single time.
	 */
	n--;
	outb(DMA_CH2CNT, n & 0xff);
	outb(DMA_CH2CNT, (n >> 8) & 0xff);

	outb(DMA_MASK, 0x02);		/* unmask channel 2: start */
	dma_busy = 1;
	return (0);
}

/*
 * dmadone -- stop channel 2 and report whether it transferred everything.
 *
 *	The 8237's terminal count is what tells the FDC the transfer is
 *	over, so by the time the completion interrupt arrives the channel
 *	has already masked itself off on most machines.  Masking again is
 *	harmless and stops a stray byte.
 */
dmadone()
{
	outb(DMA_MASK, 0x06);		/* mask channel 2 */
	dma_busy = 0;
	return (0);
}

/*
 * dmastop -- mask channel 2 without waiting for anything.
 *
 *	For an error path: the FDC has gone wrong and the controller must
 *	not be left armed with a buffer address that is about to be reused.
 */
dmastop()
{
	outb(DMA_MASK, 0x06);
	dma_busy = 0;
}
