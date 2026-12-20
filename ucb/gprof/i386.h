/*
 * i386.h -- machine definitions for gprof on the i386.
 *
 *	gprof.h has this shape for the machines it was written for:
 *
 *		#if vax
 *		#   include "vax.h"
 *		#endif
 *		#if sun ... #if tahoe ...
 *
 *	and no i386 branch, so the port's gprof.h adds one.  What the
 *	shared code then needs from this file is three macros; the rest of
 *	vax.h is the VAX operand-mode model, which has no counterpart here
 *	-- i386.c decodes instructions with the port's own decoder,
 *	usr/src/lib/xdis, instead of walking a mode byte.
 *
 *	CALLS -- the opcode of the direct call instruction.
 *
 *	On the VAX that is `calls' (0xfb), with the argument count in a
 *	following mode byte.  Here a direct call is one instruction:
 *
 *		e8 dd dd dd dd		call rel32
 *
 *	with the target five bytes past the opcode, and the displacement
 *	signed.  `call *reg' (0xff /2) and `call *mem' are the indirect
 *	form, which findcall adds to gprof's indirect child; see i386.c.
 */
#define	CALLS		0xe8

/*
 *	OFFSET_OF_CODE -- how many bytes of code follow a routine's entry
 *	address.  On the VAX the symbol points at a two-byte entry mask, so
 *	2.  An i386 routine has no entry mask: its symbol is its first
 *	instruction, so the offset is 0.
 *
 *	gprof.c's alignentries() uses UNITS_TO_CODE to move an entry point
 *	into the bucket where the routine's first instruction is sampled.
 */
#define	OFFSET_OF_CODE	0
#define	UNITS_TO_CODE	(OFFSET_OF_CODE / sizeof(UNIT))

/*
 *	operandenum -- gprof.h declares operandmode() with this type, and the
 *	declaration needs a type.  The VAX's enum opermodes names its mode
 *	byte's fields; i386.c does not use it and does not define
 *	operandmode(), so this is a placeholder to satisfy the prototype --
 *	not a claim that the i386 has one operand mode.
 */
enum opermodes {
    literal
};
typedef enum opermodes	operandenum;
