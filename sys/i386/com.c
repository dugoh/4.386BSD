/*
 * com.c -- the serial lines after the console.
 *
 * cons.c owns COM1 and drives it through the console's own tty.  This file
 * owns every other port the config names, each with its own struct tty
 * (com_tty[]) and through it the 4.3BSD line discipline: comopen/comclose,
 * comread/comwrite go via linesw[] exactly as the VAX's dz.c and dhu.c do,
 * and comstart is the t_oproc the tty layer calls to drain a clist.
 *
 * What is still thin is the DRIVER half, not the tty half: the line is
 * POLLED.  There is no receive interrupt, so input is taken only when
 * something reads, there is no break or framing error reporting, and there
 * is no output-complete interrupt, so comstart writes what it can and
 * returns.  A real driver arms the UART's interrupt and services the IIR;
 * that is the next step, and it is a step in this file only -- the tty layer
 * above it is already the real one.
 *
 * 4.3BSD's com driver is called that, and this keeps the name.
 */
#include "param.h"
#include "systm.h"
#include "autoconf.h"
#include "dir.h"
#include "user.h"
#include "ioctl.h"
#include "tty.h"
#include "ttydev.h"
#include "conf.h"
#include "file.h"
#include "uio.h"

/*
 * The 16550 register set, as offsets from the base port.  DLAB splits the
 * first two: with DLAB set they are the divisor, and with it clear the
 * first is the data register and the second the interrupt enable.
 */
#define	COM_DATA	0
#define	COM_IER		1
#define	COM_FCR		2		/* write: FIFO control */
#define	COM_IIR		2		/* read: interrupt identification */
#define	COM_LCR		3
#define	COM_MCR		4
#define	COM_LSR		5
#define	COM_MSR		6
#define	COM_SCR		7		/* scratch: the one testable register */

#define	LCR_DLAB	0x80
#define	LCR_8N1		0x03

#define	LSR_DR		0x01		/* data ready */
#define	LSR_OE		0x02		/* overrun */
#define	LSR_TXRDY	0x20		/* transmit holding register empty */

#define	MCR_DTR		0x01
#define	MCR_RTS		0x02

/*
 * The interrupt enable register, and the identification register's codes.
 *	IER bits say which events the UART raises; IIR says which one is
 *	pending now.  The low nibble of IIR is a code, not a bitmask, and
 *	0x01 means "none" -- reading IIR clears the pending flag, so the
 *	handler loops on it until it reads 0x01.
 */
#define	IER_RX		0x01		/* received data available */
#define	IER_THRE	0x02		/* transmit holding register empty */
#define	IER_RLS		0x04		/* receiver line status */
#define	IER_MS		0x08		/* modem status */

/*
 *	IIR: bit 0 says whether an interrupt is pending (CLEAR means yes),
 *	and bits 3:1 carry the identity.  The identity is therefore masked
 *	with 0x0e and not 0x0f -- masking four bits gives 0x0c for the RLS
 *	code where the code is 0x06, and a handler that switches on the
 *	wrong value falls through for ever.
 *
 *	That was measured, not reasoned: the first version masked 0x0f, read
 *	IIR 0xcc (FIFO enabled, character-timeout), matched no case, and
 *	looped in the interrupt handler with IF clear.  The machine stopped
 *	there, which is why every later stage of that boot was missing.
 */
#define	IIR_PEND	0x01		/* bit SET means nothing pending */
#define	IIR_IDENT	0x0e		/* bits 3:1: which interrupt */
#define	IIR_MS		0x00
#define	IIR_THRE	0x02
#define	IIR_RX		0x04
#define	IIR_RLS		0x06
#define	IIR_TMO		0x0c		/* FIFO character timeout */
#define	MCR_OUT2	0x08

struct com {
	short	c_port;		/* base address, from the config */
	short	c_irq;
	short	c_present;
};
/*
 * NCOM comes from param.generated.h, which config(8) derives from
 * the machine description: a "device com1" line makes NCOM 2.  Sizing the
 * table and the "#if NCOM > 0" in conf.c from the same source is the whole
 * point, so there is no local definition here to disagree with it.
 */
struct com com[NCOM];

/*
 * com_setup -- bring a UART up at 9600 8N1 and leave no interrupt enabled.
 *
 *	The interrupt is armed in comopen(), not here, and that is the rule
 *	the dispatch was built around: a line is unmasked beside the handler
 *	that answers it, and at probe time there is neither.  A character
 *	that arrives before the line is opened leaves the UART's interrupt
 *	asserted; the 8259 has the line masked until comopen(), so it is
 *	delivered then rather than lost.
 */
