/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * sl.h -- how many of this line discipline are configured.
 *
 * 4.3BSD's config generates one of these per discipline from the kernel
 * description: bk.h from "bk" devices (the Berkeley terminal mux), tb.h from
 * "tb" (the tablet line discipline), sl.h from "sl" (SLIP).  This port has
 * none of them yet -- the console is not even a tty until tty.c is ported, and
 * tty_conf.c reads these counts to decide whether to put a discipline's
 * functions in linesw[] or nodev() entries.
 *
 * The count is **one**: net/if_sl.c is on the medium, com.c has a tty for
 * slattach to put a discipline on, and tty_conf.c picks up slopen, slclose,
 * sltioctl, slinput and slstart from this number without being edited --
 * which is what the counts are for.
 *
 * This is the line that decides whether TIOCSETD with SLIPDISC works.  At
 * zero, linesw[SLIPDISC] is a row of nodev() entries and slattach fails at
 * its second ioctl; at one, it is the real discipline.
 */
#define	NSL	1
