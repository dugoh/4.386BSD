/*
 * Copyright (c) 1985 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * i386.c -- the machine-dependent half of dbx, for this machine.
 *
 * 4.3BSD gives dbx one of these per machine.  This is the i386's, and it is
 * modelled on tahoe.c because Tahoe is the only 32-bit machine in the set --
 * the same word size, the same flat address space, the same "everything is
 * one region" assumption.  Where it differs it differs because the HARDWARE
 * differs, and each of those places says so.
 *
 * WHAT THIS FILE IS RESPONSIBLE FOR, in dbx's own division of labour:
 *
 *	the register set	how a process's registers are stored and named
 *	printing an instruction	one instruction, as text
 *	printing memory		data in a asked-for format
 *	moving			where execution goes next (step, next, over)
 *	breakpoints		planting and removing them
 *	calling a procedure	so the user can evaluate f(x) in the inferior
 *
 * THE INSTRUCTION DECODER IS NOT HERE.  Tahoe's printop() is 190 lines of
 * operand-tables because a VAX-family opcode byte names its own operand
 * formats.  An i386 opcode byte names almost nothing: the same 0x8b is "load
 * a register from r/m", and the ModRM byte after it decides the rest.  This
 * port already answered that for adb with xdis (usr/src/lib/xdis),
 * a decoder gated against GNU objdump on 928 of this port's own instructions.
 * printop() below calls it, and there is no second opcode table to drift.
 */

#include "defs.h"

/*
 *	machine.h is GENERATED FROM THIS FILE by makedefs, and its body is
 *	what the `#ifndef public' block below becomes.  When this file is
 *	COMPILED, defs.h has already defined `public' as nothing, so that
 *	block is skipped and its contents arrive through this include --
 *	which is why reg.h's EDI/ESI/... and the Frame typedef are in scope
 *	here at all.  tahoe.c does the same, one line after defs.h.
 */
#include "machine.h"
#include "process.h"		/* process, the handle every ptrace call names */
#include "runtime.h"		/* Frame, and the frame walk this file feeds */
#include "object.h"		/* objname */
#include "main.h"		/* runfirst */
#include "eval.h"		/* Stack, sp -- loophole() moves the eval stack */

#ifndef public
typedef unsigned int Address;
typedef unsigned char Byte;
typedef unsigned int Word;

/*
 *	NREG and the three registers machine-independent dbx names.
 *
 *	This machine's register block is `pcb_reg[10]', in PUSHA order -- edi
 *	first, eax last -- because that is the order the hardware pushes them
 *	(machine/reg.h).  It is NOT a sixteenth-register set with a program
 *	counter bolted on the end, the way the VAX's is: the saved EIP and
 *	EFLAGS are two of the ten words.
 *
 *	So FRP, STKP and PROGCTR are INDICES INTO THAT ARRAY and the numbers
 *	come from reg.h, not from the VAX's order.  Getting them from the
 *	right header is what keeps this file and the kernel agreeing.
 */
#include <machine/reg.h>		/* EDI .. ESP, and the PC and PS indices */

#define NREG	10

#define FRP	EBP		/* frame pointer: 2 */
#define STKP	ESP		/* stack pointer: 9 */
#define PROGCTR	PC		/* where execution is: 7 */

/*
 *	WHERE A PROGRAM'S TEXT BEGINS.
 *
 *	On VAX and Tahoe this is 0, and the first two bytes of a text segment
 *	are a skip-over so that a procedure entry address points at something
 *	meaningful.  THIS MACHINE HAS NO ENTRY MASK: a function's address IS
 *	its first instruction, and text begins at the user window's base.
 */
#define CODESTART	USER_VA		/* 0x40000000 */
#define FUNCOFFSET	0		/* no entry mask to skip */

#define BITSPERBYTE	8
#define BITSPERWORD	(BITSPERBYTE * sizeof(Word))

/*
 *	regloc -- where a register lives, as an OFFSET INTO THE U AREA.
 *
 *	This is the one place the VAX's formula cannot be adapted and must be
 *	replaced.  Upstream computes ctob(UPAGES) + 4*reg, because on a VAX the
 *	registers sit at known places in a sixteen-page u area.  Here they are
 *	one dense array, `u.u_pcb.pcb_reg[]', so the offset is the array's
 *	offset within the struct.
 *
 *	COMPUTED FROM THE STRUCT, not written as a constant.  adb does the
 *	same thing and says why: an offset derived from the thing it describes
 *	cannot drift from it when the struct changes.  ptrace(PT_READ_U) takes
 *	exactly this offset (sys_process.c bounds it by sizeof(u) and indexes
 *	(struct user *)&u), so the value has to be right rather than merely
 *	plausible.
 */
