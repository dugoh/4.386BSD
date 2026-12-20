/*
 * lpa.c -- the parallel printer port, polled.
 *
 * 386BSD's lpa(4): the same PC parallel port lpt.c drives, without using
 * its interrupt.  It is the alternative for a port whose /ACK line is not
 * wired, or for a machine description that gives the printer no irq.
 *
 * lpt.c is the 4.3BSD printer driver: canonicalised output, a clist, the
 * /ACK interrupt and the timeout watchdog.  This one is deliberately the
 * simpler thing 386BSD ships beside it: a polled transmit, byte at a
 * time, waiting for the printer's BUSY line to clear with a short spin
 * and then a one-tick sleep (386BSD's pushbytes() with tsleep() replaced
 * by sleep() plus a timeout to wake it, since this kernel has no tsleep).
 * It never touches LPC_IRQEN, and it never installs a handler.
 */
#include "param.h"
#include "systm.h"
#include "autoconf.h"
#include "uio.h"
#include "errno.h"
#include "malloc.h"
#include "lptreg.h"

#define	LPAUNIT(dev)	((dev) & 0x07)
#define	NLPAF		4
#define	LPABUFSIZE	1024
#define	LPASPIN		2000		/* polls before yielding a tick */
#define	LPPRI		PRIBIO

struct lpa_softc {
	short	sc_port;
	short	sc_present;
	short	sc_open;
	short	sc_flags;
	char	*sc_inbuf;
};
struct lpa_softc lpa_softc[NLPAF];

/*
 * lpa_wake -- the one-shot timer that ends a busy wait's sleep.
 *
 * This kernel's sleep() has no timeout of its own (no tsleep), so the
 * polled driver arms this before sleeping and the clock wakes it; the
 * caller re-tests the status and spins again.
 */
lpa_wake(arg)
	caddr_t arg;
{

	wakeup(arg);
	return (0);
}

/*
 * lpaprobe -- the data-register latch test, as lpt.c's.
 *
 * The control register is put in its idle state and LPC_IRQEN is never
 * set: this driver is the polled one.
 */
lpaprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int unit, back;
	register struct lpa_softc *sc;

	irq = irq;
	unit = isa_probe_unit;
	if (unit < 0 || unit >= NLPAF)
		return (PROBE_ABSENT);
	outb(port + LPT_CTRL, LPC_SELECTIN | LPC_INIT);
	outb(port + LPT_DATA, 0x5a);
	back = inb(port + LPT_DATA) & 0xff;
	if (back != 0x5a)
		return (PROBE_ABSENT);
	outb(port + LPT_DATA, 0xa5);
	if ((inb(port + LPT_DATA) & 0xff) != 0xa5)
		return (PROBE_ABSENT);
	outb(port + LPT_DATA, 0x00);

	sc = &lpa_softc[unit];
	sc->sc_port = port;
	sc->sc_present = 1;
	sc->sc_open = 0;
	sc->sc_flags = flags & 07;
	sc->sc_inbuf = 0;
	printf(" lpa");
	return (PROBE_OK);
}

lpaopen(dev, flag)
	int dev, flag;
{
	register int unit, n;
	register struct lpa_softc *sc;

	flag = flag;
	unit = LPAUNIT(dev);
	if (unit < 0 || unit >= NLPAF || !lpa_softc[unit].sc_present)
		return (ENXIO);
	sc = &lpa_softc[unit];
	if (sc->sc_open)
		return (EBUSY);
	sc->sc_inbuf = malloc(LPABUFSIZE, M_DEVBUF, M_WAITOK);
	if (sc->sc_inbuf == 0)
		return (ENOMEM);
	outb(sc->sc_port + LPT_CTRL, LPC_SELECTIN | LPC_INIT);
	for (n = 0; n < 100000; n++)
		if ((inb(sc->sc_port + LPT_STATUS) & LPS_BUSY) != 0)
			break;
	if (n >= 100000) {
		free(sc->sc_inbuf, M_DEVBUF);
		sc->sc_inbuf = 0;
		return (EBUSY);
	}
	sc->sc_open = 1;
	return (0);
}

lpaclose(dev, flag)
	int dev, flag;
{
	register int unit;
	register struct lpa_softc *sc;

	flag = flag;
	unit = LPAUNIT(dev);
	if (unit < 0 || unit >= NLPAF || !lpa_softc[unit].sc_present)
		return (ENXIO);
	sc = &lpa_softc[unit];
	if (sc->sc_open) {
		outb(sc->sc_port + LPT_CTRL, LPC_SELECTIN | LPC_INIT);
		sc->sc_open = 0;
		if (sc->sc_inbuf != 0) {
			free(sc->sc_inbuf, M_DEVBUF);
			sc->sc_inbuf = 0;
		}
	}
	return (0);
}

/*
 * lpa_pushbytes -- spin, yield a tick if the printer is busy, strobe the
 * next byte.  The 386BSD lpa pushbytes() with its adaptive spin.
 */
lpa_pushbytes(sc, cp, n)
	register struct lpa_softc *sc;
	register char *cp;
	register int n;
{
	register int spin, s;

	while (n > 0) {
		spin = 0;
		while ((inb(sc->sc_port + LPT_STATUS) & LPS_BUSY) == 0) {
			if (cold) {
				if (++spin > 1000000)
					return (EIO);
				continue;
			}
			if (++spin >= LPASPIN) {
				timeout(lpa_wake, (caddr_t)sc, 1);
				s = spltty();
				sleep((caddr_t)sc, LPPRI);
				splx(s);
				spin = 0;
			}
		}
		outb(sc->sc_port + LPT_DATA, *cp++ & 0xff);
		outb(sc->sc_port + LPT_CTRL,
		    LPC_SELECTIN | LPC_INIT | LPC_STROBE);
		outb(sc->sc_port + LPT_CTRL, LPC_SELECTIN | LPC_INIT);
		n--;
	}
	return (0);
}

lpawrite(dev, uio)
	int dev;
	struct uio *uio;
{
	register int unit, error;
	register unsigned n;
	register char *cp;
	register struct lpa_softc *sc;

	unit = LPAUNIT(dev);
	if (unit < 0 || unit >= NLPAF || !lpa_softc[unit].sc_present)
		return (ENXIO);
	sc = &lpa_softc[unit];
	if (!sc->sc_open || sc->sc_inbuf == 0)
		return (EIO);
	while (uio->uio_resid > 0) {
		n = uio->uio_resid;
		if (n > LPABUFSIZE)
			n = LPABUFSIZE;
		cp = sc->sc_inbuf;
		error = uiomove(cp, (int)n, UIO_WRITE, uio);
		if (error)
			return (error);
		error = lpa_pushbytes(sc, cp, (int)n);
		if (error)
			return (error);
	}
	return (0);
}
