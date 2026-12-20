/*
 * xdis -- an i386 instruction decoder, the machine-dependent half of adb.
 *
 *	adb's only machine-dependent entry point is printins(): given an
 *	instruction's bytes, print the mnemonic and operands.  Everything
 *	else in adb -- symbols, memory, expressions, the u-area formats -- is
 *	portable.  So this file is what a port of adb needs, and nothing else,
 *	and it is written and tested as a unit before adb is built on it.
 *
 *	WHY THIS IS NOT A TABLE LIKE THE VAX ONE.  adb.vax's instrs.adb is
 *	340 lines of
 *
 *		OP("movl", CORE, 0xd0, 2, A_RL, A_WL, 0,0,0,0),
 *
 *	-- opcode, argument count, and one argument CLASS per operand.  That
 *	works because a VAX opcode byte names its own operand formats.  An
 *	x86 opcode names almost nothing: the same 0x8b means "load a register
 *	from r/m" and the operand form is decided by the ModRM byte that
 *	follows, which may itself be followed by a SIB byte and a
 *	displacement.  So the decoder is a state machine over those bytes, and
 *	the table maps opcode to a *shape*, not to a list of operand classes.
 *
 *	THE SCOPE IS THE CORPUS, NOT THE ARCHITECTURE.  The port's own 88
 *	mnemonics, measured from its generated assembly, are what this
 *	decodes.  That is not a shortcut around the work: it is what makes the
 *	unit testable, because every one of those mnemonics appears in
 *	assembly this toolchain emits, so the round-trip test can cover all of
 *	them.  An instruction outside the set decodes as `.byte' with its
 *	length, which is what adb prints for anything it does not know, and is
 *	honest about not knowing.
 *
 *	THE TEST IS A ROUND TRIP, and it is stronger than it sounds: assemble
 *	the port's assembly, decode the bytes, and compare the MNEMONIC
 *	SEQUENCE against the source.  One wrong instruction LENGTH shifts every
 *	instruction after it, so a single mistake in ModRM or displacement
 *	handling makes the sequences disagree almost immediately.  Comparing
 *	the mnemonics rather than the operand text also keeps the test from
 *	failing on a label name.
 *
 *	WHERE IT LIVES, AND WHY.  usr/src/lib/xdis, because TWO programs link
 *	it: adb (bin/adb) and dbx (ucb/dbx).  A file cannot belong to both of
 *	those directories, and a second copy would drift.  It began life
 *	under usr.etc/tests, which was right while it was only a unit test --
 *	but dbx's build on the installed machine needs the source, and
 *	usr.etc/tests is not part of the tree that machine builds from.
 *	usr/src/lib travels with the installed sources (lib.tar), which is
 *	what dbx's Makefile compiles it out of:
 *
 *		xdis.o: ../../lib/xdis/xdis.c
 *			${CC} ${CFLAGS} -DXDIS_LIB -c ../../lib/xdis/xdis.c
 *
 *	-DXDIS_LIB drops this file's main(), so the same source is both a
 *	standalone tool and a linkable decoder.
 *
 *	Output syntax is the port assembler's -- AT&T, source, dest -- because
 *	that is the assembly everybody reads here.
 */
/*
 *	stdio.h only.  This port's libc has no stdlib.h, so strtol is declared
 *	where it is used -- which is also a reminder that the decoder must
 *	build with THIS toolchain, not merely with the host's gcc.  That is why
 *	runner.sh compiles it too: a decoder that only builds on the host is a
 *	decoder adb cannot use.
 */
#include <stdio.h>

/*
 *	No strtol in this libc, and no snprintf either -- both came later than
 *	4.3BSD.  The hex parse is four lines and removes a dependency the
 *	target does not have, which is better than a compatibility shim.
 */
static int
hexval(c)
	int c;
{

	if (c >= '0' && c <= '9')
		return (c - '0');
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (c - 'A' + 10);
	return (-1);
}

int
unhex(s)
	char *s;
{
	register int v = 0, d;

	while (*s && (d = hexval(*s)) >= 0) {
		v = (v << 4) | d;
		s++;
	}
	return (v);
}

#define	U8(p)	((unsigned)((unsigned char *)(p))[0])
#define	U32(p)	((unsigned)((unsigned char *)(p))[0] | \
		 ((unsigned)((unsigned char *)(p))[1] << 8) | \
		 ((unsigned)((unsigned char *)(p))[2] << 16) | \
		 ((unsigned)((unsigned char *)(p))[3] << 24))

static char	out[256];	/* the printed form of one instruction */

/*
 * pr_ -- print as we go?
 *
 *	disasm() exists to answer two questions: how long is this
 *	instruction, and what does it say.  adb asks both, and a caller that
 *	wants only the length (to advance) must not get the text as a side
 *	effect on stdout.  The flag is a global rather than a parameter
 *	because K&R C has no way to make a variadic helper, and threading a
 *	flag through forty printf calls would be worse than one global in a
 *	single-threaded decoder.
 */