#define regloc(reg) \
	((char *)&(((struct user *)0)->u_pcb.pcb_reg[reg]) - (char *)0)

/*
 *	nargspassed -- how many bytes of arguments the caller pushed.
 *
 *	On the VAX this is read out of the entry mask: argn(-1, frame) is the
 *	word at fp-4 whose low half is 4 + 4*nargs.  THIS MACHINE RECORDS NO
 *	COUNT, so there is nothing to read and the macro says zero.
 *
 *	That is not a placeholder.  printparams() uses the value only to bound
 *	how many arguments to print BEYOND the formal parameter list; with
 *	zero it prints the formals from the symbol table, which is right for
 *	every non-varargs procedure.  f77_abort.c reached the same conclusion
 *	about nargs() on this machine, for the same reason: cdecl passes
 *	values, never a count.
 */
#define	nargspassed(frame)	(0)

/*
 *	SYSBASE and physaddr are the VAX's system-space split.  This machine
 *	has no separate kernel address space visible to a core file, so they
 *	are kept as identities for the code that mentions them and nothing
 *	here depends on them.
 */
#define	SYSBASE		0x00000000
#define	physaddr(a)	(a)

#include "source.h"
#include "symbols.h"
#include <sys/param.h>
#include <sys/dir.h>
/*
 *	vmmac.h for btop() and ptob(), which coredump.c uses to turn a page
 *	count into a byte address.  They are MACROS there, so without this
 *	include they compile as calls to functions nobody defines and the link
 *	fails on _btop and _ptob -- which is how this line came to be written.
 */
#include <sys/vmmac.h>
#include <machine/psl.h>
#include <sys/user.h>
#undef DELETE /* XXX */
#include <machine/vmparam.h>

Address pc;
Address prtaddr;

#endif

/*
 *	The registers, in the machine's own numbering.
 *
 *	dbx's machine-independent half uses rloc[] to turn a dbx register
 *	number into the number readreg/writereg should ask for.  Here they are
 *	the same numbers, because both are pcb_reg indices.
 */
public int rloc[] =
    { EDI, ESI, EBP, EBX, EDX, ECX, EAX, PC, PS, ESP };

/*
 *	The window one x86 instruction may occupy.  The architecture's own
 *	limit is 15 bytes; 16 is the round number.
 */
#define	MAXINS	16

extern	int	xdecode();	/* xdis: length and text, one instruction */

private Address printop();

/*
 *	xreadins -- read one instruction's worth of bytes at `addr'.
 *
 *	iread() RETURNS NOTHING.  It is declared void in process.c and has no
 *	return statement, so `if (iread(...) != 1) break;' -- the obvious
 *	thing to write -- compares an undefined value against 1 and takes the
 *	break every time.  The first version of this function did exactly that,
 *	so every instruction printed as `<no memory>' including ones plainly
 *	there.  Measured: dbx stopped at a breakpoint and could not print the
 *	instruction it had stopped on.
 *
 *	What iread() DOES do on failure is call read_err() through onsyserr(),
 *	and that calls error(), which longjmps out with a message.  So a
 *	genuinely unreadable address is still reported -- by iread, not by a
 *	return value here.
 *
 *	The caller is given MAXINS bytes whether or not that many belong to
 *	this instruction: xdis decides the length, and a byte past the end of
 *	the text segment is the debugger's problem to report, not this
 *	function's to guess at early.
 */
private
xreadins(addr, code)
	Address addr;
	Byte code[];
{
	register int i;

	for (i = 0; i < MAXINS; i++)
		iread((char *)&code[i], addr + i, 1);
}

/*
 *	Decode and print the instructions within the given address range.
 */
public printinst(lowaddr, highaddr)
	Address lowaddr, highaddr;
{
	register Address addr;

	for (addr = lowaddr; addr <= highaddr; )
		addr = printop(addr);
	prtaddr = addr;
}

/*
 * Another approach:  print n instructions starting at the given address.
 */
