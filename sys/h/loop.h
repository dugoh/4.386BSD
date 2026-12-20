/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * loop.h -- how many loopback interfaces are configured.
 *
 * 4.3BSD's config generates this from the "pseudo-device loop" line in the
 * machine description; init_main.c tests NLOOP and calls loattach() if it is
 * non-zero.  The count is one, because the loopback interface is not
 * optional in any useful sense -- it is the only interface this machine can
 * have until an ethernet driver exists, and it is what lets the socket layer
 * be exercised without one.
 *
 * Same arrangement as bk.h, tb.h, sl.h and hy.h: the count exists so that
 * shared source needs no edit to include or exclude a driver.
 */
#define	NLOOP	1