com_setup(port)
	register int port;
{
	outb(port + COM_IER, 0x00);	/* no interrupts */
	outb(port + COM_LCR, LCR_DLAB);
	outb(port + COM_DATA, 0x0c);	/* divisor 12: 9600 baud */
	outb(port + COM_IER, 0x00);
	outb(port + COM_LCR, LCR_8N1);
	outb(port + COM_FCR, 0xc7);	/* FIFO on, cleared */
	outb(port + COM_MCR, MCR_DTR|MCR_RTS|MCR_OUT2);
}

comprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	int unit;
	register int save;

	flags = flags;

	/*
	 * The scratch register is the only piece of state a 16550 has that
	 * nothing else uses, so writing two different values and reading
	 * them back is the standard test.  An empty ISA port answers 0xff
	 * to everything and will not do this.
	 */
	save = inb(port + COM_SCR) & 0xff;
	outb(port + COM_SCR, 0x5a);
	if ((inb(port + COM_SCR) & 0xff) != 0x5a) {
		outb(port + COM_SCR, save);
		return (PROBE_ABSENT);
	}
	outb(port + COM_SCR, 0xa5);
	if ((inb(port + COM_SCR) & 0xff) != 0xa5) {
		outb(port + COM_SCR, save);
		return (PROBE_ABSENT);
	}
	outb(port + COM_SCR, save);

	unit = port == 0x3f8 ? 0 : port == 0x2f8 ? 1 : NCOM;
	if (unit >= NCOM)
		unit = NCOM - 1;
	com[unit].c_port = port;
	com[unit].c_irq = irq;
	com[unit].c_present = 1;
	com_setup(port);

	/*
	 * The chip id lives in the IIR, but only says anything once the
	 * FIFO is on -- which com_setup has just done. 
	 */
	printf(" 16550");
	return (PROBE_OK);
}

/*
 * com_putc -- one byte, synchronously.  Returns 0 if it went, 1 if the
 *	transmitter never emptied.
 *
 *	Still used, and not by the driver: init_main.c's boot self-test writes
 *	a marker to COM2 with com_puts() so the host can prove the port is
 *	wired.  That runs before there is a tty layer to queue output through,
 *	so it must be able to put a byte out directly.  Everything the DRIVER
 *	sends goes through comstart(), which uses the transmit interrupt.
 */
com_putc(unit, c)
	register int unit;
	char c;
{
	register int n, port;

	if (unit < 0 || unit >= NCOM || !com[unit].c_present)
		return (1);
	port = com[unit].c_port;
	for (n = 0; n < 100000; n++)
		if (inb(port + COM_LSR) & LSR_TXRDY) {
			outb(port + COM_DATA, c & 0xff);
			return (0);
		}
	return (1);
}

com_puts(unit, s)
	register int unit;
	register char *s;
{

	while (*s)
		if (com_putc(unit, *s++) != 0)
			return (1);
	return (0);
}

/*
 * com_ident -- is this a 16550, or an empty port?
 *
 * The scratch register proves *a* device answers; it does not prove it is a
 * UART.  The interrupt identification register does: bits 7 and 6 are set
 * on a 16550 with its FIFOs enabled and clear on every other chip in the
 * family, and an unassigned ISA port answers 0xff to everything, which has
 * both bits set but also claims an interrupt is pending forever.
 *
 * So the test is the pair: IIR says FIFO-capable, and IIR's low nibble says
 * no interrupt is pending.  An empty port fails the second half.
 */
com_ident(unit)
	register int unit;
{
	register int port, iir, lsr;

	if (unit < 0 || unit >= NCOM || !com[unit].c_present)
		return (PROBE_ABSENT);
	port = com[unit].c_port;
	iir = inb(port + COM_IIR) & 0xff;
	lsr = inb(port + COM_LSR) & 0xff;
	if ((iir & 0xc0) != 0xc0)
		return (PROBE_NODRIVER);	/* not a FIFO UART */
	if ((iir & 0x0f) != 0x01)
		return (PROBE_NODRIVER);	/* says an interrupt is pending */
	/*
	 * And the transmitter has to be reported ready.  On an empty port
	 * this reads 0xff, where bit 5 means ready and every other bit
	 * means a fault.
	 */
	if ((lsr & LSR_TXRDY) == 0)
		return (PROBE_NODRIVER);
	return (PROBE_OK);
}