public printninst(count, addr)
	int count;
	Address addr;
{
	register Integer i;
	register Address newaddr;

	if (count <= 0)
		error("non-positive repetition count");
	for (newaddr = addr, i = 0; i < count; i++)
		newaddr = printop(newaddr);
	prtaddr = newaddr;
}

/*
 *	Print one instruction at `addr', and return the address after it.
 *
 *	xdecode returns both the text and the length, which is the whole reason
 *	it exists: on this machine the length is not knowable from the first
 *	byte.
 */
private Address
printop(addr)
	Address addr;
{
	Byte code[MAXINS];
	char text[256];
	register int len;

	xreadins(addr, code);
	len = xdecode(code, text);
	if (len <= 0 or len > MAXINS) {
		/*
		 *	xdis decodes the port's corpus, not the architecture.
		 *	Anything outside it comes back as .byte with its length,
		 *	and a byte that cannot be decoded at all still has to
		 *	advance by one or the caller loops for ever.
		 */
		printf("%08x: %-8s %04x\n", addr, ".byte", code[0]);
		return (addr + 1);
	}
	printf("%08x: %s\n", addr, text);
	return (addr + len);
}

/*
 *	The data formats dbx accepts after an address.
 */
typedef struct {
	String name;
	String printfstring;
	int length;
} Format;

private Format fmt[] = {
	{ "d", " %d", sizeof(short) },
	{ "D", " %ld", sizeof(long) },
	{ "o", " %o", sizeof(short) },
	{ "O", " %lo", sizeof(long) },
	{ "x", " %04x", sizeof(short) },
	{ "X", " %08x", sizeof(long) },
	{ "b", " \\%o", sizeof(char) },
	{ "c", " '%c'", sizeof(char) },
	{ "s", "%c", sizeof(char) },
	{ "f", " %f", sizeof(float) },
	{ "g", " %g", sizeof(double) },
	{ nil, nil, 0 }
};

private Format *
findformat(s)
	String s;
{
	register Format *f;

	for (f = &fmt[0]; f->name != nil && !streq(f->name, s); f++)
		;
	if (f->name == nil)
		error("bad print format \"%s\"", s);
	return (f);
}

public Address printdata(lowaddr, highaddr, format)
	Address lowaddr;
	Address highaddr;
	String format;
{
	register int n;
	register Address addr;
	register Format *f;
	int value;

	if (lowaddr > highaddr)
		error("first address larger than second");
	f = findformat(format);
	n = 0;
	value = 0;
	for (addr = lowaddr; addr <= highaddr; addr += f->length) {
		if (n == 0)
			printf("%08x: ", addr);
		dread((char *)&value, addr, f->length);
		printf(f->printfstring, value);
		++n;
		if (n >= (16 div f->length)) {
			putchar('\n');
			n = 0;
		}
	}
	if (n != 0)
		putchar('\n');
	prtaddr = addr;
	return (addr);
}

/*
 * The other approach is to print n items starting with a given address.
 */
public printndata(count, startaddr, format)
	int count;
	Address startaddr;
	String format;
{
	register int i, n;
	register Address addr;
	register Format *f;
	register Boolean isstring;
	char c;
	union {
		char	charv;
		short	shortv;
		int	intv;
		float	floatv;
		double	doublev;
	} value;

	if (count <= 0)
		error("non-positive repetition count");
	f = findformat(format);
	isstring = (Boolean) streq(f->name, "s");
	n = 0;
	addr = startaddr;
	value.intv = 0;
	for (i = 0; i < count; i++) {
		if (n == 0)
			printf("%08x: ", addr);
		if (isstring) {
			putchar('"');
			dread(&c, addr, sizeof(char));
			while (c != '\0') {
				printchar(c);
				++addr;
				dread(&c, addr, sizeof(char));
			}
			putchar('"');
			putchar('\n');
			n = 0;
			addr += sizeof(String);
			continue;
		}
		dread((char *)&value, addr, f->length);
		printf(f->printfstring, value);
		++n;
		if (n >= (16 div f->length)) {
			putchar('\n');
			n = 0;
		}
		addr += f->length;
	}
	if (n != 0)
		putchar('\n');
	prtaddr = addr;
}

/*
 * Print out a value according to the given format.
 */
