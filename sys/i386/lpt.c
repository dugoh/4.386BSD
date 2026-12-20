/*
 * lpt.c -- the parallel printer port: interrupt-driven, and 4.3BSD's
 * line-printer canonicalisation.
 *
 * This is 4.3BSD's vaxuba/lp.c in its shape, on the PC's parallel port.
 *
 * THE DESIGN.  Output goes through a clist (sc_outq), exactly as the VAX
 * driver's does.  lpcanon() turns the text into what the printer can be
 * expected to do -- the printer has no cursor that moves backwards and no
 * tab stops it understands, so the driver keeps two column counters and
 * works out the padding itself:
 *
 *   sc_logcol   where the character wants to be on the page
 *   sc_physcol  where the printer's head actually is
 *
 * A tab advances the logical column to the next multiple of eight and emits
 * nothing; the spaces are only sent when something is actually printed at
 * or after that column.  So "a\tb" reaches the printer as "a       b" and a
 * line that ends in a tab sends no trailing blanks at all.  If a later
 * character wants a column the head has already passed, the driver sends a
 * carriage return and pads forward again, because there is no other way to
 * move left.
 *
 * Output starts when a byte is queued and the printer is ready, and the
 * port's /ACK pulse is an ISA interrupt when it is not.  lptintr() is
 * established in lptprobe() with intr_establish() on the line the machine
 * description gives; LPC_IRQEN is turned on ONLY while bytes are still
 * queued behind a busy printer, and turned off again when the queue
 * empties.  That is deliberate, and it is the same discipline as the VAX
 * driver's IENABLE: leaving the interrupt enabled on an idle port makes
 * every /ACK pulse a spurious interrupt, and before this there was no
 * handler at all.
 *
 * lptout() is the timeout watchdog.  A printer that never raises the
 * interrupt (an emulator with no /ACK edge, or a port whose line was
 * missed) would otherwise leave the queue full for ever.  4.3BSD's VAX
 * driver runs the same callback; here it retries the drain, and is short
 * (2 hz) after any activity and long (10 hz) when idle.
 *
 * COLD START.  During the boot self-test the clock is not yet running.  An
 * lpoutput() that finds the printer ready starts the transfer itself, so
 * the port takes the byte before the return; a busy one leaves the byte
 * queued with the interrupt armed, which is what the scheduler does after
 * boot.
 */
#include "param.h"
#include "systm.h"
#include "autoconf.h"
#include "ioctl.h"		/* struct winsize, which tty.h embeds */
#include "tty.h"		/* struct clist, getc/putc */
#include "uio.h"
#include "buf.h"
#include "time.h"		/* struct timeval, which kernel.h embeds */
#include "kernel.h"		/* hz */
#include "errno.h"
#include "lptreg.h"

#define	LPBUFSIZE	1024
#define	LPLWAT		650
#define	LPHWAT		800
#define	MAXCOL		132
#define	CAP		1		/* uppercase translation, as 4.3BSD */
#define	LPPRI		(PZERO+8)

/* state bits */
#define	OPEN		0x01
#define	TOUT		0x02		/* timeout watchdog is armed */
#define	MOD		0x04		/* something moved since the last tick */
#define	ASLP		0x08		/* a writer is asleep for room */

struct lp_softc {
	struct	clist sc_outq;	/* the output queue, as the VAX driver's */
	int	sc_state;
	int	sc_physcol;	/* where the head is */
	int	sc_logcol;	/* where the text wants to be */
	int	sc_physline;
	char	sc_flags;
	short	sc_maxcol;
	int	sc_lpchar;	/* the last byte actually sent */
	short	sc_port;
	short	sc_irq;		/* established line, or -1 */
	short	sc_present;
	int	sc_ctrl;	/* idle control-register bits, IRQEN clear */
	struct	buf *sc_inbuf;	/* lpwrite's staging buffer */
};
#define	NLPF	4
struct lp_softc lp_softc[NLPF];

#define	LPUNIT(dev)	((dev) & 0x07)

int	lptintr();		/* the interrupt handler, defined below */
int	lptout();		/* the timeout watchdog */

/*
 * A capture buffer, for testing the canonicaliser without a printer.
 *
 * 4.3BSD tests lp by wiring a printer to it; there is no printer here, and
 * what needs testing is not the wire but the column arithmetic, which
 * produces a byte stream that either matches the rules or does not.  When
 * lp_capture is set, lpoutput() appends to the buffer instead of queueing
 * the byte for the port.
 *
 * This was ten named scalars until the code generator stopped putting an
 * indexed store's value in its own base register; see HISTORY, "An indexed
 * store clobbered its own base -- FIXED, and pinned".  Now that
 * "lp_capbuf[lp_caplen++] = c" compiles, the test uses it, which is what
 * keeps the bug from coming back unnoticed.
 */
