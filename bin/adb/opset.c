#ifndef lint
static	char sccsid[] = "@(#)opset.c -- i386, over xdis";
#endif /* lint */
/*
 *	UNIX debugger
 *	Instruction printing.
 *	MACHINE DEPENDENT -- and this is the whole of what that means here.
 *
 *	4.3BSD's opset.c is 580 lines: a VAX operand decoder that reads one
 *	byte at a time from `dot', consults instrs.adb for the opcode's
 *	argument classes, and prints each argument as it goes.  On the VAX that
 *	is necessary, because an operand's LENGTH depends on its MODE, which is
 *	encoded in the opcode byte and varies per instruction.
 *
 *	An i386 decoder cannot work that way and does not want to.  An
 *	instruction's length here depends on the ModRM byte, on whether a SIB
 *	byte follows, and on the operand size prefix -- none of which the first
 *	byte tells you.  So this file does what a real i386 adb does: it reads a
 *	fixed window of bytes at `dot' and hands them to a decoder that knows
 *	the whole encoding, and takes back both the text and the length.
 *
 *	That decoder is xdis (usr/src/bin/xdis), which is gated against GNU
 *	objdump on this port's own object code -- 928 instructions, offset for
 *	offset.  Using it here is the point of having written it: a debugger
 *	whose disassembler has its own bugs teaches you the wrong machine code.
 */
#include "defs.h"

/*
 *	The window a single x86 instruction may occupy.  The architecture's
 *	own limit is 15 bytes; 16 is the round number and gives the decoder a
 *	byte it will never use.
 */
#define	MAXINS	16

extern	int	xdecode();	/* xdis: length and text, one instruction */

L_INT		dot;
INT		dotinc;

/*
 *	mkioptab -- build the opcode-to-table index.
 *
 *	Upstream's fills ioptab[256][256] from instrs.adb at startup so that
 *	decoding an instruction is an array lookup.  xdis decodes from the
 *	bytes themselves and needs no table, so there is nothing to build.  The
 *	call is kept because main() makes it and because a future opcode table
 *	would belong here.
 */
mkioptab()
{

	dotinc = 1;
}

/*
 *	printins -- print the instruction at `addr'.
 *
 *	adb's contract, in its own words: print one instruction and set
 *	dotinc to its length so the caller can advance.  The third argument is
 *	the ADDRESS of the instruction, not its first word -- which is a
 *	deliberate departure from upstream, where the argument was the word
 *	read at dot.  A word is not enough for this machine: an instruction can
 *	be fifteen bytes, and the first four do not say how many.
 *
 *	The bytes come through get(), not from memory directly, because `dot'
 *	may name a core file or a stopped process rather than this address
 *	space.  A byte that cannot be read stops the instruction: printing
 *	part of a instruction past the end of the object it lives in would be
 *	an invention, and adb's whole value is that it prints what is there.
 */
printins(fmt, idsp, addr)
	char	fmt;
	int	idsp;
	L_INT	addr;
{
	register int i, len;
	char	buf[MAXINS];
	char	text[256];
	char	*p;

	for (i = 0; i < MAXINS; i++)
		buf[i] = (char)get((off_t)(addr + i), idsp);
	/*
	 *	The decoder answers with the length and the text.  Its output
	 *	uses the port assembler's syntax -- AT&T, source then
	 *	destination -- which is the assembly everybody reads here.
	 */
	len = xdecode(buf, text);
	if (len <= 0) {
		printf("%s", "?"); 
		dotinc = 1;
		return;
	}
	for (p = text; *p; p++)
		printc(*p);
	dotinc = len;
}

/*
 *	exect is NOT defined here any more.
 *
 *	This file used to define
 *
 *		int exect(f, av, ev) { return (-1); }
 *
 *	with a comment saying 4.3BSD had removed exect(2) and this port had no
 *	such call -- so adb could not start a program at all.  Both halves of
 *	that were wrong.  exect(3) is an ordinary libc wrapper
 *	(lib/libc/i386/sys/exect.s) around execve, and doexec() in runpcs.c
 *	calls it on EVERY `:r', not on some VAX-only EDDT path.  Returning -1
 *	made `:r' print the program name as an error and exit.
 *
 *	Deleting the stub lets adb link the real one.  The child has already
 *	declared itself traced (PT_TRACE_ME) before exec, and this kernel
 *	stops a traced exec with SIGTRAP -- so the debugger is handed control
 *	at the new image's entry point, which is what `:r' is for.
 *
 *	A stub that shadows a real function is worse than no stub: it links,
 *	it looks deliberate, and it silently disables a whole command.
 */