public printvalue(v, format)
	long v;
	String format;
{
	Format *f;
	char *p, *q;

	f = findformat(format);
	if (streq(f->name, "s")) {
		putchar('"');
		for (p = (char *) &v, q = p + sizeof(v); p < q; ++p)
			printchar(*p);
		putchar('"');
	} else
		printf(f->printfstring, v);
	putchar('\n');
}

/*
 * Print out an execution time error.
 * Assumes the source position of the error has been calculated.
 *
 * Have to check if the -r option was specified; if so then
 * the object file information hasn't been read in yet.
 */
public printerror()
{
	extern Integer sys_nsig;
	extern String sys_siglist[];
	integer err;

	if (isfinished(process)) {
		err = exitcode(process);
		if (err) {
			printf("\"%s\" terminated abnormally (exit code %d)\n",
			    objname, err);
			erecover();
		} else
			printf("\"%s\" terminated normally\n", objname);
	}
	if (runfirst) {
		fprintf(stderr, "Entering debugger ...\n");
		init();
	}
	err = errnum(process);
	putchar('\n');
	printsig(err);
	putchar(' ');
	printloc();
	putchar('\n');
	if (curline > 0)
		printlines(curline, curline);
	else
		printinst(pc, pc);
	erecover();
}

/*
 *	The signal names.
 *
 *	dbx prints the signal and, where the numbering means something, the
 *	sub-code.  The VAX's ILL sub-codes and FPE sub-codes are ITS numbering;
 *	this machine's are the x87 status bits and the trap codes in
 *	machine/trap.h.  Rather than carry the VAX's names over -- which would
 *	print "reserved operand fault" for an i386 #UD -- the names are the
 *	ones <sys/signal.h> gives, and no sub-code decode is attempted.  A
 *	debugger that names a fault wrongly is worse than one that does not
 *	name it.
 */
public printsig(signo)
	integer signo;
{
	if (signo < 0 or signo > sys_nsig)
		printf("[signal %d]", signo);
	else
		printf("%s", sys_siglist[signo]);
}

/*
 * Note the termination of the program.  We do this so as to avoid
 * having the process exit, which would make the values of variables
 * inaccessible.  We do want to flush all output buffers here,
 * otherwise it'll never get done.
 */
public endprogram()
{
	Integer code;

	stepto(nextaddr(pc, true));
	printnews();
	/*
	 *	THE EXIT CODE IS IN %eax WHEN THE PROGRAM ENDS.
	 *
	 *	The step above stops at the last address with main() returned
	 *	and its value not yet handed to exit(), so %eax holds it --
	 *	which is this machine's form of the release's argn(1, nil), the
	 *	top of the stack on a VAX.
	 *
	 *	READ HERE, NOT AFTER RESUMING, and that is the release's own
	 *	design: endprogram() exists so the process stays STOPPED at its
	 *	last instruction, where its variables can still be read.  Letting
	 *	it exit to learn the status from wait() would give up the thing
	 *	this routine is for.
	 *
	 *	Measured against the program's own status: `sh' reports rc=7 and
	 *	rc=42 for the two test binaries, and dbx now prints 7 and 42.
	 *
	 *	The earlier version asked wait() instead and printed 193 for
	 *	both -- a number derived from nothing the program did.
	 */
	code = reg(EAX);
	if (code != 0)
		printf("\nexecution completed (exit code %d)\n", code);
	else
		printf("\nexecution completed\n");
	getsrcpos();
	erecover();
}

/*
 * Single step the machine a source line (or instruction if "inst_tracing"
 * is true).  If "isnext" is true, skip over procedure calls.
 */
public dostep(isnext)
	Boolean isnext;
{
	register Address addr;
	register Lineno line;
	String filename;
	Address startaddr;

	startaddr = pc;
	addr = nextaddr(pc, isnext);
	if (!inst_tracing && nlhdr.nlines != 0) {
		line = linelookup(addr);
		for (; line == 0; line = linelookup(addr))
			addr = nextaddr(addr, isnext);
		curline = line;
	} else
		curline = 0;
	stepto(addr);
	filename = srcfilename(addr);
	setsource(filename);
}

private Address findnextaddr();

/*
 * Compute the next address that will be executed from the given one.
 * If "isnext" is true then consider a procedure call as straight line code.
 */
public Address nextaddr(startaddr, isnext)
	Address startaddr;
	boolean isnext;
{
	Address addr;

	addr = usignal(process);
	if (addr == 0 or addr == 1)
		addr = findnextaddr(startaddr, isnext);
	return (addr);
}

