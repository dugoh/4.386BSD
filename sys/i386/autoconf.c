/*
 * Copyright (c) 1982,1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)autoconf.c	7.20 (Berkeley) 5/3/03
 */

/*
 * autoconf.c -- attach the devices the config file described.
 *
 * 4.3BSD calls this at the point in main() where a VAX would start asking
 * its controllers what is attached.  Here the description is already the
 * answer, so all that is left is to ask each driver whether anything
 * answers at the address it was given, and to say what happened.
 *
 * The report is 4.3BSD's, line per device:
 *
 *	wd0 at isa? port 0x1f0 irq 14
 *
 * and a device that does not answer gets its own line saying so, because a
 * console with no disk reported as "attached" is worse than no report.
 */

#include "param.h"
#include "systm.h"
#include <devnames.h>
#include "autoconf.h"
#include "reboot.h"

int	irqmask;		/* which interrupt lines the description claimed */

int	setroot();		/* below; 4.3BSD's, decoding the boot device */
int	setconf();		/* swapgeneric.c (generic) or the generated swap file */

irq_claimed(irq)
	register int irq;
{

	if (irq >= 0 && irq < 16)
		irqmask |= 1 << irq;
}

int	nisaattached;
int	nisabsent;
int	nisnodriver;
int	isa_probe_unit;		/* the unit about to be probed (see autoconf.h) */

/*
 * isa_print -- one line of the boot report, as 4.3BSD prints one.
 *
 * The interrupt and dma are only mentioned when the description gives
 * them: an unassigned irq of -1 is not silence, but printing "-1" for it
 * would suggest an address.
 */
/*
 * isa_name -- the driver's name for a DEV_xxx id.
 *
 * A switch, and the strings live in .text with the code that uses them,
 * which is where a string literal survives this toolchain.
 */
char *
isa_name(id)
	register int id;
{

	/*
	 *  Each case is guarded by the id existing.  devnames.h is generated
	 *  from the machine description, so a device that is not in it has
	 *  no id to name -- and a kernel built without a driver should not
	 *  have a string for it either.  This is the same conditional the
	 *  machine files use for "#if NWE > 0".
	 */
	switch (id) {
#ifdef DEV_PC
	case DEV_PC:	return ("pc");
#endif
#ifdef DEV_CONS
	case DEV_CONS:	return ("cons");
#endif
#ifdef DEV_VGA
	case DEV_VGA:	return ("vga");
#endif
#ifdef DEV_KBD
	case DEV_KBD:	return ("kbd");
#endif
#ifdef DEV_WD
	case DEV_WD:	return ("wd");
#endif
#ifdef DEV_FD
	case DEV_FD:	return ("fd");
#endif
#ifdef DEV_WE
	case DEV_WE:	return ("we");
#endif
#ifdef DEV_EL
	case DEV_EL:	return ("el");
#endif
#ifdef DEV_COM
	case DEV_COM:	return ("com");
#endif
#ifdef DEV_LPT
	case DEV_LPT:	return ("lpt");
#endif
#ifdef DEV_LPA
	case DEV_LPA:	return ("lpa");
#endif
	}
	return ("?");
}

isa_print(d)
	register struct isadev *d;
{

	printf("%s%d at isa? port 0x%x", isa_name(d->dv_id),
	    d->dv_unit, d->dv_port);
	if (d->dv_irq >= 0)
		printf(" irq %d", d->dv_irq);
	if (d->dv_drq >= 0)
		printf(" drq %d", d->dv_drq);
}

/*
 * isa_attach -- walk the table.
 *
 * Called with interrupts still masked, which is where 4.3BSD calls
 * configure(): a driver's probe may need to look at its device but must
 * not be interrupted by it.
 */
