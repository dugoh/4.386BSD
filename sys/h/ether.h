/*
 * ether.h -- number of Ethernet interfaces.
 *
 * Upstream this is written by config into the machine's configuration
 * directory, one line per interface count.  net/if.c includes it
 * unconditionally and then guards its Ethernet block with
 *
 *	#if defined(INET) && NETHER > 0
 *
 * so the file has to exist even before anything below it does.
 *
 * The machine description (sys/conf/KX386) declares one:
 *
 *	device		we0	at isa? port 0x300 irq 9 flags 1
 *
 * which is the emulated NE2000.  So the count is 1, and it is the true count
 * of declared interfaces -- but the driver behind it is not written yet:
 * i386/conf.c has a placeholder in cdevsw where it belongs, and nothing
 * probes port 0x300.
 *
 * That combination is deliberate and is why the guard above matters.  INET
 * is not defined either, so the block is inert today.
 */
#define	NETHER	1