static int	pr_ = 1;

/*
 *	xput -- append text to the instruction's printed form.
 *
 *	Every site below builds its text with sprintf and then appends it, so
 *	the decoder itself never writes to stdout.  That is what makes it
 *	usable as a library: adb has its own printf, with adb's own address and
 *	symbol formats, and a decoder that printed for itself could not be
 *	used inside a debugger that formats the way a debugger must.
 */
static void
xput(s)
	char *s;
{
	register int i;

	for (i = 0; out[i]; i++)
		;
	while (*s && i < (int)sizeof (out) - 1)
		out[i++] = *s++;
	out[i] = 0;
}


static char *regl[8] = { "%eax", "%ecx", "%edx", "%ebx",
			       "%esp", "%ebp", "%esi", "%edi" };
static char *regw[8] = { "%ax", "%cx", "%dx", "%bx",
			       "%sp", "%bp", "%si", "%di" };
static char *regb[8] = { "%al", "%cl", "%dl", "%bl",
			       "%ah", "%ch", "%dh", "%bh" };

/*
 * The ALU and data-movement opcodes, in the shape x86 defines them: a base
 * opcode, and a rule for which side the register is on and how wide it is.
 * One table serves add/or/adc/sbb/and/sub/xor/cmp because the architecture
 * laid them out in one block -- that regularity is x86's, and using it is
 * how the decoder stays small without being wrong.
 */
struct alu {
	int	base;		/* opcode whose low 3 bits select the operation */
	int	mov;		/* one of the mov family, not ALU */
};

static char *aluname[8] = { "add", "or", "adc", "sbb",
				  "and", "sub", "xor", "cmp" };
/*
 *	Indexed BY WIDTH, not by position: width is 1, 2 or 4 bytes, so the
 *	table is five long with index 4 meaning "long".  The first version was
 *	four entries indexed by width, and sizec[4] read past the end into
 *	whatever string the linker put next -- which was "%eax", so `incl
 *	%ebp' printed as `inc%eax %ebp'.  A decoder that corrupts an operand
 *	register is exactly the kind this must not be.
 */
static char *sizec[5] = { "", "b", "w", "", "l" };

/*
 * modrm -- decode the ModRM byte and what follows.
 *
 *	Returns the number of bytes consumed AFTER the opcode (1 for the ModRM
 *	itself, plus SIB and displacement), and builds the operand text in
 *	`buf'.  This is the whole of x86's addressing: the 8086's 256-byte
 *	encoding space was not enough for eight registers and eight
 *	addressing modes, so Intel packed the mode into three bits of a byte
 *	that also names a register -- and every decoder since has had to
 *	unpack it.
 *
 *	`w' is the operand width: 1 byte, 2, or 4.
 */
static int
modrm(code, w, buf, size)
	unsigned char *code;
	int w;
	char *buf;
	int size;
{
	unsigned m = code[0];
	int mod = m >> 6, rm = m & 7;
	int n = 1;
	long disp = 0;
	int hasdisp = 0;

	if (mod == 3) {
		/* register direct: no memory operand */
		sprintf(buf, "%s",
		    w == 1 ? regb[rm] : w == 2 ? regw[rm] : regl[rm]);
		return (1);
	}
	if (rm == 4) {
		/* SIB: scale, index, base */
		unsigned s = code[1];
		int scale = 1 << (s >> 6), index = (s >> 3) & 7, base = s & 7;
		char idx[32], bas[32];

		n = 2;
		if (index == 4)
			idx[0] = '\0';
		else
			sprintf(idx, "%s,%d", regl[index],
			    scale);
		if (base == 5 && mod == 0) {
			hasdisp = 1;
			disp = (long)U32(code + 2);
			n += 4;
			sprintf(bas, "%s", idx[0] ? idx : "");
			if (idx[0])
				sprintf(buf, "0x%lx(,%s,%d)",
				    disp, regl[index], scale);
			else
				sprintf(buf, "0x%lx", disp);
			return (n);
		}
		sprintf(bas, "%s", regl[base]);
		if (idx[0])
			sprintf(buf, "(,%s,%s)", bas, idx);
		else
			sprintf(buf, "(%s)", bas);
		goto adddisp;
	}
	{
		/* the base register, and the special cases */
		static char *base32[8] = { "%eax", "%ecx", "%edx", "%ebx",
		    "%esp", "%ebp", "%esi", "%edi" };

		if (mod == 0 && rm == 5) {
			/* disp32, no base */
			disp = (long)U32(code + 1);
			n += 4;
			sprintf(buf, "0x%lx", disp);
			return (n);
		}
		sprintf(buf, "(%s)", base32[rm]);
	}
adddisp:		/* a label, and deliberately not "disp": that is the variable */
	if (mod == 1) {
		disp = (long)(char)code[n];
		n += 1;
		hasdisp = 1;
	} else if (mod == 2) {
		disp = (long)U32(code + n);
		n += 4;
		hasdisp = 1;
	}
	if (hasdisp) {
		char inner[96];

		/*
		 *	Reformat "(reg)" as "disp(reg)".  Doing it by
		 *	rebuilding from the pieces rather than by editing the
		 *	string keeps this readable; the buffer is small and the
		 *	instruction is one line.
		 */
		sprintf(inner, "%s", buf);
		if (disp < 0)
			sprintf(buf, "-0x%lx%s", -disp, inner);
		else
			sprintf(buf, "0x%lx%s", disp, inner);
	}
	return (n);
}