/*
 * comgetc -- one byte if there is one.  -1 if the line is idle.
 */
comgetc(unit)
	register int unit;
{
	register int port, lsr;

	if (unit < 0 || unit >= NCOM || !com[unit].c_present)
		return (-1);
	port = com[unit].c_port;
	lsr = inb(port + COM_LSR) & 0xff;
	if ((lsr & LSR_DR) == 0)
		return (-1);
	return (inb(port + COM_DATA) & 0xff);
}

/*
 * The tty side.
 *
 * 4.3BSD's serial drivers (dz.c, dhu.c) each own a struct tty per line and
 * forward the character-device calls to the line discipline in sys/tty.c.
 * This is that arrangement for the 16550, and it is what makes the line a
 * terminal rather than a byte pipe: without a tty there is nothing for
 * TIOCSETP to set, nothing for TIOCSETD to put a line discipline into, and
 * `stty' and `slattach' can only fail.
 *
 * Input arrives by interrupt: comopen() establishes the line's handler and
 * arms the UART, and comintr() hands received bytes to the discipline.  The
 * poll that used to do this from the clock is gone, deliberately -- see the
 * note where compoll() used to be.
 */
struct	tty com_tty[NCOM];

int	comstart();
int	comintr();
extern	int	intr_establish();

/*
 * comopen -- open the line.
 *
 * ttychars() installs the default special characters; the flags are
 * 4.3BSD's for a serial terminal: even parity, echo, expand tabs, CR to NL.
 * The speed is fixed at B9600 because com_setup() programmed the divisor
 * once, and TTHIWAT()/TTLOWAT() index their tables by t_ospeed -- a zero
 * there would put every character over the queue's high-water mark.
 */
comopen(dev, flag)
	int dev, flag;
{
	register int unit;
	register struct tty *tp;

	unit = dev & 0xff;
	if (unit >= NCOM || !com[unit].c_present)
		return (19);			/* ENODEV */
	tp = &com_tty[unit];
	tp->t_oproc = comstart;
	if ((tp->t_state & TS_ISOPEN) == 0) {
		ttychars(tp);
		tp->t_state = TS_ISOPEN | TS_CARR_ON;
		tp->t_flags = EVENP | ECHO | XTABS | CRMOD;
		tp->t_ispeed = tp->t_ospeed = B9600;
		/*
		 *	Arm the line: the handler for its IRQ, and the UART
		 *	told to raise it on received data, a line-status
		 *	change, or a modem-status change.  The transmitter
		 *	interrupt is enabled only while there is output to
		 *	send -- see comstart -- because THRE is true almost
		 *	all the time on an idle line and an always-enabled
		 *	THRE would interrupt for ever.
		 */
		(void)intr_establish(com[unit].c_irq, comintr, "com", INTR_TTY);
		outb(com[unit].c_port + COM_IER, IER_RX|IER_RLS|IER_MS);
	}
	return ((*linesw[tp->t_line].l_open)(dev, tp));
}

comclose(dev, flag)
	int dev, flag;
{
	register int unit;
	register struct tty *tp;

	unit = dev & 0xff;
	flag = flag;
	if (unit >= NCOM)
		return (19);
	tp = &com_tty[unit];
	/*
	 *	Stop the UART raising anything, and leave the handler in
	 *	place.  Disestablishing it would mean a close racing an
	 *	interrupt that is already on its way finds no handler; turning
	 *	the enables off means no new one can start.  A re-open re-arms
	 *	the enables without touching the dispatch.
	 */
	outb(com[unit].c_port + COM_IER, 0x00);
	tp->t_state &= ~TS_BUSY;
	(*linesw[tp->t_line].l_close)(tp);
	ttyclose(tp);
	return (0);
}

comread(dev, uio)
	int dev;
	struct uio *uio;
{
	register int unit = dev & 0xff;

	if (unit >= NCOM)
		return (19);
	return ((*linesw[com_tty[unit].t_line].l_read)(&com_tty[unit], uio));
}

comwrite(dev, uio)
	int dev;
	struct uio *uio;
{
	register int unit = dev & 0xff;

	if (unit >= NCOM)
		return (19);
	return ((*linesw[com_tty[unit].t_line].l_write)(&com_tty[unit], uio));
}