#define	LPCAPMAX 64
char	lp_capbuf[LPCAPMAX];
int	lp_caplen;
int	lp_capture;

lp_capreset()
{

	lp_caplen = 0;
	lp_capbuf[0] = 0;
}

/*
 * lp_putc -- one byte to the wire, data then strobe.
 *
 * The caller has already decided the printer is ready.  The strobe is the
 * handshake: the printer takes the byte on its falling edge and raises
 * /ACK (and /BUSY) when it wants another one.  sc_ctrl is the control
 * register with LPC_IRQEN clear; the interrupt is re-armed by lpt_drain()
 * if there is more to send.
 */
lp_putc(unit, c)
	register int unit;
	register int c;
{
	register struct lp_softc *sc = &lp_softc[unit];
	register int port;

	port = sc->sc_port;
	outb(port + LPT_DATA, c & 0xff);
	outb(port + LPT_CTRL, sc->sc_ctrl | LPC_STROBE);
	outb(port + LPT_CTRL, sc->sc_ctrl);
	sc->sc_lpchar = c & 0xff;
	return (0);
}

/*
 * lpt_drain -- move one queued byte to the printer if it will take it.
 *
 * Called with the spltty class raised (the interrupt handler runs with
 * interrupts disabled, which is just as good).  The status read is not
 * optional: on the PC the port's interrupt latch is cleared by reading
 * the status register, so a handler that skipped it would run again for
 * ever on the same /ACK.
 *
 * Only one byte is handed over per call.  On a real printer the /BUSY
 * line goes active after the strobe, and the next byte waits for the /ACK
 * interrupt (or the timeout watchdog if the interrupt is lost).  A port
 * whose emulated status stays "ready" will be offered the next byte by
 * the next lpoutput() call; the queue does not build.
 */
lpt_drain(unit)
	register int unit;
{
	register struct lp_softc *sc = &lp_softc[unit];
	register int c, st, port;

	port = sc->sc_port;
	st = inb(port + LPT_STATUS) & 0xff;
	/*
	 * Quiet the interrupt line while we work; it is re-armed below if
	 * there are bytes left that the printer could not take yet.
	 */
	outb(port + LPT_CTRL, sc->sc_ctrl);
	if ((st & LPS_BUSY) != 0 && sc->sc_outq.c_cc > 0) {
		c = getc(&sc->sc_outq);
		if (c >= 0) {
			(void) lp_putc(unit, c);
			sc->sc_state |= MOD;
		}
	}
	if (sc->sc_outq.c_cc > 0) {
		/*
		 * Still queued: the printer was busy, or it has not taken
		 * the last byte yet.  Arm the ACK interrupt if this unit
		 * has a line, and let the handler (or lptout) come back.
		 */
		if (sc->sc_irq >= 0)
			outb(port + LPT_CTRL, sc->sc_ctrl | LPC_IRQEN);
	}
	if (sc->sc_outq.c_cc <= LPLWAT && (sc->sc_state & ASLP)) {
		sc->sc_state &= ~ASLP;
		wakeup((caddr_t)&sc->sc_outq);
	}
	return (0);
}

/*
 * lpintr -- what the IRQ handler and the other entry points both call.
 *
 * lptintr() is the installed handler; lpoutput() and lpcanon() call this
 * under spltty to start or restart output, as the VAX driver's lpcanon()
 * calls lpintr() on a carriage return.
 */
lpintr(unit)
	register int unit;
{
	register int s;

	s = spltty();
	(void) lpt_drain(unit);
	splx(s);
	return (0);
}

/*
 * lptintr -- the ISA interrupt handler for the printer's line.
 *
 * The port raises this when the printer pulses /ACK -- "I took the byte,
 * send another".  Reading the status in lpt_drain() retires that latch.
 * The handler is only ever reached while LPC_IRQEN is set, which lpt_drain
 * does only when bytes are queued behind a busy printer.
 */
int
lptintr(irq)
	register int irq;
{
	register int unit;

	for (unit = 0; unit < NLPF; unit++)
		if (lp_softc[unit].sc_present &&
		    lp_softc[unit].sc_irq == irq)
			return (lpintr(unit));
	return (0);
}

