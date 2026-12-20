/*
 * Copyright (c) 1985 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * ops.i386.c -- the machine operator table, on this machine.
 *
 * 4.3BSD gives dbx one of these per machine, and on VAX and Tahoe it is a
 * real table: 175 lines of
 *
 *	OP("movl", CORE, 0xd0, 2, A_RL, A_WL, 0,0,0,0)
 *
 * because on those machines an opcode byte names its own operand formats.
 * dbx builds ioptab[256] from it at startup and printop() walks the table
 * one operand at a time.
 *
 * AN i386 TABLE CANNOT WORK THAT WAY.  The same 0x8b means "load a register
 * from r/m" and what follows is decided by the ModRM byte, which may be
 * followed by a SIB byte and a displacement -- none of which the first byte
 * tells you.  This port already faced that for adb and answered it with
 * xdis (usr/src/lib/xdis/xdis.c): a state machine over the bytes
 * that returns the instruction's text AND its length, gated against GNU
 * objdump on this port's own object code -- 928 instructions, offset for
 * offset.  A debugger built on it disassembles what is really there.
 *
 * So this file is nearly empty, and that is the point: the decoder is xdis,
 * and i386.c's printop() calls xdecode().
 *
 * HOW makedefs READS THIS FILE, because the shape here is not arbitrary.
 * makedefs generates ops.h from the `public' declarations and from the
 * bodies of `#ifndef public ... #endif' blocks.  So anything another file
 * needs -- a type, a #define, a size -- must live in the #ifndef block, and
 * anything it calls must be marked `public'.  Getting that wrong does not
 * fail to compile here; it fails in a different file, from ops.h.
 */

#include "defs.h"
#include "ops.h"

#ifndef public

/*
 *	No Optab and no SYSSIZE.
 *
 *	Both belong to a machine whose opcode byte describes its operands and
 *	whose system calls are a numbered table.  This machine has neither, so
 *	neither type is declared -- an unused `struct Optab' in the header
 *	would invite a later reader to fill it in and wonder why nothing
 *	decoded.
 */

#endif

/*
 *	The register names, in the order machine/reg.h indexes pcb_reg[].
 *
 *	That order is PUSHA order -- edi first, eax last -- because it is the
 *	order the hardware pushes them.  regname[] is indexed by those same
 *	numbers, so `regname[PC]' is `pc'.
 *
 *	pcb_reg[PC] and pcb_reg[PS] hold the saved eip and eflags, so those
 *	rows say what the word really is rather than carrying the VAX's names
 *	over.  The other spellings a user types -- `eip', `eflags', `fp',
 *	`sp' -- are aliases resolved by name in i386.c, not extra rows here:
 *	this array is indexed by number and must stay exactly NREG long.
 */
public String regname[] = {
	"edi", "esi", "ebp", "ebx", "edx", "ecx", "eax", "pc", "ps", "esp"
};

/*
 *	optab_init -- nothing to initialise.
 *
 *	main() calls this so a machine WITH a table can build its opcode
 *	index.  xdis decodes from the bytes, so there is no table and no
 *	index.  The call is kept because main() makes it.
 */
public optab_init()
{
}