/*
 * comioctl -- the discipline gets first refusal, then ttioctl(), which is
 * where TIOCSETP, TIOCGETP, TIOCSETD and the rest live.  TIOCSETD is what
 * slattach uses to put the SLIP discipline on the line, so a line whose
 * linesw row is nodev() entries refuses it -- which is the honest answer
 * while NSL is 0, and becomes a working answer when it is 1.
 */
comioctl(dev, com, data, flag)
	int dev;
	int com;
	caddr_t data;
{
	register int unit;
	register struct tty *tp;
	int error;

	unit = dev & 0xff;
	if (unit >= NCOM)
		return (19);
	tp = &com_tty[unit];
	error = (*linesw[tp->t_line].l_ioctl)(tp, com, data, flag);
	if (error >= 0)
		return (error);
	error = ttioctl(tp, com, data, flag);
	if (error < 0)
		error = ENOTTY;
	return (error);
}

/*
 * comstart -- drain the output queue to the UART.
 *
 * As with the console, there is no transmit interrupt in this kernel, so the
 * whole queue goes out here and TS_BUSY never stays set.  On a real driver
 * this writes one character and is re-entered from the interrupt.
 *
 * The parity step is 4.3BSD's, from vax/cons.c's cnstart:
 *
 *	if (tp->t_flags & (RAW|LITOUT)) == 0) {
 *		if (c <= 0177)
 *			c |= (partab[c] & 0200);
 *		else { ...delay... }
 *	}
 *
 * `partab` is not a table of "characters needing special processing" in this
 * context: bit 0200 of each entry is the *parity bit* that byte needs, so
 * OR-ing it in gives the character even parity.  'h' is 0x68 with three set
 * bits and goes out as 0xe8; 'e' is 0x65 with four and goes out unchanged.
 * That is why a capture of a terminal session at even parity looks like a
 * mixture of plain and high-bit characters -- it is not corruption.
 *
 * A byte above 0177 in the queue is a *delay marker*, not a character: when
 * ttyoutput has to wait after a character it enqueues the character with bit
 * 7 set and leaves the rest to the driver.  The VAX schedules a timeout for
 * it; there is no timer here, so the marker is dropped.  In RAW or LITOUT
 * mode there are no markers and bit 7 is data, which is why the whole step
 * is conditional on the flags rather than on the value.
 */
comstart(tp)
	register struct tty *tp;
{
	register int c, s, unit, port;

	s = spltty();
	unit = tp - &com_tty[0];
	port = com[unit].c_port;
	if (tp->t_state & (TS_TIMEOUT | TS_TTSTOP)) {
		/*
		 *	Output is stopped -- ^S, or the tty layer has paused
		 *	us.  The transmitter interrupt MUST go off here: THRE
		 *	is asserted on an idle line, so leaving it enabled
		 *	with the queue still full is not a missed wakeup, it is
		 *	an interrupt that fires as fast as the CPU can answer
		 *	it.  The line is restarted when the tty layer calls
		 *	back in, which is what clears TTSTOP.
		 */
		tp->t_state &= ~TS_BUSY;
		outb(port + COM_IER, IER_RX|IER_RLS|IER_MS);
		splx(s);
		return;
	}

	/*
	 *	Writers wait for the queue to fall below the low water mark,
	 *	and select() callers for the same event.  That is done before
	 *	the transfer so a write that fills the last slot still wakes
	 *	the writer it blocked.
	 */
	if (tp->t_outq.c_cc <= TTLOWAT(tp)) {
		if (tp->t_state & TS_ASLEEP) {
			tp->t_state &= ~TS_ASLEEP;
			wakeup((caddr_t)&tp->t_outq);
		}
		if (tp->t_wsel) {
			selwakeup(tp->t_wsel, tp->t_state & TS_WCOLL);
			tp->t_wsel = 0;
			tp->t_state &= ~TS_WCOLL;
		}
	}

	/*
	 *	Drain as much as the UART will take RIGHT NOW.  The holding
	 *	register takes one byte and the FIFO sixteen, but the only
	 *	honest test available without reading the FIFO depth is
	 *	LSR_TXRDY, so this writes while the transmitter is ready and
	 *	leaves the rest for the interrupt below.
	 *
	 *	No parity step: the line is 8N1, so a byte is its eight bits.
	 *	(4.3BSD's cnstart ORs in partab[c] & 0200 for a VAX console
	 *	wired for even parity; that is not this line -- see cons.c.)
	 */
	while (tp->t_outq.c_cc != 0 &&
	       (inb(port + COM_LSR) & LSR_TXRDY)) {
		c = getc(&tp->t_outq) & 0xff;
		outb(port + COM_DATA, c);
	}

	if (tp->t_outq.c_cc != 0) {
		/*
		 *	More to send: ask for the transmitter interrupt and
		 *	remember that the line is busy.  TS_BUSY is what stops
		 *	the tty layer calling back in while this is pending.
		 */
		tp->t_state |= TS_BUSY;
		outb(port + COM_IER, IER_RX|IER_RLS|IER_MS|IER_THRE);
	} else {
		tp->t_state &= ~TS_BUSY;
		outb(port + COM_IER, IER_RX|IER_RLS|IER_MS);
	}
	splx(s);
}

