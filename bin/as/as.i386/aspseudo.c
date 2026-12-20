/*
 * Copyright (c) 1982 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)aspseudo.c	7.1 (Berkeley) 5/9/26
 */

#include <stdio.h>
#include "as.h"

/*
 * OP macro maps awk output to Tahoe struct Instab layout:
 *
 * Struct Instab (must overlay Tahoe struct instab):
 *   char *I_name;     offset 0 (4 bytes)  — overlays nlist.n_un.n_name
 *   u_char I_opcode;  offset 4 (1 byte)   — overlays nlist.n_type   ← syminstall reads THIS
 *   char I_nargs;     offset 5 (1 byte)   — overlays nlist.n_other
 *   char I_args[6];   offset 6-11 (6 bytes) — overlays nlist.n_desc[2] + n_value[4]
 *   u_char I_s_tag;   offset 12 (1 byte)
 *   char I_pad[3];    offset 13-15 (3 bytes) — eopcode stashed at [0]
 *
 * The awk-generated instrs.as produces:
 *   OP("name_str", eopcode, popcode, nargs, a1, a2, a3, a4, a5, a6)
 *
 * popcode → I_opcode (offset 4 = n_type, where syminstall reads opcode)
 * nargs   → I_nargs  (offset 5 = n_other)
 * a1..a6  → I_args[0..5] (offsets 6-11 = n_desc + n_value)
 * tag     → I_s_tag
 * eopcode → I_pad[0]
 */
#define OP(name, eopcode, popcode, nargs, arg1, arg2, arg3, arg4, arg5, arg6) \
	{ \
		name, popcode, nargs, arg1, arg2, arg3, arg4, arg5, arg6, \
		(nargs == 0 ? INST0:INSTn), eopcode \
	}
#define PSEUDO(name, value, tag) \
	{ \
		name, value, 0, \
		0, 0, 0, 0, 0, 0, \
		tag, 0, 0, 0 \
	}

readonly struct Instab instab[] = {
#include "instrs.as"
PSEUDO("\0\0\0\0\0\0\0\0\0\0", 0, 0)
};