/*
 * lpoutput -- one canonicalised byte into the queue, and start the port.
 *
 * The high-water mark and the sleep are the VAX driver's: a writer that
 * fills the queue waits until the interrupt has drained it below LPLWAT.
 * The sleep is on the queue's address, and lpt_drain() wakes it.
 */
lpoutput(unit, c)
	register int unit;
	register int c;
{
	register struct lp_softc *sc;
	register int s;

	if (unit < 0 || unit >= NLPF || !lp_softc[unit].sc_present)
		return (1);
	if (lp_capture != 0) {
		/*
		 * The test hook: the byte stream the canonicaliser would
		 * hand the port, without touching hardware.
		 */
		if (lp_caplen < LPCAPMAX)
			lp_capbuf[lp_caplen++] = c;
		return (0);
	}
	sc = &lp_softc[unit];
	s = spltty();
	if (sc->sc_outq.c_cc >= LPHWAT) {
		(void) lpt_drain(unit);
		while (sc->sc_outq.c_cc >= LPHWAT) {
			sc->sc_state |= ASLP;
			sleep((caddr_t)&sc->sc_outq, LPPRI);
		}
		sc->sc_state &= ~ASLP;
	}
	while (putc(c & 0xff, &sc->sc_outq) < 0) {
		(void) lpt_drain(unit);
		if (cold) {
			/* nothing to wait for before the scheduler exists */
			splx(s);
			return (1);
		}
		sc->sc_state |= ASLP;
		sleep((caddr_t)&sc->sc_outq, LPPRI);
	}
	splx(s);
	/*
	 * Start (or try to start) the transfer.  If the printer is busy
	 * this arms the interrupt and leaves the byte queued; if it is
	 * ready, the byte is at the port before this returns.
	 */
	(void) lpintr(unit);
	return (0);
}

/*
 * lpcanon -- 4.3BSD's line-printer canonicalisation.
 *
 * Column tracking and tab expansion, so that what comes out of the printer
 * is what the text asked for.  The argument is a character, not a buffer:
 * the state lives in the softc, exactly as it does upstream.
 */
lpcanon(unit, c)
	register int unit;
	register int c;
{
	register struct lp_softc *sc = &lp_softc[unit];
	register int logcol, physcol, err, s;

	/*
	 * CAP: print capitals only, on a printer that has no lowercase.  The
	 * braces become parenthesised hyphens, as 4.3BSD does it -- the
	 * recursion emits the piece that has no equivalent and then backs
	 * the column counter up so the '-' lands where the original was.
	 */
	if (sc->sc_flags & CAP) {
		register int c2;

		if (c >= 'a' && c <= 'z')
			c += 'A' - 'a';
		else
			switch (c) {

			case '{':
				c2 = '(';
				goto esc;

			case '}':
				c2 = ')';
				goto esc;

			case '`':
				c2 = '\'';
				goto esc;

			case '|':
				c2 = '!';
				goto esc;

			case '~':
				c2 = '^';

			esc:
				lpcanon(unit, c2);
				sc->sc_logcol--;
				c = '-';
			}
	}

	err = 0;
	logcol = sc->sc_logcol;
	physcol = sc->sc_physcol;
	if (c == ' ')
		logcol++;
	else
		switch (c) {

		case '\t':
			/*
			 * Advance to the next multiple of eight, and send
			 * nothing: the spaces only have to exist if something
			 * is printed at or after that column.  A tab at the
			 * end of a line therefore sends nothing at all.
			 */
			logcol = (logcol + 8) & ~7;
			break;

		case '\f':
			if (sc->sc_physline == 0 && physcol == 0)
				break;
			/* fall into ... */

		case '\n':
			if (lpoutput(unit, c)) err = 1;
			if (c == '\f')
				sc->sc_physline = 0;
			else
				sc->sc_physline++;
			physcol = 0;
			/* fall into ... */

		case '\r':
			/*
			 * Nothing is sent here.  The carriage return is
			 * emitted by the next printable character (when
			 * logcol < physcol), or the queue flush below sends
			 * what is waiting.  4.3BSD calls lpintr() here to
			 * flush its queue, and lpintr does not touch the
			 * column counters -- so sc_physcol keeps the
			 * position the head is really at.
			 */
			logcol = 0;
			if (lp_capture == 0) {
				s = spltty();
				(void) lpt_drain(unit);
				splx(s);
			}
			break;

		case '\b':
			if (logcol > 0)
				logcol--;
			break;

		default:
			/*
			 * The head cannot go backwards, so a character that
			 * wants a column already passed is reached by a
			 * carriage return and padding forwards.
			 */
			if (logcol < physcol) {
				if (lpoutput(unit, '\r')) err = 1;
				physcol = 0;
			}
			if (logcol < sc->sc_maxcol) {
				while (logcol > physcol) {
					if (lpoutput(unit, ' ')) err = 1;
					physcol++;
				}
				if (lpoutput(unit, c)) err = 1;
				physcol++;
			}
			logcol++;
		}
	if (logcol > 1000)		/* ignore long lines */
		logcol = 1000;
	sc->sc_logcol = logcol;
	sc->sc_physcol = physcol;
	return (err);
}