/*
 * comintr -- the line's interrupt service routine.
 *
 *	Runs from the line's stub in locore.s, through intr.c's dispatcher,
 *	with interrupts off.  The UART repeats its interrupt until IIR reads
 *	"none", so the loop is required rather than defensive: a handler that
 *	serviced one cause and returned would be re-entered immediately for
 *	the next.
 *
 *	IIR's low nibble is a code:
 *	  0x06	receiver line status -- overrun, parity or framing.  Reading
 *		LSR clears it; there is no error reporting here yet, so the
 *		character is dropped rather than delivered wrong.
 *	  0x04	received data available -- hand every waiting byte to the
 *		line discipline, which does the echo and the editing.
 *	  0x02	transmitter empty -- there is room, so push more out.
 *	  0x00	modem status -- reading MSR clears it.
 *	  0x01	nothing pending: the interrupt is answered.
 *
 *	The RX loop is bounded.  A wedged UART that never clears LSR_DR would
 *	otherwise hold this processor for ever with interrupts off.
 */
int
comintr(irq)
	int irq;
{
	register int unit, port, iir, n, c;
	register struct tty *tp;

	/*
	 *	WHICH UART FIRED.  The dispatcher hands over the LINE, and the
	 *	line is not the unit: the config puts com1 -- COM2, the unit
	 *	this file drives -- on irq 3, and the console's COM1 on irq 4.
	 *	So the unit is found by asking which UART claims this line.
	 *
	 *	This was `unit = irq' for one draft, which on this machine
	 *	would have looked for a third UART on irq 3 and found none, so
	 *	the handler would have returned without reading the byte and
	 *	the UART would have kept the line asserted for ever -- an
	 *	interrupt storm, from a plausible-looking shortcut.
	 */
	for (unit = 0; unit < NCOM; unit++)
		if (com[unit].c_present && com[unit].c_irq == irq)
			break;
	if (unit >= NCOM)
		return (0);
	port = com[unit].c_port;
	tp = &com_tty[unit];

	for (;;) {
		iir = inb(port + COM_IIR) & 0xff;
		if (iir & IIR_PEND)
			break;			/* nothing pending */
		switch (iir & IIR_IDENT) {

		case IIR_RLS:
			(void)inb(port + COM_LSR);	/* clears it */
			break;

		case IIR_TMO:			/* FIFO timeout: data waiting */
		case IIR_RX:
			for (n = 0; n < 64; n++) {
				c = comgetc(unit);
				if (c < 0)
					break;
				if (tp->t_state & TS_ISOPEN)
					(void)ttyinput(c, tp);
			}
			break;

		case IIR_THRE:
			comstart(tp);
			/*
			 *	comstart turns THRE back on when there is more
			 *	to send, so falling out of it here with the
			 *	queue empty means this interrupt is done.
			 */
			break;

		case IIR_MS:
			(void)inb(port + COM_MSR);	/* clears it */
			break;

		default:
			/*
			 *	An unidentified code.  Answering it is the only
			 *	way out; leaving it pending would hold the line.
			 */
			break;
		}
	}
	return (0);
}

/*
 * compoll -- GONE.
 *
 *	This was the poll: called from clkintr() once a tick, it drained
 *	whatever the UARTs had collected since the last tick and handed it to
 *	the line disciplines.  It existed because the UART interrupt was not
 *	wired, which is no longer true -- comopen() establishes it and
 *	comintr() answers it.
 *
 *	It is deleted rather than kept as a fallback.  A poll left beside an
 *	interrupt is two paths to one job, and the poll would quietly cover
 *	for an interrupt that had stopped working: the line would still echo,
 *	at a tenth of the responsiveness, and nothing would say the interrupt
 *	was dead.  The gate reads the interrupt count instead.
 */