/*
 * Determine if it's ok to skip function f entered by instruction ins.
 * If so, we're going to compute the return address and step to it.
 */
private boolean
skipfunc(ins, f)
	Byte ins;
	Symbol f;
{

	return ((boolean) (!inst_tracing && nlhdr.nlines != 0 &&
		nosource(curfunc) && canskip(curfunc)));
}

/*
 *	i386 prefix bytes, which may precede the opcode and change its width
 *	or its meaning but never its identity.
 */
private boolean
isprefix(b)
	int b;
{
	switch (b) {
	case 0x66:			/* operand size */
	case 0x67:			/* address size */
	case 0xf0:			/* lock */
	case 0xf2: case 0xf3:		/* rep / repe */
	case 0x26: case 0x2e: case 0x36: case 0x3e:	/* segment */
	case 0x64: case 0x65:
		return (true);
	}
	return (false);
}

/*
 *	Where the opcode byte is, after any prefixes.
 */
private int
opcodeat(code, len)
	Byte code[];
	int len;
{
	register int i;

	for (i = 0; i < len && isprefix(code[i]); i++)
		;
	return (i);
}

/*
 *	The next address to execute, from the instruction at `startaddr'.
 *
 *	Tahoe walks its operand table to find the length and to spot a branch.
 *	Here xdis gives the length, and the decision is made from the opcode
 *	byte and, for the FF group, the ModRM byte beside it:
 *
 *	  E8            call rel32            -- into it, or over it
 *	  FF /2         call r/m              -- the same
 *	  9A            call far              -- not emitted here; treat alike
 *	  C3 C2 CB CA   ret                   -- the return address is the
 *	                                         next address, full stop
 *	  E9 EB FF/4    jmp                   -- step and take whatever follows
 *	  7x 0F8x       jcc                   -- conditional: step
 *
 *	Everything else is sequential, which is the overwhelmingly common case
 *	and needs no stepping at all.
 */
private Address
findnextaddr(startaddr, isnext)
	Address startaddr;
	Boolean isnext;
{
	register Address addr;
	Byte code[MAXINS];
	char text[256];
	register int len, i;
	int op, second;
	Boolean iscall, isret, isbranch;

	addr = startaddr;
	xreadins(addr, code);
	len = xdecode(code, text);
	if (len <= 0 or len > MAXINS)
		len = 1;

	i = opcodeat(code, len);
	op = code[i];
	second = (i + 1 < len) ? code[i + 1] : 0;

	iscall = isret = isbranch = false;
	if (op == 0xe8 or op == 0x9a) {
		iscall = true;
	} else if (op == 0xff) {
		/* FF /2 is call r/m, FF /4 is jmp r/m. */
		switch ((second >> 3) & 7) {
		case 2:	iscall = true; break;
		case 4:	isbranch = true; break;
		}
	} else if (op == 0xc3 or op == 0xc2 or op == 0xcb or op == 0xca) {
		isret = true;
	} else if (op == 0xe9 or op == 0xeb) {
		isbranch = true;
	} else if (op >= 0x70 and op <= 0x7f) {
		isbranch = true;
	} else if (op == 0x0f and second >= 0x80 and second <= 0x8f) {
		isbranch = true;
	}

	if (iscall) {
		/*
		 *	Enter the procedure, or step over it.  The VAX asks the
		 *	hardware by single-stepping; so does this, and the
		 *	reason is the same: after `step' the PC is inside the
		 *	callee, which is what "into" means, and stepping once
		 *	more from a return lands where the call would have
		 *	gone.
		 */
		stepto(addr);
		pstep(process, DEFSIG);
		addr = reg(PROGCTR);
		pc = addr;
		setcurfunc(whatblock(pc));
		if (not isbperr()) {
			printstatus();
			/* NOTREACHED */
		}
		bpact();
		if (isnext or skipfunc(op, curfunc)) {
			addr = return_addr();
			stepto(addr);
			bpact();
		} else
			callnews(/* iscall = */ true);
		return (addr);
	}

	if (isret) {
		stepto(addr);
		callnews(/* iscall = */ false);
		pstep(process, DEFSIG);
		addr = reg(PROGCTR);
		pc = addr;
		if (not isbperr())
			printstatus();
		bpact();
		return (addr);
	}

	if (isbranch) {
		stepto(addr);
		pstep(process, DEFSIG);
		addr = reg(PROGCTR);
		pc = addr;
		if (not isbperr())
			printstatus();
		return (addr);
	}

	return (addr + len);
}