/*
 * lp_write -- a string through the canonicaliser.
 *
 * The boot self-test calls this with a buffer in hand; the system call
 * lpwrite() below is the uio form.  4.3BSD's lpwrite returns the number of
 * bytes it could not hand to the printer, and lpcanon() reports each
 * failure.  This used to return 0 unconditionally, which made "the parallel
 * port still takes a real write" a check that could not fail: it passed
 * whether or not a single byte reached the port.
 */
lp_write(unit, s)
	register int unit;
	register char *s;
{
	register int failed;

	failed = 0;
	while (*s)
		if (lpcanon(unit, *s++ & 0xff) != 0)
			failed++;
	return (failed);
}

/*
 * lp_flags -- set a unit's behaviour flags (CAP and friends).
 *
 * Only used to test the capital-only path, which no printer on this machine
 * needs but 4.3BSD supports and which is part of what was ported.
 */
lp_flags(unit, f)
	register int unit, f;
{

	if (unit < 0 || unit >= NLPF)
		return;
	lp_softc[unit].sc_flags = f;
}

lp_reset(unit)
	register int unit;
{

	if (unit < 0 || unit >= NLPF)
		return;
	lp_softc[unit].sc_physcol = 0;
	lp_softc[unit].sc_logcol = 0;
	lp_softc[unit].sc_physline = 0;
}

/*
 * lp_established -- is this unit's interrupt line installed?
 *
 * For the boot check: the handler is established in lptprobe(), and a
 * regression that stops doing so would otherwise leave the driver quietly
 * working only because lpoutput() kicks the port itself.
 */
lp_established(unit)
	register int unit;
{

	if (unit < 0 || unit >= NLPF)
		return (0);
	return (lp_softc[unit].sc_present != 0 &&
	    lp_softc[unit].sc_irq >= 0);
}

lptprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int unit, back;
	register struct lp_softc *sc;
	extern int intr_establish();

	unit = isa_probe_unit;
	if (unit < 0 || unit >= NLPF)
		return (PROBE_ABSENT);

	/*
	 * Put the control register in its idle state BEFORE probing: select
	 * and /INIT high, strobe off, and the interrupt line DISABLED.
	 * LPC_IRQEN is not set here, and must not be: an enabled line with
	 * no handler behind it turns every /ACK pulse into an unhandled
	 * IRQ 7.  It is turned on by lpt_drain() only when a handler is
	 * installed and output is actually waiting.
	 */
	outb(port + LPT_CTRL, LPC_SELECTIN | LPC_INIT);

	/*
	 * The data register is a latch: what is written there reads back,
	 * on a port that exists.  An empty ISA port answers 0xff to
	 * everything, and 0x5a is chosen so that it cannot be confused with
	 * one.
	 */
	outb(port + LPT_DATA, 0x5a);
	back = inb(port + LPT_DATA) & 0xff;
	if (back != 0x5a)
		return (PROBE_ABSENT);
	outb(port + LPT_DATA, 0xa5);
	if ((inb(port + LPT_DATA) & 0xff) != 0xa5)
		return (PROBE_ABSENT);
	outb(port + LPT_DATA, 0x00);

	sc = &lp_softc[unit];
	sc->sc_port = port;
	sc->sc_present = 1;
	sc->sc_flags = flags & 07;
	sc->sc_maxcol = MAXCOL;
	sc->sc_state = 0;
	sc->sc_physcol = 0;
	sc->sc_logcol = 0;
	sc->sc_physline = 0;
	sc->sc_lpchar = -1;
	sc->sc_ctrl = LPC_SELECTIN | LPC_INIT;
	sc->sc_irq = -1;
	if (irq > 0) {
		/*
		 * Record the line BEFORE unmasking it in intr_establish():
		 * an interrupt that arrives between the unmask and the store
		 * would otherwise find the handler unable to name its unit.
		 */
		sc->sc_irq = irq;
		if (intr_establish(irq, lptintr, "lpt", INTR_TTY) == 0)
			printf(" lpt");
		else {
			sc->sc_irq = -1;
			printf(" lpt(irq %d not established)", irq);
		}
	} else
		printf(" lpt");
	return (PROBE_OK);
}

