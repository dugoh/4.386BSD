/*
 * pc.c -- the interrupt controller and the interval timer.
 *
 * This is not a device in the sense the others are: nothing writes to it,
 * and every interrupt the machine takes has already passed through it by
 * the time a driver sees one.  But it is declared in the config file like
 * everything else, because a machine with no 8259 has no interrupts at
 * all, and a boot that does not say whether it found one is a boot that
 * cannot be read.
 *
 * The probe writes and reads back the interrupt mask register.  A real
 * 8259 answers with what was written; an empty port on an ISA bus reads
 * 0xff however it is written, which is why the value is chosen not to be
 * 0xff.
 */
#include "param.h"
#include "autoconf.h"

pcprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int imr, save;

	irq = irq;
	flags = flags;

	imr = port + 1;			/* mask register, master */
	save = inb(imr);
	outb(imr, 0x5a);
	if ((inb(imr) & 0xff) != 0x5a) {
		outb(imr, save);
		return (PROBE_ABSENT);
	}
	outb(imr, save);
	return (PROBE_OK);
}
