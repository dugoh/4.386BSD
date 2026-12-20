/*
 * autoconf.h -- the device attachment table and what walks it.
 *
 * 4.3BSD's equivalent lives in sys/h/autoconf.h and is VAX-shaped: it
 * describes uba and mba controllers, drives, slaves and an address space
 * per bus, because a VAX controller answers questions about what is
 * attached to it.  There is no such dialogue on an ISA bus.  An ISA device
 * is at a fixed port with a fixed interrupt or it is not there at all, so
 * the description in the config file *is* the topology, and the only
 * question left is whether anything answers at the address given.
 *
 * So this keeps 4.3BSD's shape -- one table, walked in order, each entry
 * with a driver and a probe -- and drops the bus dialogue.
 */
#ifndef _SYS_AUTOCONF_H_
#define _SYS_AUTOCONF_H_

struct isadev {
	short	dv_id;		/* DEV_xxx, from devnames.h */
	short	dv_unit;	/* unit number from the config */
	short	dv_port;	/* base i/o port */
	short	dv_irq;		/* interrupt line, or -1 */
	short	dv_drq;		/* dma channel, or -1 */
	short	dv_flags;	/* the config's "flags" word */
	int	(*dv_probe)();	/* the driver's probe, from ioconf.c */
};

#ifdef KERNEL
extern struct isadev	isadev[];	/* ioconf.c: the table */
extern int		nisadev;	/* ioconf.c: how many entries */
/*
 * The unit of the row being probed.  isa_attach() sets this before each
 * probe call: a probe's arguments are the row's port, irq and flags, and
 * for a driver with two units on one port (wd's master and slave) the
 * unit is what tells them apart.  Without it wdprobe() probed the master
 * for both rows, so an absent slave reported attached.
 */
extern int		isa_probe_unit;
extern int		nisaattached;	/* how many answered */
extern int		nisabsent;	/* how many are not on the machine */
extern int		nisnodriver;	/* how many answered but cannot be driven */

/*
 * What a probe returns.  Zero is 4.3BSD's convention for "answered", and
 * anything else is an error the driver may explain on the console.
 */
/*
 * Device classes, for the interrupt priority ladder.  A driver declares
 * which one it belongs to when it establishes its line, and that is what
 * decides which spl level masks it.  This is 386BSD's devtab_tty /
 * devtab_bio / devtab_net split, which is also 4.3BSD's PSR levels.
 */
#define	INTR_TTY	0
#define	INTR_BIO	1
#define	INTR_NET	2

#define	PROBE_OK	0
#define	PROBE_ABSENT	1	/* nothing at that address */
#define	PROBE_NODRIVER	2	/* present, but this port cannot drive it */
#endif

#endif /* _SYS_AUTOCONF_H_ */