lpopen(dev, flag)
	int dev, flag;
{
	register int unit, s;
	register struct lp_softc *sc;

	flag = flag;
	unit = LPUNIT(dev);
	if (unit < 0 || unit >= NLPF || !lp_softc[unit].sc_present)
		return (ENXIO);
	sc = &lp_softc[unit];
	if (sc->sc_state & OPEN)
		return (EBUSY);
	sc->sc_state |= OPEN;
	sc->sc_inbuf = geteblk(LPBUFSIZE);
	sc->sc_lpchar = -1;
	s = spltty();
	if ((sc->sc_state & TOUT) == 0) {
		sc->sc_state |= TOUT;
		timeout(lptout, (caddr_t)sc, 10 * hz);
	}
	splx(s);
	(void) lpcanon(unit, '\f');
	return (0);
}

lpclose(dev, flag)
	int dev, flag;
{
	register int unit;
	register struct lp_softc *sc;

	flag = flag;
	unit = LPUNIT(dev);
	if (unit < 0 || unit >= NLPF || !lp_softc[unit].sc_present)
		return (ENXIO);
	sc = &lp_softc[unit];
	if (sc->sc_state & OPEN) {
		/* start the page afresh for whoever opens it next */
		(void) lpcanon(unit, '\f');
		sc->sc_state &= ~OPEN;
		if (sc->sc_inbuf != 0) {
			brelse(sc->sc_inbuf);
			sc->sc_inbuf = 0;
		}
	}
	return (0);
}

/*
 * lpwrite -- the character device's write entry, with the uio the
 * syscall layer passes.
 *
 * The old entry had the shape (dev, buf, n) and was never reached through
 * the switch table with those arguments: d_write is called as (dev, uio),
 * so a real write(2) to /dev/lp handed the uio pointer where a buffer was
 * expected.  The boot self-test calls lp_write() directly and did not
 * notice.
 */
lpwrite(dev, uio)
	int dev;
	struct uio *uio;
{
	register int unit, error;
	register unsigned n;
	register char *cp;
	register struct lp_softc *sc;

	unit = LPUNIT(dev);
	if (unit < 0 || unit >= NLPF || !lp_softc[unit].sc_present)
		return (ENXIO);
	sc = &lp_softc[unit];
	if (!(sc->sc_state & OPEN) || sc->sc_inbuf == 0)
		return (EIO);
	while (uio->uio_resid > 0) {
		n = uio->uio_resid;
		if (n > LPBUFSIZE)
			n = LPBUFSIZE;
		cp = sc->sc_inbuf->b_un.b_addr;
		error = uiomove(cp, (int)n, UIO_WRITE, uio);
		if (error)
			return (error);
		while (n > 0) {
			(void) lpcanon(unit, *cp++ & 0xff);
			n--;
		}
	}
	return (0);
}

/*
 * lptout -- the timeout watchdog.
 *
 * 4.3BSD's vaxuba/lp.c runs this callback every 2 or 10 seconds: after
 * any activity (MOD) it comes back in 2 hz; otherwise it retries a queue
 * the interrupt may have missed and comes back in 10 hz.  When the unit
 * is closed and the queue is empty there is nothing left to watch, so the
 * timeout disarms (and the control register is left with the interrupt
 * line off).
 */
int
lptout(arg)
	caddr_t arg;
{
	register struct lp_softc *sc = (struct lp_softc *)arg;
	register int unit, s;

	unit = sc - &lp_softc[0];
	if (unit < 0 || unit >= NLPF || !sc->sc_present)
		return (0);
	if (sc->sc_state & MOD) {
		sc->sc_state &= ~MOD;
		timeout(lptout, arg, 2 * hz);
		return (0);
	}
	if ((sc->sc_state & OPEN) == 0 && sc->sc_outq.c_cc == 0) {
		sc->sc_state &= ~TOUT;
		outb(sc->sc_port + LPT_CTRL, sc->sc_ctrl);
		return (0);
	}
	if (sc->sc_outq.c_cc != 0) {
		s = spltty();
		(void) lpt_drain(unit);
		splx(s);
	}
	timeout(lptout, arg, 10 * hz);
	return (0);
}