/*
 *	The register block.
 *
 *	On VAX and Tahoe getpcb() seeks to a pcb address in the core and r0-r12
 *	come out of it.  This machine keeps the same nine words plus EIP and
 *	EFLAGS in `pcb_reg[]', and a core carries `struct user' whole, so the
 *	registers are already in the core at regloc()'s offsets.  copyregs()
 *	does the work of lifting them out; getpcb() has nothing to seek to and
 *	says so.
 */
public getpcb()
{
	/*
	 *	No pcb address to seek to.  The registers are read from the u
	 *	area by readreg(), which uses regloc() -- see process.c.  This
	 *	function exists because coredump.c calls it on every machine.
	 */
}

public copyregs(savreg, reg)
	Word savreg[], reg[];
{
	reg[EDI] = savreg[EDI];
	reg[ESI] = savreg[ESI];
	reg[EBP] = savreg[EBP];
	reg[EBX] = savreg[EBX];
	reg[EDX] = savreg[EDX];
	reg[ECX] = savreg[ECX];
	reg[EAX] = savreg[EAX];
	reg[PC]  = savreg[PC];
	reg[PS]  = savreg[PS];
	reg[ESP] = savreg[ESP];
}

/*
 *	Map a virtual address to a physical address.
 *
 *	The VAX walks its system page map here because a core file holds
 *	physical pages and a kernel address has to be translated to find one.
 *	This machine has one user window mapped onto a contiguous run of
 *	physical pages, so a user address needs no translation at all -- and
 *	the kernel is not in a core file, so there is nothing else to map.
 */
public Address vmap(addr)
	Address addr;
{
	return (addr);
}

/*
 * Extract a bit field from an integer.
 */
public integer extractField(s)
	Symbol s;
{
	integer nbytes, nbits, n, r, off, len;

	off = s->symvalue.field.offset;
	len = s->symvalue.field.length;
	nbytes = size(s);
	n = 0;
	if (nbytes > sizeof(n)) {
		printf("[bad size in extractField -- word assumed]\n");
		nbytes = sizeof(n);
	}
	popn(nbytes, ((char *) &n) + (sizeof(Word) - nbytes));
	nbits = nbytes * BITSPERBYTE;
	r = n >> (nbits - ((off mod nbits) + len));
	r &= ((1 << len) - 1);
	return r;
}

/*
 * Change the length of a value in memory according to a given difference
 * in the lengths of its new and old types.
 */
public loophole(oldlen, newlen)
	integer oldlen, newlen;
{
	integer i, n;
	Stack *oldsp;

	n = newlen - oldlen;
	oldsp = sp - oldlen;
	if (n > 0) {
		for (i = oldlen - 1; i >= 0; i--) {
			oldsp[n + i] = oldsp[i];
		}
		for (i = 0; i < n; i++) {
			oldsp[i] = '\0';
		}
	} else {
		for (i = 0; i < newlen; i++) {
			oldsp[i] = oldsp[i - n];
		}
	}
	sp += n;
}

/*
 *	BREAKPOINTS.
 *
 *	This machine's breakpoint instruction is the one-byte `int $3'
 *	(0xcc).  It is a single byte, so planting one is a byte write and
 *	removing it is a byte write -- no code copying and no address
 *	adjustment.  That is simpler than the VAX's, where the breakpoint
 *	instruction is longer than a byte and the saved word has to be a word.
 */
#define	BP_OP	0xcc		/* int $3 */

/*
 *	A Savelist is a POINTER, as in the release's tahoe.c: `new(Savelist)'
 *	expands to `((Savelist) malloc(...))', so the typedef has to be the
 *	pointer type or the cast is from pointer to struct.
 */
typedef struct Savelist *Savelist;

struct Savelist {
	Address location;
	Byte save;
	Byte refcount;
	Savelist link;
};

private Savelist savelist;

/*
 * Set a breakpoint at the given address.  Only save the byte there
 * if it's not already a breakpoint.
 */
