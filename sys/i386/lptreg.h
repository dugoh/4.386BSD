/*
 * lptreg.h -- the PC parallel printer port's registers and bits.
 *
 * The port has three ISA registers: a data latch, a status register and a
 * control register.  Both parallel-port drivers include this file: lpt.c,
 * which is interrupt-driven, and lpa.c, the polled alternative.
 *
 * STATUS POLARITY.  The status register inverts most of its lines on the
 * way to the bus.  The names below are the bits as READ; the comment on
 * each says what the wire is doing.  In particular LPS_BUSY (bit 7) SET
 * means the printer is NOT busy -- the /BUSY line is active low on the
 * cable and the port's buffer inverts it.  A driver that waits for this
 * bit to clear waits for exactly the wrong state; HISTORY, "The device
 * capture was lying, and so was the parallel port".
 *
 * CONTROL POLARITY.  Bit 2 (LPC_INIT) is the port's /INIT output: writing
 * 1 leaves the printer out of reset and writing 0 pulses it.  LPC_IRQEN
 * (bit 4) connects the /ACK pulse to the ISA interrupt line.
 */

#define	LPT_DATA	0	/* data latch (R/W) */
#define	LPT_STATUS	1	/* status register (R) */
#define	LPT_CTRL	2	/* control register (R/W) */

/* Status bits, as read from the port. */
#define	LPS_BUSY	0x80	/* /BUSY inverted: SET means not busy */
#define	LPS_ACK		0x40	/* /ACK inverted: SET means idle */
#define	LPS_PAPEROUT	0x20	/* paper out, active high */
#define	LPS_SELECT	0x10	/* printer selected */
#define	LPS_ERROR	0x08	/* /ERROR inverted: SET means no error */

/* Control bits, as written to the port. */
#define	LPC_STROBE	0x01	/* data strobe */
#define	LPC_AUTOLF	0x02	/* automatic linefeed on CR */
#define	LPC_INIT	0x04	/* /INIT: 1 = printer enabled, 0 = reset */
#define	LPC_SELECTIN	0x08	/* select the printer */
#define	LPC_IRQEN	0x10	/* enable the /ACK interrupt */