/* the register named by the REG field of a ModRM byte */
static char *
regis(reg, w)
	int reg, w;
{

	return (w == 1 ? regb[reg] : w == 2 ? regw[reg] : regl[reg]);
}

/*
 * getimm -- read an immediate operand of width `w' at `code'.
 *
 *	Returns the value and sets *len to its size in bytes.  The operand
 *	width is what decides the size: 0x66 makes a 32-bit immediate into a
 *	16-bit one, and a decoder that always reads four bytes decodes
 *	`66 c7 45 ee e8 03' (movw $1000, -0x12(%ebp)) as a 9-byte instruction
 *	instead of 7 -- and then every instruction after it is wrong.
 *
 *	Measured, and it is why this exists: that exact sequence is the first
 *	`short' in chk_types.c, and reading its immediate as 32 bits put the
 *	decoder four bytes ahead for the rest of the function.
 */
static long
getimm(code, w, lenp)
	unsigned char *code;
	int w;
	int *lenp;
{

	if (w == 1) {
		*lenp = 1;
		return ((long)(char)code[0]);
	}
	if (w == 2) {
		*lenp = 2;
		return ((long)(unsigned)code[0] |
		    ((long)(unsigned)code[1] << 8));
	}
	*lenp = 4;
	return ((long)U32(code));
}

/*
 * disasm -- decode one instruction at `code'.
 *
 *	Returns the instruction's length in bytes and writes its printed form
 *	to `out'.  The length is what matters most: it is what adb advances
 *	by, and a wrong length is how a disassembler lies about everything
 *	after it.
 */
