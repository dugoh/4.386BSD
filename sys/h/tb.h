/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * tb.h -- how many of this line discipline are configured.
 *
 * 4.3BSD's config generates one of these per discipline from the kernel
 * description: bk.h from "bk" devices (the Berkeley terminal mux), tb.h from
 * "tb" (the tablet line discipline), sl.h from "sl" (SLIP).  This port has
 * none of them yet -- the console is not even a tty until tty.c is ported, and
 * tty_conf.c reads these counts to decide whether to put a discipline's
 * functions in linesw[] or nodev() entries.
 *
 * So the count is zero, which is the honest statement: the row exists and
 * refuses.  When the SLIP discipline is ported for slattach and tip, sl.h
 * grows a 1 here and tty_conf.c picks up slopen/slinput/slstart without being
 * edited -- which is what the counts are for.
 */
#define	NTB	0