public setbp(addr)
	Address addr;
{
	Byte w, save;
	register Savelist newsave, s;

	for (s = savelist; s != nil; s = s->link)
		if (s->location == addr) {
			s->refcount++;
			return;
		}
	iread((char *)&save, addr, sizeof(save));
	newsave = new(Savelist);
	newsave->location = addr;
	newsave->save = save;
	newsave->refcount = 1;
	newsave->link = savelist;
	savelist = newsave;
	w = BP_OP;
	iwrite((char *)&w, addr, sizeof(w));
}

/*
 *	isbpinstalled -- is one of OUR breakpoint instructions at this address?
 *
 *	The difference between this and atbreakpoint() is the difference
 *	between "the user asked for a breakpoint here" and "there is an `int
 *	$3' in the text here".  They are not the same: dbx plants temporary
 *	breakpoints of its own when it runs to an address (xto() calls setbp()
 *	directly, without touching bplist), and those are in savelist but not
 *	in the user's list.
 *
 *	That mattered.  When the process stopped at a temporary breakpoint,
 *	getinfo()'s guard asked atbreakpoint() -- which said no -- and so left
 *	the pc one byte past the `int $3'.  The next resume started in the
 *	middle of the instruction the breakpoint had replaced:
 *
 *	    [1] stop at 14
 *	    [1] stopped in main at line 14
 *	    !! next 0x200006e len 7 'movl $0x63, -0x10(%ebp)'
 *	    Segmentation fault in main at 0x2000077
 *
 *	0x2000075 + 2: the pc was left at the byte after the trap and the
 *	bytes there are the immediate of a `pushl'.
 */
public boolean isbpinstalled(addr)
	Address addr;
{
	register Savelist s;

	for (s = savelist; s != nil; s = s->link)
		if (s->location == addr)
			return(true);
	return(false);
}

/*
 * Unset a breakpoint; unfortunately we have to search the SAVELIST
 * to find the saved value.  The assumption is that the SAVELIST will
 * usually be quite small.
 */
public unsetbp(addr)
	Address addr;
{
	register Savelist s, prev;

	prev = nil;
	for (s = savelist; s != nil; s = s->link) {
		if (s->location == addr) {
			iwrite((char *)&s->save, addr, sizeof(s->save));
			s->refcount--;
			if (s->refcount == 0) {
				if (prev == nil)
					savelist = s->link;
				else
					prev->link = s->link;
				dispose(s);
			}
			return;
		}
		prev = s;
	}
	panic("unsetbp: couldn't find address %d", addr);
}

/*
 *	Enter a procedure, so that dbx can evaluate f(x) inside the inferior.
 *
 *	THE VAX AND TAHOE WRITE A CALL INSTRUCTION at a scratch address (2) and
 *	execute it.  THIS MACHINE CANNOT DO THAT THE SAME WAY, because address
 *	2 is not mapped: text begins at CODESTART, the user window's base, and
 *	anything below it faults.  Writing at CODESTART would trample the
 *	program's own first instruction.
 *
 *	So the call FRAME is fabricated instead.  pushargs() has already put the
 *	arguments on the stack and lowered SP; pushing the return address the
 *	callee will find at 4(%ebp) is the only thing a `call' does that is
 *	still missing.  Then EIP is set to the function's first instruction and
 *	the machine steps.  The callee's prologue pushes the old EBP and sets
 *	EBP=ESP, so 4(%ebp) is the return address and return_addr() reads it
 *	correctly -- which is exactly what the event `$pc == $retaddr' waits
 *	for.
 *
 *	That is the same semantics as writing a call, without needing a byte of
 *	text to write it into.
 */
public beginproc(p, argc)
	Symbol p;
	Integer argc;
{
	Address retaddr;

	/*
	 *	The return address is a word that cannot be a real one: an
	 *	address inside the u area, which the program cannot execute.
	 *	The callee returns there, the machine stops, and dbx sees it.
	 */
	retaddr = (Address)regloc(PC);

	stepto(codeloc(p));
	setreg(STKP, reg(STKP) - sizeof(retaddr));
	dwrite((char *)&retaddr, reg(STKP), sizeof(retaddr));
	setreg(PROGCTR, codeloc(p));
	pstep(process, DEFSIG);
	pc = reg(PROGCTR);
	if (not isbperr())
		printstatus();
}

/*
 *	Special variables for debugging the kernel.  This machine keeps no
 *	kernel in a core file and has no system page map, so these are zero
 *	for ever and getpcb() says as much.
 */
public integer masterpcbb; public integer slr;
public struct pte *sbr;