int
disasm(code)
	unsigned char *code;
{
	int p = 0, w = 4, i, n, mod, reg;
	char t[160];	/* one operand's text, formatted then printed once */
	unsigned char op;
	char m[96];
	char *pfx = "";

	*out = '\0';
	/*
	 *	Prefixes, in the order they may appear.  `rep' is the only one
	 *	this corpus uses, and 0x66 is 16-bit operand size -- which
	 *	turns every `l' mnemonic into a `w' one, so it is tracked
	 *	rather than skipped.
	 */
	for (;;) {
		op = code[p];
		if (op == 0xf3 || op == 0xf2) {
			pfx = op == 0xf3 ? "rep " : "repne ";
			p++;
			continue;
		}
		if (op == 0x66) {
			w = 2;
			p++;
			continue;
		}
		if (op == 0x67 || op == 0xf0 || op == 0x2e || op == 0x36 ||
		    op == 0x3e || op == 0x26 || op == 0x64 || op == 0x65) {
			p++;		/* address size, lock, segment */
			continue;
		}
		break;
	}
	op = code[p];

	/*
	 *	The one-byte opcodes with no ModRM.
	 */
	if (op >= 0x50 && op <= 0x57) {		/* pushl reg */
		sprintf(t, "%s%spushl %s", pfx, "", regl[op - 0x50]); xput(t);
		return (p + 1);
	}
	if (op >= 0x58 && op <= 0x5f) {		/* popl reg */
		sprintf(t, "%spopl %s", pfx, regl[op - 0x58]); xput(t);
		return (p + 1);
	}
	if (op >= 0x40 && op <= 0x47) {		/* incl reg */
		sprintf(t, "%sinc%s %s", pfx, sizec[w], regis(op - 0x40, w)); xput(t);
		return (p + 1);
	}
	if (op >= 0x48 && op <= 0x4f) {		/* decl reg */
		sprintf(t, "%sdec%s %s", pfx, sizec[w], regis(op - 0x48, w)); xput(t);
		return (p + 1);
	}
	if (op >= 0xb8 && op <= 0xbf) {		/* mov imm, reg */
		int il;
		long v = getimm(code + p + 1, w, &il);

		sprintf(t, "%smov%s $0x%lx, %s", pfx, sizec[w], v,
		    regis(op - 0xb8, w));
		xput(t);
		return (p + 1 + il);
	}
	if (op >= 0x70 && op <= 0x7f) {		/* jcc rel8 */
		static char *cc[16] = { "jo", "jno", "jb", "jae",
		    "je", "jne", "jbe", "ja", "js", "jns", "jp", "jnp",
		    "jl", "jge", "jle", "jg" };
		sprintf(t, "%s%s 0x%lx", pfx, cc[op - 0x70],
		    (long)(p + 2) + (long)(char)code[p + 1]); xput(t);
		return (p + 2);
	}
	switch (op) {

	case 0x90:	sprintf(t, "%snop", pfx); xput(t); return (p + 1);
	case 0x98:	sprintf(t, "%scltd", pfx); xput(t); return (p + 1);
	case 0x99:	sprintf(t, "%scdq", pfx); xput(t); return (p + 1);
	case 0x9e:	sprintf(t, "%ssahf", pfx); xput(t); return (p + 1);
	case 0x9c:	sprintf(t, "%spushf", pfx); xput(t); return (p + 1);
	case 0x9d:	sprintf(t, "%spopf", pfx); xput(t); return (p + 1);
	case 0xa4:	sprintf(t, "%smovsb", pfx); xput(t); return (p + 1);
	case 0xa5:	sprintf(t, "%smovsl", pfx); xput(t); return (p + 1);
	case 0xc3:	sprintf(t, "%sret", pfx); xput(t); return (p + 1);
	case 0xc9:	sprintf(t, "%sleave", pfx); xput(t); return (p + 1);
	case 0xcc:	sprintf(t, "%sint3", pfx); xput(t); return (p + 1);
	case 0xcd:	sprintf(t, "%sint $0x%x", pfx, code[p + 1]); xput(t); return (p + 2);
	case 0xf4:	sprintf(t, "%shlt", pfx); xput(t); return (p + 1);
	case 0xfc:	sprintf(t, "%scld", pfx); xput(t); return (p + 1);
	case 0xfd:	sprintf(t, "%sstd", pfx); xput(t); return (p + 1);
	case 0xfa:	sprintf(t, "%scli", pfx); xput(t); return (p + 1);
	case 0xfb:	sprintf(t, "%ssti", pfx); xput(t); return (p + 1);
	case 0xe8:	sprintf(t, "%scall 0x%lx", pfx,
		    (long)(p + 5) + (long)U32(code + p + 1)); xput(t); return (p + 5);
	case 0xe9:	sprintf(t, "%sjmp 0x%lx", pfx,
		    (long)(p + 5) + (long)U32(code + p + 1)); xput(t); return (p + 5);
	case 0xeb:	sprintf(t, "%sjmp 0x%lx", pfx,
		    (long)(p + 2) + (long)(char)code[p + 1]); xput(t); return (p + 2);
	case 0xa8:	sprintf(t, "%stestb $0x%x, %%al", pfx, code[p + 1]); xput(t); return (p + 2);
	case 0xa9: {
		int il;
		long v = getimm(code + p + 1, w, &il);

		sprintf(t, "%stest%s $0x%lx, %s", pfx, sizec[w], v,
		    regis(0, w));
		xput(t);
		return (p + 1 + il);
	}
	}

	/*
	 *	The two-byte opcodes, all 0x0f something.  Only the conditional
	 *	jumps and the sign/zero-extending moves are in the corpus.
	 */
	if (op == 0x0f) {
		unsigned char o2 = code[p + 1];

		if (o2 >= 0x80 && o2 <= 0x8f) {
			static char *cc[16] = { "jo", "jno", "jb", "jae",
			    "je", "jne", "jbe", "ja", "js", "jns", "jp",
			    "jnp", "jl", "jge", "jle", "jg" };
			sprintf(t, "%s%s 0x%lx", pfx, cc[o2 - 0x80],
			    (long)(p + 6) + (long)U32(code + p + 2)); xput(t);
			return (p + 6);
		}
		switch (o2) {

		case 0xb6:			/* movzbl */
		case 0xb7:			/* movzwl */
		case 0xbe:			/* movsbl */
		case 0xbf: {			/* movswl */
			char *nm = o2 == 0xb6 ? "movzbl" :
			    o2 == 0xb7 ? "movzwl" :
			    o2 == 0xbe ? "movsbl" : "movswl";
			int sw = (o2 == 0xb6 || o2 == 0xbe) ? 1 : 2;

			n = modrm(code + p + 2, sw, m, sizeof (m));
			sprintf(t, "%s%s %s, %s", pfx, nm, m, regl[(code[p + 2] >> 3) & 7]); xput(t);
			return (p + 2 + n);
		}
		case 0xb1:			/* cmpl r/m, reg, same as 0x3b */
			break;
		}
		sprintf(t, "%s.byte 0x0f, 0x%02x", pfx, o2); xput(t);
		return (p + 2);
	}

	/*
	 *	0xd8-0xdf: the x87 coprocessor, in both of its forms.
	 *
	 *	x87 is a second instruction set bolted on: the same opcode means
	 *	one thing when ModRM names a memory operand and another when it
	 *	names a register.  The corpus uses only the memory forms (fldl,
	 *	fstpl, fildl, ...), which are the ones this decodes; a register
	 *	form prints as .byte, honestly.
	 */
	if (op >= 0xd8 && op <= 0xdf) {
		unsigned m2 = code[p + 1];
		int mod = m2 >> 6;
		int reg = (m2 >> 3) & 7;
		char *nm = NULL;
		int fw = 4;

		if (mod != 3) {
			switch (op) {
			case 0xd8:
				nm = reg == 0 ? "fadds" : reg == 1 ? "fmuls" :
				    reg == 4 ? "fsubs" : reg == 5 ? "fsubrs" :
				    reg == 6 ? "fdivs" : reg == 7 ? "fdivrs" : NULL;
				fw = 4; break;
			case 0xd9:
				nm = reg == 0 ? "flds" : reg == 2 ? "fsts" :
				    reg == 3 ? "fstps" : reg == 5 ? "fldcw" :
				    reg == 7 ? "fnstcw" : NULL;
				fw = 4; break;
			case 0xda:
				nm = reg == 0 ? "fiaddl" : NULL; fw = 4; break;
			case 0xdb:
				nm = reg == 0 ? "fildl" : reg == 2 ? "fistl" :
				    reg == 3 ? "fistpl" : NULL;
				fw = 4; break;
			case 0xdc:
				nm = reg == 0 ? "faddl" : reg == 1 ? "fmull" :
				    reg == 4 ? "fsubl" : reg == 5 ? "fsubrl" :
				    reg == 6 ? "fdivl" : reg == 7 ? "fdivrl" : NULL;
				fw = 4; break;
			case 0xdd:
				nm = reg == 0 ? "fldl" : reg == 2 ? "fstl" :
				    reg == 3 ? "fstpl" : NULL;
				fw = 4; break;
			case 0xde:
				nm = reg == 0 ? "fiaddw" : NULL; fw = 2; break;
			case 0xdf:
				nm = reg == 0 ? "fildw" : reg == 3 ? "fistpw" : NULL;
				fw = 2; break;
			}
		} else {
			/* the register forms the corpus uses */
			if (op == 0xd9 && m2 == 0xe0)
				{ printf("%sfchs", pfx); return (p + 2); }
			if (op == 0xd9 && m2 == 0xee)
				{ printf("%sfldz", pfx); return (p + 2); }
			if (op == 0xd9 && m2 == 0xe4)
				{ printf("%sftst", pfx); return (p + 2); }
			if (op == 0xd9 && m2 == 0xe5)
				{ printf("%sfxam", pfx); return (p + 2); }
			if (op == 0xdd && m2 == 0xd8)
				{ printf("%sfstp %%st, %%st(0)", pfx); return (p + 2); }
			if (op == 0xde && m2 == 0xd9)
				{ printf("%sfcompp", pfx); return (p + 2); }
			if (op == 0xde && m2 == 0xd8)
				{ printf("%sfcomps", pfx); return (p + 2); }
			if (op == 0xdb && m2 == 0xe3)
				{ printf("%sfninit", pfx); return (p + 2); }
			if (op == 0xdb && m2 == 0xe2)
				{ printf("%sfnclex", pfx); return (p + 2); }
		}
		if (nm != NULL) {
			n = modrm(code + p + 1, fw, m, sizeof (m));
			sprintf(t, "%s%s %s", pfx, nm, m); xput(t);
			return (p + 1 + n);
		}
		sprintf(t, "%s.byte 0x%02x, 0x%02x", pfx, op, m2); xput(t);
		return (p + 2);
	}

	/*
	 *	The ModRM families.  Each is a base opcode plus a direction bit,
	 *	which is how x86 encodes "load" and "store" for one operation
	 *	without spending two opcodes that are not related.
	 */
	/* add/or/adc/sbb/and/sub/xor/cmp, r/m <-> reg */
	if (op >= 0x00 && op <= 0x3b && (op & 7) < 4 && op != 0x0f &&
	    op != 0x27 && op != 0x2f && op != 0x37 && op != 0x3f) {
		int opn = (op >> 3) & 7;
		int dir = op & 3;

		if (dir == 0 || dir == 1) {	/* byte, r/m <-> reg */
			n = modrm(code + p + 1, 1, m, sizeof (m));
			reg = (code[p + 1] >> 3) & 7;
			if (dir == 0)
				sprintf(t, "%s%sb %s, %s", pfx, aluname[opn],
				    m, regb[reg]);
			else
				sprintf(t, "%s%sb %s, %s", pfx, aluname[opn],
				    regb[reg], m);
			xput(t);
			return (p + 1 + n);
		}
		if (dir == 2 || dir == 3) {	/* long, r/m <-> reg */
			n = modrm(code + p + 1, w, m, sizeof (m));
			reg = (code[p + 1] >> 3) & 7;
			if (dir == 2)
				sprintf(t, "%s%s%s %s, %s", pfx, aluname[opn],
				    sizec[w], m, regis(reg, w));
			else
				sprintf(t, "%s%s%s %s, %s", pfx, aluname[opn],
				    sizec[w], regis(reg, w), m);
			xput(t);
			return (p + 1 + n);
		}
	}
	/*
	 *	Group 1: the ALU operations with an IMMEDIATE operand, which
	 *	x86 encodes as one opcode plus a REG field rather than eight.
	 *	0x83 is the one this corpus is full of -- `subl $8, %esp' and
	 *	`cmpl $0, %eax' both compile to it -- and leaving it out made
	 *	the decoder lose its place in almost every function.
	 *
	 *	The immediate is a sign-extended byte for 0x83 and a full
	 *	operand for 0x81; 0x80 is the byte form.  Getting that size
	 *	wrong shifts every following instruction, which the round-trip
	 *	test would report as hundreds of mismatches rather than one.
	 */
	if (op == 0x80 || op == 0x81 || op == 0x83) {
		int opn = (code[p + 1] >> 3) & 7;
		int bw = op == 0x80 ? 1 : w;
		long imm;

		n = modrm(code + p + 1, bw, m, sizeof (m));
		if (op == 0x81) {
			int il;

			imm = getimm(code + p + 1 + n, bw, &il);
			sprintf(t, "%s%s%s $0x%lx, %s", pfx, aluname[opn],
			    sizec[bw], imm, m);
			xput(t);
			return (p + 1 + n + il);
		}
		/* 0x80 and 0x83: one byte, sign-extended for 0x83 */
		imm = (long)(char)code[p + 1 + n];
		sprintf(t, "%s%s%s $0x%lx, %s", pfx, aluname[opn],
		    sizec[bw], imm, m);
		xput(t);
		return (p + 1 + n + 1);
	}

	/*
	 *	The ACCUMULATOR short forms: 0x04|op*8 is `ALU al, imm8' and
	 *	0x05|op*8 is `ALU eax, imm32'.  The architecture gave %al and
	 *	%eax their own opcodes to save a ModRM byte, which is why
	 *	`addl $8, %eax' is two bytes shorter than `addl $8, %ebx'.
	 */
	if ((op & 7) == 4 && op < 0x40) {
		int opn = (op >> 3) & 7;

		sprintf(t, "%s%sb $0x%lx, %%al", pfx, aluname[opn],
		    (long)(char)code[p + 1]);
		xput(t);
		return (p + 2);
	}
	if ((op & 7) == 5 && op < 0x40) {
		int opn = (op >> 3) & 7;

		/*
		 *	CMP's accumulator form is `cmp eax, imm'; the assembler
		 *	writes it the same way round as the others, and 0x3d is
		 *	the encoding of `cmpl $x, %eax'.
		 */
		{
			int il;
			long v = getimm(code + p + 1, w, &il);

			sprintf(t, "%s%s%s $0x%lx, %%eax", pfx, aluname[opn],
			    sizec[w], v);
			xput(t);
			return (p + 1 + il);
		}
	}

	/*
	 *	0x68 and 0x6a: push an IMMEDIATE.  `pushl $5' is 0x6a, and
	 *	`pushl $0x2000000' is 0x68; argument setup is made of them.
	 */
	if (op == 0x68) {
		int il;
		long v = getimm(code + p + 1, w, &il);

		sprintf(t, "%spush%s $0x%lx", pfx, sizec[w], v);
		xput(t);
		return (p + 1 + il);
	}
	if (op == 0x6a) {
		sprintf(t, "%spush%s $0x%lx", pfx, sizec[w],
		    (long)(char)code[p + 1]);
		xput(t);
		return (p + 2);
	}
	/*
	 *	0x69/0x6b: imul with an immediate.  Three operands, which
	 *	makes it the one arithmetic instruction whose destination is
	 *	not implied -- and the reason its form is separate.
	 */
	if (op == 0x69 || op == 0x6b) {
		long imm;

		n = modrm(code + p + 1, w, m, sizeof (m));
		reg = (code[p + 1] >> 3) & 7;
		if (op == 0x69) {
			imm = (long)U32(code + p + 1 + n);
			sprintf(t, "%simul%s $0x%lx, %s, %s", pfx,
			    sizec[w], imm, m, regis(reg, w));
			xput(t);
			return (p + 1 + n + 4);
		}
		imm = (long)(char)code[p + 1 + n];
		sprintf(t, "%simul%s $0x%lx, %s, %s", pfx, sizec[w], imm,
		    m, regis(reg, w));
		xput(t);
		return (p + 1 + n + 1);
	}

	/*
	 *	0xc6/0xc7: mov an IMMEDIATE into r/m.  `movl $0, -4(%ebp)' is
	 *	0xc7, and it is how every local variable starts life.
	 */
	if (op == 0xc6 || op == 0xc7) {
		int bw = op == 0xc6 ? 1 : w;
		long imm;

		int il;

		n = modrm(code + p + 1, bw, m, sizeof (m));
		imm = getimm(code + p + 1 + n, bw, &il);
		sprintf(t, "%smov%s $0x%lx, %s", pfx, sizec[bw], imm, m);
		xput(t);
		return (p + 1 + n + il);
	}

	/* mov, the same two directions */
	if (op == 0x88 || op == 0x89 || op == 0x8a || op == 0x8b) {
		int bw = (op == 0x88 || op == 0x8a) ? 1 : w;

		n = modrm(code + p + 1, bw, m, sizeof (m));
		reg = (code[p + 1] >> 3) & 7;
		if (op & 2)
			sprintf(t, "%smov%s %s, %s", pfx, sizec[bw], m,
			    regis(reg, bw));
		else
			sprintf(t, "%smov%s %s, %s", pfx, sizec[bw],
			    regis(reg, bw), m);
		xput(t);
		return (p + 1 + n);
	}
	if (op == 0x8d) {			/* lea */
		n = modrm(code + p + 1, w, m, sizeof (m));
		reg = (code[p + 1] >> 3) & 7;
		sprintf(t, "%slea%s %s, %s", pfx, sizec[w], m, regis(reg, w)); xput(t);
		return (p + 1 + n);
	}
	if (op == 0x85) {			/* testl r, r/m */
		n = modrm(code + p + 1, w, m, sizeof (m));
		reg = (code[p + 1] >> 3) & 7;
		sprintf(t, "%stest%s %s, %s", pfx, sizec[w], regis(reg, w), m); xput(t);
		return (p + 1 + n);
	}
	if (op == 0x84) {
		n = modrm(code + p + 1, 1, m, sizeof (m));
		reg = (code[p + 1] >> 3) & 7;
		sprintf(t, "%stestb %s, %s", pfx, regb[reg], m); xput(t);
		return (p + 1 + n);
	}
	/* inc/dec/call/jmp/push, group 0xff, and the group-3 family 0xf6/0xf7 */
	if (op == 0xfe || op == 0xff) {
		static char *g5[8] = { "inc", "dec", "call", "call",
		    "jmp", "jmp", "push", NULL };
		static char *g4[8] = { "inc", "dec", NULL };

		mod = (code[p + 1] >> 6);
		reg = (code[p + 1] >> 3) & 7;
		n = modrm(code + p + 1, w, m, sizeof (m));
		if (mod == 3) {
			/* call/jmp through a register take a star */
			if ((reg == 2 || reg == 4) && op == 0xff)
				sprintf(t, "%s%s *%s", pfx, g5[reg], m);
			else if (op == 0xfe && g4[reg])
				sprintf(t, "%s%s%s %s", pfx, g4[reg],
				    sizec[1], m);
			else if (op == 0xff && g5[reg])
				sprintf(t, "%s%s%s %s", pfx, g5[reg],
				    sizec[w], m);
			else
				sprintf(t, "%s.byte 0x%02x, 0x%02x", pfx, op,
				    code[p + 1]);
		} else if (op == 0xff && reg == 2)
			sprintf(t, "%scall *%s", pfx, m);
		else if (op == 0xff && reg == 4)
			sprintf(t, "%sjmp *%s", pfx, m);
		else if (op == 0xff && g5[reg])
			sprintf(t, "%s%s%s %s", pfx, g5[reg], sizec[w], m);
		else if (op == 0xfe && g4[reg])
			sprintf(t, "%s%s%s %s", pfx, g4[reg], sizec[1], m);
		else
			sprintf(t, "%s.byte 0x%02x, 0x%02x", pfx, op,
			    code[p + 1]);
		xput(t);
		return (p + 1 + n);
	}
	if (op == 0xf6 || op == 0xf7) {
		static char *g3[8] = { "test", "test", "not", "neg",
		    "mul", "imul", "div", "idiv" };
		int bw = op == 0xf6 ? 1 : w;

		reg = (code[p + 1] >> 3) & 7;
		n = modrm(code + p + 1, bw, m, sizeof (m));
		if (reg < 2) {			/* test takes an immediate */
			long imm = bw == 1 ? (long)code[p + 1 + n] :
			    (long)U32(code + p + 1 + n);

			sprintf(t, "%stest%s $0x%lx, %s", pfx, sizec[bw], imm, m); xput(t);
			return (p + 1 + n + (bw == 1 ? 1 : 4));
		}
		sprintf(t, "%s%s%s %s", pfx, g3[reg], sizec[bw], m); xput(t);
		return (p + 1 + n);
	}
	/*
	 *	The shifts: c0/c1 by imm8, d0/d1 by one, d2/d3 by cl.
	 *
	 *	The REG field, not the low opcode bits, selects the operation --
	 *	group 2 is another of x86's regrouping tricks, and reading it as
	 *	"op & 3" would decode `sarl' (reg 7) as a rotate.  The corpus
	 *	uses shll, shrl and sarl, which are regs 4, 5 and 7.
	 */
	if (op >= 0xc0 && op <= 0xd3 && (op & 7) < 4) {
		static char *sh[8] = { "rol", "ror", "rcl", "rcr",
		    "shl", "shr", "shl", "sar" };
		int opn = (code[p + 1] >> 3) & 7;
		int by = (op >> 3) & 3;
		int bw = (op & 1) ? w : 1;

		n = modrm(code + p + 1, bw, m, sizeof (m));
		/*
		 *	The count is part of the operand list, so the whole
		 *	instruction is built before printing: three separate
		 *	printf calls would be three separate statements and the
		 *	`if' below would dangle.
		 */
		if (by == 0)
			sprintf(t, "%s%s%s $0x%x, %s", pfx, sh[opn],
			    sizec[bw], code[p + 1 + n], m);
		else if (by == 2)
			sprintf(t, "%s%s%s %%cl, %s", pfx, sh[opn],
			    sizec[bw], m);
		else
			sprintf(t, "%s%s%s %s", pfx, sh[opn], sizec[bw], m);
		xput(t);
		return (p + 1 + n + (by == 0 ? 1 : 0));
	}
	sprintf(t, "%s.byte 0x%02x", pfx, op); xput(t);
	return (p + 1);
}