isa_attach()
{
	register struct isadev *d;
	register int r;

	nisaattached = 0;
	nisabsent = 0;
	nisnodriver = 0;
	for (d = isadev; d < &isadev[nisadev]; d++) {
		isa_print(d);
		if (d->dv_probe == 0) {
			printf(" -- no probe\n");
			continue;
		}
		isa_probe_unit = d->dv_unit;
		r = (*d->dv_probe)(d->dv_port, d->dv_irq, d->dv_flags);
		switch (r) {
		case PROBE_OK:
			printf("\n");
			nisaattached++;
			/*
			 * Record which interrupt line the driver wants.
			 *
			 * The line is NOT unmasked here.  An unmasked line
			 * with no handler delivers an interrupt that trap()
			 * would have to call unexpected and halt on -- which
			 * is the correct thing to do and the wrong thing to
			 * do *yet*.  Unmasking belongs beside the driver's
			 * interrupt routine, not in the attach loop; the
			 * claim is here so that when a handler exists there
			 * is one place that knows the line was promised.
			 */
			if (d->dv_irq >= 0)
				irq_claimed(d->dv_irq);
			break;
		case PROBE_ABSENT:
			printf(" -- not present\n");
			nisabsent++;
			break;
		case PROBE_NODRIVER:
			/*
			 *	Present but not drivable.  A driver that cannot
			 *	drive hardware it found is a hole in the port, and
			 *	the boot check below reports it as one -- so this
			 *	is counted apart from "nothing there".
			 */
			printf(" -- no driver yet\n");
			nisnodriver++;
			break;
		default:
			printf(" -- probe error %d\n", r);
			break;
		}
	}
	printf("%d devices configured, %d attached",
	    nisadev, nisaattached);
	if (nisabsent)
		printf(", %d not present", nisabsent);
	if (nisnodriver)
		printf(", %d without a driver", nisnodriver);
	printf("\n");

	/*
	 * Now that the drivers are attached, the boot device can be turned
	 * into a root device.  4.3BSD calls setroot() at exactly this point
	 * in configure(), after the devices and before swapconf().
	 */
	setroot();
	/*
	 * And then the swap configuration: setconf() is where a generic
	 * build derives the swap/dump device from the root device, as
	 * 4.3BSD's vax/swapgeneric.c does.  An explicit configuration's
	 * generated swap file carries an empty setconf(), so the call is
	 * unconditional here rather than hidden behind the VAX's `#if
	 * GENERIC' (this machine's ident is KX386, not GENERIC).
	 */
	setconf();
}

/*
 * bootdev -- the boot device, as the firmware encoded it.
 *
 * 4.3BSD keeps this in the machine's autoconf.c and fills it from the
 * register the boot program left it in (locore.s: "movl r10,_bootdev").
 * This port does the same, with locore.s reading it out of the firmware's
 * bootinfo block instead of r10.
 *
 * u_long, not dev_t, because the encoding is wider than a device number:
 * see reboot.h's B_* macros.
 */
u_long	bootdev;

/*
 * The two-character names of the block devices, indexed by major device
 * number.  Used only to print "changing root device to wd0a".  4.3BSD has
 * this table in vax/autoconf.c with one entry per VAX disk controller; this
 * machine has two block drivers, so the table has two useful entries.
 */
static	char devname[][2] = {
	'w','d',	/* 0 = wd, the ATA disks */
	'f','d',	/* 1 = fd, the floppy */
};

#define	PARTITIONSHIFT	3
#define	PARTITIONMASK	0x7

/*
 * setroot -- turn the boot device word into rootdev.
 *
 * This is 4.3BSD's function, from vax/autoconf.c, minus the part that does
 * not apply here: the VAX has to search its MBA and UBA device tables to
 * translate a boot-time controller number into a kernel one, because the
 * boot ROM numbers adaptors differently from the kernel.  An ISA machine
 * has no such indirection -- the driver knows which unit it is from the
 * minor number alone -- so the translation is just the shift and the add.
 *
 * Keeping the function's *contract* is what matters: rootdev comes from the
 * device the kernel was actually booted from, unless RB_DFLTROOT says to
 * use the compiled-in one.  Without it, rootdev is whatever conf.c happens
 * to say, and a machine booted from a second disk mounts the wrong file
 * system -- which is a hard thing to notice when both disks have one.
 */
setroot()
{
	int majdev, mindev, unit, part;
	dev_t orootdev;

	if (boothowto & RB_DFLTROOT ||
	    (bootdev & B_MAGICMASK) != (u_long)B_DEVMAGIC)
		return;
	majdev = B_TYPE(bootdev);
	if (majdev >= sizeof(devname) / sizeof(devname[0]))
		return;
	part = B_PARTITION(bootdev) & PARTITIONMASK;
	unit = B_UNIT(bootdev);
	mindev = (unit << PARTITIONSHIFT) + part;
	orootdev = rootdev;
	rootdev = makedev(majdev, mindev);
	/*
	 * If the compiled-in root is the one just calculated, there is
	 * nothing to say and nothing to adjust.
	 */
	if (rootdev == orootdev)
		return;

	printf("Changing root device to %c%c%d%c\n",
		devname[majdev][0], devname[majdev][1],
		mindev >> PARTITIONSHIFT, part + 'a');
}
