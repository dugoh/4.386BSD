/*
 * imp.h -- number of IMP interfaces.
 *
 * The IMP is the ARPANET's Interface Message Processor, and 4.3BSD's VAX
 * configuration can have one attached; GENERIC/imp.h in the release is the
 * single line "#define NIMP 0" and every real VAX config writes its own
 * count.  uipc_domain.c includes this header unconditionally and then guards
 * ADDDOMAIN(imp) with "#if NIMP > 0", so the file has to exist even on a
 * machine that has no such interface.
 *
 * This machine has none: the IMP was VAX-unibus hardware and there is no
 * equivalent.  Zero is the true count, not a stub.
 */
#define	NIMP	0