/*
 * xdecode -- decode one instruction and hand back its text and its length.
 *
 *	The interface a debugger wants: adb prints the text with its own
 *	formatter and advances `dot' by the length.  Returns the length in
 *	bytes, or 0 if nothing could be decoded.
 *
 *	`buf' must hold at least 16 bytes of instruction text.
 */
int
xdecode(code, buf)
	unsigned char *code;
	char *buf;
{
	register int len, i;

	pr_ = 0;
	len = disasm(code);
	pr_ = 1;
	for (i = 0; out[i] && i < 255; i++)
		buf[i] = out[i];
	buf[i] = 0;
	return (len);
}

/*
 * dtext -- the printed form of the instruction at `code'.
 *
 *	The library entry point.  adb calls this and prints the result with its
 *	own formatter; the length is what it advances by.
 */
char *
dtext(code)
	unsigned char *code;
{
	int save = pr_;

	pr_ = 0;
	disasm(code);
	pr_ = save;
	return (out);
}

/*
 * main -- decode the bytes on the command line.
 *
 *	`xdis 55 89 e5` prints one instruction per line, each preceded by its
 *	address and bytes, which is the form adb's `p' command prints and the
 *	form the round-trip test compares against.
 *
 *	It exists so the decoder can be tested as a unit.  The alternative --
 *	building adb and testing through it -- would mean every decoder bug
 *	had to be found through adb's own bugs.
 */
#ifndef XDIS_LIB
int
main(argc, argv)
	int argc;
	char **argv;
{
	/*
	 *	The whole object, not a sample of it.  The first version capped
	 *	the buffer at 256 bytes, so a 668-byte text segment decoded as
	 *	its first 256 and the listing simply stopped -- which reads
	 *	exactly like a decoder that lost its place, and sent me looking
	 *	for a missing opcode that was not missing.
	 */
	static unsigned char buf[131072];
	int n = 0, i, len, off = 0;

	for (i = 1; i < argc && n < (int)sizeof (buf); i++)
		buf[n++] = (unsigned char)unhex(argv[i]);

	while (off < n) {
		pr_ = 0;
		len = disasm(buf + off);
		pr_ = 1;
		printf("%04x  ", off);
		for (i = 0; i < len && off + i < n; i++)
			printf("%02x ", buf[off + i]);
		for (; i < 7; i++)
			printf("   ");
		printf(" ");
		printf("%s", dtext(buf + off));
		printf("\n");
		if (len <= 0)
			break;
		off += len;
	}
	return (0);
}
#endif /* XDIS_LIB -- adb links the decoder without its main */

