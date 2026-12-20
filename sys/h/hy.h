/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * hy.h -- how many HYPERchannel interfaces are configured.
 *
 * 4.3BSD's config generates this from the kernel description; in_proto.c
 * reads it to decide whether to register the HYPERchannel protocol family
 * with domaininit().  This machine has no HYPERchannel adaptor and no driver
 * for one -- it is a 1970s mainframe channel interface -- so the count is
 * zero and the family is not registered.
 *
 * Same arrangement as bk.h, tb.h and sl.h: the count exists so the shared
 * source needs no edit to exclude a driver, and saying zero is the honest
 * description of what is here.
 */
#define	NHY	0
