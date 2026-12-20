#include <stdio.h>
#include "as.h"

/*
 * stubs.c — i386 instruction encoding and global definitions
 * for the 4.3BSD-Quasijarus assembler.
 *
 * Uses Tahoe as.h as basis; all struct field names match Tahoe's.
 * Tahoe defines: #define reg register — so no variable named "reg"!
 *
 * ARCHITECTURE NOTE:
 * The Tahoe parser only installs the FIRST entry per mnemonic in the
 * symbol table. Duplicate entries are skipped by syminstall(). Therefore
 * instrs must have exactly ONE entry per mnemonic. insout() is responsible
 * for all opcode variant selection (D-bit flip, immediate forms) based on
 * actual operand types (a_atype) at encode time.
 */

/* Global variable definitions (needed by Tahoe MI code) */
struct symtab *lastnam;
struct symtab *lastjxxx;
FILE *listfile;
int liston;

/* defined in assyms.c; .align records its scratch symbol here */
extern int njxxx;

/*
 * getreg — extract the 3-bit x86 register field from our register number.
 */
static int
getreg(rn)
    int rn;
{
    return rn & 07;
}

/*
 * emit_modrm — emit a ModR/M byte.
 */
static void
emit_modrm(mod, regop, rm)
    int mod, regop, rm;
{
    outb((mod << 6) | ((regop & 7) << 3) | (rm & 7));
}

/*
 * outl — emit a 32-bit little-endian value.
 */
static void
outl(v)
    long v;
{
    outb(v & 0xFF);
    outb((v >> 8) & 0xFF);
    outb((v >> 16) & 0xFF);
    outb((v >> 24) & 0xFF);
}

/*
 * imm_long — extract 32-bit immediate value from an operand.
 */
static long
imm_long(ap)
    struct arg *ap;
{
    if (ap->a_xp == 0)
        return 0;
    return ap->a_xp->e_xvalue;
}

/*
 * is_memory — true if the operand accesses memory.
 */
static int
is_memory(ap)
    struct arg *ap;
{
    int t = ap->a_atype;

    /*
     * AEXP|ASTAR is "*symbol", the same memory operand as "symbol": the
     * star only marks indirection, which an absolute address already is.
     * Leaving it out of this test meant "*symbol" as a mov source took the
     * register path, and with a_areg1 defaulting to 0 the instruction came
     * out as "mov %eax,<dst>" -- reading a register that happened to hold
     * some earlier value instead of the memory.  Silent, like every other
     * fault in this encoder.
     */
    return (t == 2 || t == 5 || t == 6 || t == (AEXP|ASTAR)
            || t == 10 || t == 11 || t == 13 || t == 29 || (t & AINDX));
}

/*
 * group1_slash — map a two-operand ALU opcode to its Group1 /opcode extension.
 * Group1 (0x81 imm32, 0x83 imm8): /0=ADD /1=OR /2=ADC /3=SBB /4=AND /5=SUB /6=XOR /7=CMP
 */
static int
group1_slash(opcode)
    u_char opcode;
{
    switch (opcode & 0xFE) {  /* mask off D-bit */
    case 0x00: return 0;  /* ADD */
    case 0x08: return 1;  /* OR */
    case 0x10: return 2;  /* ADC */
    case 0x18: return 3;  /* SBB */
    case 0x20: return 4;  /* AND */
    case 0x28: return 5;  /* SUB */
    case 0x30: return 6;  /* XOR */
    case 0x38: return 7;  /* CMP */
    default:   return 0;
    }
}

/*
 *	A displacement that is a symbol reference has to be relocated, so it
 *	takes four bytes even when its current value is zero -- which is
 *	exactly what an external symbol's value is before the linker sees it.
 *
 *	Treating "e_xvalue == 0" as "no displacement" therefore dropped the
 *	symbol: `movw $0x5a5a,_idt(%eax)' assembled to `66 c7 00 5a 5a',
 *	mod=00, storing through %eax instead of at _idt+%eax.  The length was
 *	right, so nothing complained.  Any extern_array[i] hits this.
 */
static int
needsreloc(xp)
	struct exp *xp;
{
	if (xp == 0)
		return 0;
	return (xp->e_xtype & ~XFORW) != XABS;
}

/*
 * encodearg — encode an operand into the r/m field of ModR/M.
 * Returns: number of extra bytes emitted.
 */
static int
encodearg(modrm_regop, ap)
    int modrm_regop;
    struct arg *ap;
{
    int rm, disp;

    /* AREG = 1: register direct */
    if (ap->a_atype == 1) {
        emit_modrm(3, modrm_regop, getreg(ap->a_areg1));
        return 0;
    }

    /* AINDIR = 2: register indirect — (%eax) */
    if (ap->a_atype == 2) {
        rm = getreg(ap->a_areg1);
        if (rm == 5) {
            emit_modrm(1, modrm_regop, 5);
            outb(0);
            return 1;
        }
        if (rm == 4) {  /* ESP needs SIB byte */
            emit_modrm(0, modrm_regop, 4);
            outb(0x24);  /* SIB: no index, base=ESP */
            return 0;
        }
        emit_modrm(0, modrm_regop, rm);
        return 0;
    }

    /* ADISP = 5: displacement — offset(%eax) */
    if (ap->a_atype == 5) {
        rm = getreg(ap->a_areg1);
        if (ap->a_xp == 0
            || (ap->a_xp->e_xvalue == 0 && !needsreloc(ap->a_xp))) {
            if (rm == 5) {
                emit_modrm(1, modrm_regop, 5);
                outb(0);
                return 1;
            }
            if (rm == 4) {
                emit_modrm(0, modrm_regop, 4);
                outb(0x24);  /* SIB: no index, base=ESP */
                return 0;
            }
            emit_modrm(0, modrm_regop, rm);
            return 0;
        }
        disp = ap->a_xp->e_xvalue;
        if (disp >= -128 && disp <= 127 && !needsreloc(ap->a_xp)) {
            if (rm == 4) {
                emit_modrm(1, modrm_regop, 4);
                outb(0x24);
                outb(disp & 0xFF);
                return 1;
            }
            emit_modrm(1, modrm_regop, rm);
            outb(disp & 0xFF);
            return 1;
        }
        if (rm == 4) {
            emit_modrm(2, modrm_regop, 4);
            outb(0x24);
        } else
            emit_modrm(2, modrm_regop, rm);
        {
            struct exp xcpy;
            long exppos = dotp->e_xvalue;

            if (ap->a_xp && passno == 2) {
                bcopy(ap->a_xp, &xcpy, sizeof(struct exp));
                outl(xcpy.e_xvalue);
                makreloc(&xcpy, exppos, TYPL);
            } else {
                outl(disp);
            }
        }
        return 4;
    }

    /*
     * AEXP = 6: absolute address, with or without a leading '*'.
     *
     * "*symbol" and "symbol" mean the same operand -- the '*' only says
     * "indirect", which an absolute address already is -- so the test is
     * on the class, not the whole type.  Testing for exactly 6 meant
     * "call *symbol" (a_atype 6|ASTAR = 14) matched nothing and fell to
     * the Default below, which emits an absolute reference to address 0
     * with no relocation and no diagnostic.  That is how /bin/sh came to
     * execute "call *0x0": namfn is a LOCAL function pointer, and every
     * call through it went to address zero.
     */
    if (ap->a_atype == AEXP || ap->a_atype == (AEXP|ASTAR)) {
        struct exp xcpy;
        long exppos;
        emit_modrm(0, modrm_regop, 5);
        exppos = dotp->e_xvalue;  /* save pos for reloc */
        if (ap->a_xp && passno == 2) {
            bcopy(ap->a_xp, &xcpy, sizeof(struct exp));
            outl(xcpy.e_xvalue);
            makreloc(&xcpy, exppos, TYPL);  /* absolute reloc */
        }
        else { outb(0); outb(0); outb(0); outb(0); }
        return 4;
    }

    /*
     * Indexed addressing, the Tahoe form expr(%base)[%index].
     *
     * The compiler leaves the index register unscaled and emits a size
     * prefix (B^, W^, L^) so that a_dispsize carries the element size;
     * the SIB scale factor comes from there.  Three base forms reach
     * here: expr[%i] (22), expr(%b)[%i] (21) and (%b)[%i] (18).
     */
    if (ap->a_atype & AINDX) {
        int scale, index_reg, base_reg, hasbase, disp;
        struct exp xcpy;
        long exppos;

        index_reg = getreg(ap->a_areg2);
        if (index_reg == 4) {
            yyerror("ESP cannot be an index register");
            return 4;
        }
        scale = ap->a_dispsize;
        if (scale == 2) scale = 1;
        else if (scale == 4) scale = 2;
        else if (scale == 8) scale = 3;
        else scale = 0;

        disp = ap->a_xp ? (int)ap->a_xp->e_xvalue : 0;
        switch (ap->a_atype & AMASK) {
        case ADISP:
        case ABASE:
            hasbase = 1;
            base_reg = getreg(ap->a_areg1);
            break;
        default:                /* AEXP: only an index and a symbol */
            hasbase = 0;
            base_reg = 5;       /* SIB base 5, mod 0 => no base, disp32 */
            break;
        }

        if (!hasbase) {
            emit_modrm(0, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | 5);
            exppos = dotp->e_xvalue;
            if (ap->a_xp && passno == 2) {
                bcopy(ap->a_xp, &xcpy, sizeof(struct exp));
                outl(xcpy.e_xvalue);
                makreloc(&xcpy, exppos, TYPL);
            } else {
                outb(0); outb(0); outb(0); outb(0);
            }
            return 4;
        }
        if (disp == 0 && base_reg != 5 && !needsreloc(ap->a_xp)) {
            emit_modrm(0, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | base_reg);
            return 0;
        }
        if (disp >= -128 && disp <= 127 && !needsreloc(ap->a_xp)) {
            emit_modrm(1, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | base_reg);
            outb(disp & 0xFF);
            return 1;
        }
        emit_modrm(2, modrm_regop, 4);
        outb((scale << 6) | (index_reg << 3) | base_reg);
        {
            struct exp xcpy;
            long exppos = dotp->e_xvalue;

            if (ap->a_xp && passno == 2) {
                bcopy(ap->a_xp, &xcpy, sizeof(struct exp));
                outl(xcpy.e_xvalue);
                makreloc(&xcpy, exppos, TYPL);
            } else {
                outl(disp);
            }
        }
        return 4;
    }

    /* ABASED=10, ASCALED=11, and VAX autoincrement: 13=ADISP|ASTAR, 29=ADISP|ASTAR|AINDX */
    if (ap->a_atype == 10 || ap->a_atype == 11
        || ap->a_atype == 13 || ap->a_atype == 29) {
        int scale, index_reg, base_reg, disp;
        base_reg = getreg(ap->a_areg1);
        if (ap->a_atype == 11 || ap->a_atype == 29) {
            /* has index register */
            index_reg = getreg(ap->a_areg2);
            if (index_reg == 4) {
                yyerror("ESP cannot be used as index register");
                return 4;
            }
            /* sawsize is literal (1,2,4,8); convert to log2 scale */
            scale = ap->a_dispsize;
            if (scale == 1) scale = 0;
            else if (scale == 2) scale = 1;
            else if (scale == 4) scale = 2;
            else if (scale == 8) scale = 3;
            else scale = 0;
        } else {
            index_reg = 4;  /* no index */
            scale = 0;
        }

        if (ap->a_xp == 0
            || (ap->a_xp->e_xvalue == 0 && !needsreloc(ap->a_xp))) {
            if (base_reg == 5) {
                emit_modrm(1, modrm_regop, 4);
                outb((scale << 6) | (index_reg << 3) | base_reg);
                outb(0);
                return 1;
            }
            emit_modrm(0, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | base_reg);
            return 0;
        }
        disp = ap->a_xp->e_xvalue;
        if (disp >= -128 && disp <= 127 && !needsreloc(ap->a_xp)) {
            emit_modrm(1, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | base_reg);
            outb(disp & 0xFF);
            return 1;
        } else {
            emit_modrm(2, modrm_regop, 4);
            outb((scale << 6) | (index_reg << 3) | base_reg);
            {
                struct exp xcpy;
                long exppos = dotp->e_xvalue;

                if (ap->a_xp && passno == 2) {
                    bcopy(ap->a_xp, &xcpy, sizeof(struct exp));
                    outl(xcpy.e_xvalue);
                    makreloc(&xcpy, exppos, TYPL);
                } else {
                    outl(disp);
                }
            }
            return 4;
        }
    }

    /*
     * Anything that reached here has an addressing type this encoder does
     * not know.  It used to emit "[0]" -- an absolute reference to address
     * zero, with no relocation -- and say nothing, which turns a missing
     * case into a silent wrong address.  An error names the type and stops
     * the build instead.
     */
    yyerror("unsupported addressing type %d", ap->a_atype);
    emit_modrm(0, modrm_regop, 5);
    outb(0); outb(0); outb(0); outb(0);
    return 4;
}

/*
 * --- Branch sizing: no table, and a phase check ---
 *
 * Short-vs-near used to be decided in pass 1, stored in a fixed 2048-entry
 * array, and replayed in pass 2.  Three things were wrong with that:
 *
 *	- the array was fixed, and `if (njump_total < MAX_JUMPS)' simply
 *	  stopped recording past 2048.  Pass 2 then found no entry, took the
 *	  `else use_short = 0' branch, and emitted a near branch where
 *	  pass 1 had emitted a short one: a one-byte difference that shifts
 *	  every later label by one.  Silent.
 *	- nothing compared the two passes.  A phase error was not detected,
 *	  it was the mechanism.
 *	- the decision in pass 1 was "the target has a value", which is true
 *	  for a backward branch and false for a forward one.  That is why
 *	  the answer had to be remembered at all.
 *
 * The rule below is the same in both passes: a branch is short only when
 * its target is BEHIND it.  A backward target has the same value in pass 1
 * and pass 2 -- it was defined earlier in the same pass -- so no memory is
 * needed.  A forward target stays near, which is what this assembler
 * already did (pass 1 cannot see its value); the array never made a
 * forward branch short, it only replayed "near".
 *
 * Then the check that should have existed all along: the number of branch
 * instructions and the bytes they occupy must be the same in both passes.
 * jumpcheck() runs at the end of pass 2.
 */
static long jbytes[3];		/* bytes of branch instructions, by pass */
static int jcount[3];		/* branches emitted, by pass */

/* --- Instruction dispatch --- */

/*
 * insout — emit a complete i386 instruction.
 *
 * opcode: primary opcode byte from the single table entry for this mnemonic
 * ap: parsed operands (AT&T order: ap[0]=src, ap[1]=dst)
 * nact: number of operands (0-3)
 */
/*
 * Validate a single operand for i386 constraints.
 * Returns 0 on success, -1 on error (yyerror already called).
 */
/*
 *	is_mem_arg -- is this operand a memory reference?
 *
 *	AREG is a register and AIMM is an immediate; everything else the
 *	parser produces names memory.  AEXP (a bare expression) is the one
 *	worth thinking about: "movl _curbrk,%eax" reads memory, and
 *	"movl %eax,_curbrk" writes it, so an AEXP is memory on either side
 *	unless it was written with a '$', which the parser turns into AIMM.
 */
static
is_mem_arg(ap)
    struct arg *ap;
{
    switch (ap->a_atype) {
    case ABASE:		/* (%r) */
    case ADISP:		/* expr(%r) */
    case AEXP:		/* expr -- an absolute address */
    case AINDX:		/* [%r] */
    case ABASED:	/* base + index */
    case ADECR:		/* -(%r): VAX syntax, refused elsewhere */
    case AINCR:		/* (%r)+ */
	return 1;
    }
    return 0;
}

/*
 *	validate_operand -- the place a per-instruction operand rule would go.
 *
 *	It returns success for everything, and that is deliberate rather than
 *	unfinished: the tables that would feed it (`I_args[]` in `instrs`) are
 *	dead data, and inventing a second, weaker copy of them here would be a
 *	third source of truth about the same instructions.
 *
 *	What it must *not* be is a place that looks like a check and is not.
 *	This function used to test whether the operand was an ABASE with
 *	register 4, and then -- inside a block whose only content was a
 *	comment saying "this is fine, SIB will be emitted" -- do nothing.
 *	That is a no-op spelled to look like a rule, and it read as though the
 *	SIB case were the only thing being validated.
 *
 *	The rules that do exist live next to the encoders that need them, and
 *	each refuses rather than guesses: no_byte_reg(), no_wide_immediate(),
 *	no_mem_to_mem(), and imm_fits().  The one shape they did not cover --
 *	a memory operand where a register was assumed -- is handled where it
 *	arises, in the TEST and XCHG encoders below.
 *
 *	Returns 0 (success) always.  The call site is kept so that a
 *	per-instruction rule has somewhere to go if the `instrs` operand
 *	specs are ever wired up.
 */
/*ARGSUSED*/
static int
validate_operand(ap, is_dst, n)
    struct arg *ap;
    int is_dst;    /* 1 if this is a destination (write) operand */
    int n;         /* argument number for error messages */
{

    return 0;
}

/*
 *	no_byte_reg -- refuse a byte operand that names a register with no
 *	byte form.
 *
 *	The byte registers are %al %cl %dl %bl -- numbers 0 to 3.  %esp %ebp
 *	%esi %edi are 4 to 7 and have no 8-bit form at all.  A byte
 *	instruction is encoded with the register number in the modrm field,
 *	so "movb %esi,%al" writes the number 6 -- which the processor reads
 *	as %dh, the high half of %edx.  There is nothing in the encoding to
 *	distinguish them, so an assembler that accepts it produces working
 *	code for the wrong instruction.
 *
 *	That is not hypothetical: the code generator had a bug in widenick()
 *	that produced exactly this, and the symptom was three subsystems
 *	away -- a console line arriving as the wrong bytes, and the shell's
 *	argument stack storing zero.  The assembler said nothing.  A refusal
 *	here would have named the line.
 *
 *	Only the opcodes whose operands are all 8-bit are listed.  The
 *	widening forms (movsbl and friends) take a byte *source* and a wider
 *	destination, and the loop and port instructions name registers
 *	implicitly, so none of those belong here.
 */
/*
 *	Which operands of this opcode must be 8-bit: 0 for none, 1 for all,
 *	2 for the source only.
 *
 *	movsbl and movzbl take a byte *source* and a wider destination, so
 *	"movsbl %esi,%eax" is just as wrong as "movb %esi,%al" -- and just
 *	as silent, since the source register number 6 encodes as %dh.
 */
static
byteop_kind(op)
    int op;
{
    static u_char all[] = {
	0x00,	/* addb */
	0x08,	/* orb  */
	0x10,	/* adcb */
	0x18,	/* sbbb */
	0x20,	/* andb */
	0x28,	/* subb */
	0x30,	/* xorb */
	0x38,	/* cmpb */
	0x84,	/* testb */
	0x86,	/* xchgb */
	0x88,	/* movb */
    };
    register int i;

    for (i = 0; i < sizeof all / sizeof all[0]; i++)
	if (all[i] == op)
	    return (1);
    if (op == 0xD0 || op == 0xD2)	/* movsbl/movsbw, movzbl/movzbw */
	return (2);
    return (0);
}

static
no_byte_reg(opcode, ap, nact)
    int opcode;
    struct arg *ap;
    int nact;
{
    register int i, kind, last;

    kind = byteop_kind(opcode);
    if (kind == 0)
	return (0);
    last = (kind == 1) ? nact - 1 : 0;	/* widening: the source only */
    for (i = 0; i <= last; i++) {
	if (ap[i].a_atype != AREG)
	    continue;
	if (ap[i].a_areg1 >= 4) {
	    yyerror("register has no byte form");
	    return (-1);
	}
    }
    return (0);
}

/*
 *	imm_fits -- refuse an immediate too large for the instruction's width.
 *
 *	movb	$300,%al
 *
 *	assembled cleanly and emitted 44.  The low byte of 300 is 44, so
 *	nothing in the encoding is wrong; the value simply did not fit and no
 *	one said so.  A program with a typo in a constant gets a silently
 *	different number, which is the same class as the byte-register and
 *	memory-to-memory refusals above.
 *
 *	A symbolic operand is exempt: "$_sym" has no value yet in pass 1 and
 *	whatever it turns out to be is the relocation's business, not this
 *	check's.
 *
 *	The ranges are the widest the width can express either way -- 0..255
 *	or -128..-1 for a byte, 0..65535 or -32768..-1 for a word -- which
 *	is what an assembler can decide without knowing the C type the value
 *	came from.
 */
static
imm_fits(kind, ap)
    int kind;			/* 1 = byte, 2 = word */
    struct arg *ap;
{
    long v, lo, hi;

    if (ap->a_atype != AIMM)
	return (0);
    if (ap->a_xp == 0 || needsreloc(ap->a_xp))
	return (0);
    v = imm_long(ap);
    if (kind == 1) {
	lo = -128;
	hi = 255;
    } else {
	lo = -32768;
	hi = 65535;
    }
    if (v < lo || v > hi) {
	yyerror("immediate does not fit in the instruction's width");
	return (1);
    }
    return (0);
}

static
no_wide_immediate(opcode, ap, nact, wordmode)
    int opcode;
    struct arg *ap;
    int nact;
    int wordmode;		/* the caller knows; the WOP_ defines are below */
{
    register int i, kind, last;

    kind = byteop_kind(opcode);
    if (kind == 0) {
	if (wordmode)
	    kind = 3;		/* movw and friends */
	else
	    return (0);
    }
    last = (kind == 1) ? nact - 1 : 0;
    for (i = 0; i <= last; i++)
	if (imm_fits(kind == 3 ? 2 : 1, &ap[i]))
	    return (-1);
    /*
     * And the destination of a byte store can take an immediate too --
     * "orb $300,mem" -- which is not an operand of the narrow kind but
     * still has to fit.
     */
    if (kind == 1 && nact == 2 && imm_fits(1, &ap[1]))
	return (-1);
    return (0);
}

/*
 *	no_mem_to_mem -- refuse an instruction with two memory operands.
 *
 *	x86 has no encoding for one, and this assembler used to encode
 *	*something else* instead of saying so.  Two stubs in libc were
 *	written that way:
 *
 *		brk.s:   movl 4(%esp),curbrk
 *		sbrk.s:  addl 4(%esp),curbrk
 *
 *	Both were assembled, neither worked.  curbrk never advanced, so
 *	every sbrk() returned the same break, malloc() handed out the same
 *	memory twice, and the shell hung in setbrk() -- and none of that
 *	said "this instruction does not exist".  A silent wrong answer from
 *	the toolchain is the worst kind, because the symptom appears
 *	somewhere else entirely.
 *
 *	Refusing is what the hardware does, and it is what the person who
 *	wrote those lines needed to be told.
 */
static
no_mem_to_mem(ap, nact)
    struct arg *ap;
    int nact;
{

    if (nact != 2)
	return 0;
    /*
     *	A string instruction's operands are implicit and it is assembled
     *	with nact 0, so it never reaches here.
     */
    if (is_mem_arg(&ap[0]) && is_mem_arg(&ap[1])) {
	yyerror("both operands are memory: x86 has no such instruction");
	return -1;
    }
    return 0;
}

/*
 * insout — emit a complete i386 instruction.
 *
 * opcode: primary opcode byte from the single table entry for this mnemonic
 * ap: parsed operands (AT&T order: ap[0]=src, ap[1]=dst)
 * nact: number of operands (0-3)
 */
/*
 *	16-bit forms.
 *
 *	The instruction table carries one byte of opcode per mnemonic, so
 *	"movw" and "movl" -- which differ only by the 0x66 operand-size
 *	prefix -- cannot be told apart by the opcode alone.  They used to
 *	be given the *same* byte, which meant "movw $1000,-16(%ebp)"
 *	assembled to exactly the same four-byte store as the long form:
 *	a 16-bit store that writes 32 bits and takes the neighbouring
 *	halfword with it.
 *
 *	These synthetic opcodes take a free range (0x70-0x7F is unused)
 *	and mean "emit 0x66, then this real opcode".  wordbase[] maps them.
 */
#define	WOP_ADD		0x70
#define	WOP_OR		0x71
#define	WOP_AND		0x72
#define	WOP_SUB		0x73
#define	WOP_XOR		0x74
#define	WOP_CMP		0x75
#define	WOP_TEST	0x76
#define	WOP_MOV		0x77
#define	WOP_NEG		0x78
#define	WOP_NOT		0x79
#define	WOP_INC		0x7A
#define	WOP_DEC		0x7B

static u_char wordbase[] = {
	0x01,	/* ADD  -> addw */
	0x09,	/* OR   -> orw  */
	0x21,	/* AND  -> andw */
	0x29,	/* SUB  -> subw */
	0x31,	/* XOR  -> xorw */
	0x39,	/* CMP  -> cmpw */
	0x85,	/* TEST -> testw */
	0x89,	/* MOV  -> movw */
	0xEB,	/* NEG  -> negw */
	0xEA,	/* NOT  -> notw */
	0xE0,	/* INC  -> incw */
	0xE1	/* DEC  -> decw */
};

int wordmode;		/* set while emitting a 16-bit form */

/*
 *	A 16-bit immediate is two bytes, not four.  Emitting four here
 *	would leave the CPU reading the first two as the immediate and the
 *	next two as the start of the following instruction.
 */
static void
outimm_word(imm)
    long imm;
{
    outb(imm & 0xFF);
    outb((imm >> 8) & 0xFF);
}

insout(opcode, ap, nact)
    u_char opcode;
    struct arg *ap;
    int nact;
{
    int use_d1;
    int use_short;
    int i;
    long immpos;
    struct exp xcpy;

    wordmode = 0;
    /*
     *	The 16-bit forms carry a synthetic opcode that stands for "0x66,
     *	then this real opcode".  Validation has to see the *mnemonic's*
     *	opcode, not the real one, so the translation happens after the
     *	checks below -- and the 0x66 prefix is emitted after them too.  It
     *	used to be emitted first, which meant a refused instruction still
     *	wrote a byte.
     */
    if (opcode >= WOP_ADD && opcode <= WOP_DEC)
        wordmode = 1;

    /*
     *	Group 3/4/5 instructions take one operand.  Given two, the D-bit
     *	selection below flips the opcode and encodes something else
     *	entirely -- 'mull AR,AL' was quietly assembling as 'divl'.  Say
     *	so instead.  0xED is IMULL, which really does have a two-operand
     *	form (0F AF).
     */
    if (nact == 2 && ((opcode >= 0xE0 && opcode <= 0xEF && opcode != 0xED)
                      || opcode == 0xDD || opcode == 0xDE)) {
        yyerror("instruction takes one operand");
        return;
    }

    /*
     *	An x87 MEMORY form cannot take a general register.
     *
     *	0x60-0x6F is the pseudo-opcode range of the sixteen one-operand
     *	x87 memory forms (flds fldl fstps fstpl fadds faddl fmuls fmull
     *	fsubs fsubl fdivs fdivl fistpl fildl fcomps fcompl).  They all
     *	name a MEMORY operand: the only "register" x87 has is one of its
     *	eight stack slots, and this assembler has no names for those -- its
     *	register table is eax..edi and al..di and nothing else.  So
     *	`fildl %eax' is prose with no encoding, and the encoder below
     *	writes the register number into the modrm field and produces
     *	something nobody wrote, in silence.
     *
     *	WHY THAT RANGE IS SAFE HERE, having been unsafe everywhere else:
     *	0x60/0x61/0x64/0x65 are also pusha, popa, fs and gs, and an
     *	opcode-range test ALONE refuses those -- measured, it broke adb.
     *	But pusha, popa, fs and gs all declare ZERO operands, and every
     *	x87 form declares ONE, so `nact == 1' in the condition below is
     *	what disambiguates: "0x60-0x6F and nact == 1" cannot be anything
     *	but the FPU.  The `instrs' operand counts are the evidence, and
     *	they are the same counts the encoder below already relies on.
     *
     *	The same test keyed on the mnemonic name was tried first, in
     *	asparse.c next to the surplus-operand check.  It worked but read
     *	FETCHNAME() on every one-operand instruction, and that macro
     *	compiles with "illegal member use: s_nm" on this compiler -- safe
     *	when it runs only on an error, not safe on every instruction.
     *
     *	Lengths are NOT enforced (fadds wants a float, fildl a long; the
     *	`instrs' specs say so but are not wired up).  That the operand is
     *	memory at all is the difference between a diagnostic and a wrong
     *	instruction.
     */
    if (passno == 1 && nact == 1 &&
        opcode >= 0x60 && opcode <= 0x6F && ap[0].a_atype == AREG) {
        yyerror("x87 memory form cannot take a general register");
        return;
    }

    /* Validate operands on pass 1 (2-operand instructions only) */
    if (passno == 1 && nact == 2) {
        for (i = 0; i < nact; i++) {
            int is_dst = (i == nact - 1);  /* last operand is destination in AT&T */
            if (validate_operand(&ap[i], is_dst, i + 1) < 0)
                return;
        }
        if (no_mem_to_mem(ap, nact) < 0)
            return;
        if (no_byte_reg(opcode, ap, nact) < 0)
            return;
        if (no_wide_immediate(opcode, ap, nact, wordmode) < 0)
            return;
    }

    if (wordmode) {
        outab(0x66);
        opcode = wordbase[opcode - WOP_ADD];
    }

    if (nact == 0) {
        /*
         * FPU register & transcendental (0x30-0x3F).
         */
        if (opcode >= 0x30 && opcode <= 0x3F) {
            static u_short fpu_reg[] = {
                0xD8C1, 0xD8C9, 0xD8E9, 0xD8F9, /* FADD,FMUL,FSUB,FDIV */
                0xD8E1, 0xD8F1, 0xD9FA, 0xD9FD, /* FSUBR,FDIVR,FSQRT,FSCALE */
                0xD9F8, 0xD9FC, 0xD9FE, 0xD9FF, /* FPREM,FRNDINT,FSIN,FCOS */
                0xD9F2, 0xD9F3, 0xD9F1, 0xD9F0, /* FPTAN,FPATAN,FYL2X,F2XM1 */
            };
            u_short v = fpu_reg[opcode - 0x30];
            outb(v >> 8);
            outb(v & 0xFF);
            return;
        }

        /*
         * FPU 0-operand instructions (0x50-0x5F).
         * Each synthetic opcode maps to a 2-byte ESC sequence.
         */
        if (opcode >= 0x50 && opcode <= 0x5F) {
            static u_short fpu0[] = {
                0xD9E0, 0xD9E1, 0xD9E4, 0xD9E8, 0xD9EE, /* FCHS,FABS,FTST,FLD1,FLDZ */
                0xDBE3, 0xDBE2, 0xD9C9, 0xDEC1, 0xDEC9, /* FINIT,FCLEX,FXCH,FADDP,FMULP */
                0xDEE9, 0xDEF9, 0xDEE1, 0xDEF1, 0xDFE0, /* FSUBP,FDIVP,FSUBRP,FDIVRP,FSTSW */
            };
            u_short v = fpu0[opcode - 0x50];
            outb(v >> 8);
            outb(v & 0xFF);
            return;
        }
        outb(opcode);
        return;
    }

    if (nact == 1) {
        /* PUSH r32 (opcode 0x50): real 0x50+reg, or 0xFF/6 for memory, or 0x68 imm32 */
        if (opcode == 0x50) {
            if (ap[0].a_atype == AREG) {
                outb(0x50 + getreg(ap[0].a_areg1));
            } else if (is_memory(ap)) {
                outb(0xFF);
                encodearg(6, ap);  /* /6 = PUSH r/m32 */
            } else {
                struct exp xcpy;
                long pushpos;
                outb(0x68);  /* PUSH imm32 */
                pushpos = dotp->e_xvalue;  /* save pos for reloc */
                if (ap[0].a_xp && passno == 2) {
                    bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                    outl(xcpy.e_xvalue);
                    makreloc(&xcpy, pushpos, TYPL);  /* absolute reloc */
                } else {
                    outl(imm_long(ap));
                }
            }
            return;
        }

        /* POP r32 (opcode 0x58): real 0x58+reg, or 0x8F /0 for memory */
        if (opcode == 0x58) {
            if (ap[0].a_atype == AREG) {
                outb(0x58 + getreg(ap[0].a_areg1));
            } else {
                outb(0x8F);
                encodearg(0, ap);  /* /0 */
            }
            return;
        }

        /* INT n: CD + imm8 */
        if (opcode == 0xCD) {
            outb(0xCD);
            outb(imm_long(ap) & 0xFF);
            return;
        }

        /*
         * 0xD4-0xD7 → LOOP family (always short disp8).
         * 0xD4: LOOP (E2)  0xD5: LOOPE (E1)
         * 0xD6: LOOPNE (E0)  0xD7: JCXZ (E3)
         */
        if (opcode >= 0xD4 && opcode <= 0xD7) {
            static u_char loop_op[] = { 0xE2, 0xE1, 0xE0, 0xE3 };
            long looppos;
            struct exp xcpy;
            long d;

            looppos = dotp->e_xvalue;
            if (ap[0].a_xp)
                bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
            outb(loop_op[opcode - 0xD4]);
            flushfield(1);
            /* LOOP is 2 bytes, resolve at assembly time */
            if (passno == 2 && ap[0].a_xp) {
                d = xcpy.e_xvalue - (looppos + 2);
                outb(d & 0xFF);
            } else {
                outb(0);
            }
            return;
        }

        /*
         * Synthetic opcodes for ModR/M with /opcode extension.
         * 0xE0-0xE7 → Group4/5 (real 0xFF): /0=INC /1=DEC
         * 0xE8-0xEF → Group3 (real 0xF7): /2=NOT /3=NEG /4=MUL /5=IMUL /6=DIV /7=IDIV
         * Short forms (0x40+reg, 0x48+reg) used for INC/DEC reg operands.
         */
        /*
         *	Byte INC/DEC: Group 4 (0xFE) /0 and /1.  'c++' on a char
         *	cannot use the 32-bit form -- it would store over the
         *	three bytes after it.
         */
        if (opcode == 0xDD || opcode == 0xDE) {
            outb(0xFE);
            encodearg(opcode == 0xDD ? 0 : 1, ap);
            return;
        }
        if (opcode >= 0xE0 && opcode <= 0xE7) {
            int ext = opcode & 7;
            /* The 0x40+reg short forms exist only for 32 bits. */
            if (ext == 0 && ap[0].a_atype == AREG && !wordmode) {
                outb(0x40 + getreg(ap[0].a_areg1));  /* INC r32 */
                return;
            }
            if (ext == 1 && ap[0].a_atype == AREG && !wordmode) {
                outb(0x48 + getreg(ap[0].a_areg1));  /* DEC r32 */
                return;
            }
            outb(0xFF);
            encodearg(ext, ap);
            return;
        }
        if (opcode >= 0xE8 && opcode <= 0xEF) {
            outb(0xF7);
            encodearg(opcode & 7, ap);
            return;
        }

        /* 0xA0-0xAF → Shift group: shift-by-1 (real 0xD1 r/m32,1) */
        if (opcode >= 0xA0 && opcode <= 0xAF) {
            outb(0xD1);
            encodearg(opcode & 7, ap);
            return;
        }

        /*
         * 0xC0-0xCF → SETcc: set byte on condition (0F 9x /0)
         * 0xC4=SETE 0xC5=SETNE 0xCC=SETL 0xCD=SETGE 0xCE=SETLE 0xCF=SETG
         */
        if (opcode >= 0xC0 && opcode <= 0xCF) {
            outb(0x0F);
            outb(0x90 | (opcode & 0x0F));
            encodearg(0, ap);  /* /0 */
            return;
        }

        /*
         * 0xB0-0xBF → Jump group.  Short form for backward
         * references only, which is a decision both passes reach
         * the same way without remembering anything; jumpcheck()
         * then asserts that they really did agree.
         *
         * Short JMP: EB+disp8 (2B).  Short Jcc: 7x+disp8 (2B).
         * Near JMP: E9+disp32 (5B). Near Jcc: 0F 8x+disp32 (6B).
         * CALL: always near E8+disp32 (5B).
         */
        if (opcode >= 0xB0 && opcode <= 0xBF) {
            /*
             * Indirect JMP/CALL: register or memory operand → Group5.
             * JMP indirect: 0xFF /4.  CALL indirect: 0xFF /2.
             */
            /*
             *  The bare-register form sets AREG; everything else keeps
             *  its addressing type and marks itself with ASTAR, which
             *  asparse sets from the leading '*'.  Testing only for AREG
             *  sent "call *12(%edi)" -- the form a C compiler emits for
             *  a call through a function pointer in a structure -- down
             *  the relative-call path, where it assembled as E8 with a
             *  displacement that was really the address: the kernel
             *  called into the middle of nowhere the first time it ran
             *  a device probe.
             */
            if ((opcode == 0xB0 || opcode == 0xB1) &&
                (ap[0].a_atype == AREG || (ap[0].a_atype & ASTAR))) {
                outb(0xFF);
                encodearg(opcode == 0xB0 ? 4 : 2, ap);
                return;
            }

            /*
             * Short vs near, computed the same way in both passes.
             *
             *	JMP (0xB0) and CALL (0xB1) are always near.  A Jcc is
             *	short when its target lies behind this instruction and
             *	the displacement fits in a signed byte.  "Behind" is what
             *	makes the answer identical in pass 1 and pass 2: a
             *	backward target was defined earlier in the same pass, so
             *	its value is already correct in both.
             */
            use_short = 0;
            if (opcode != 0xB0 && opcode != 0xB1 && ap[0].a_xp
                && ap[0].a_xp->e_xvalue != 0
                && (long)ap[0].a_xp->e_xvalue <= dotp->e_xvalue) {
                long disp = (long)(ap[0].a_xp->e_xvalue) -
                            (dotp->e_xvalue + 2);
                if (disp >= -128 && disp <= 127)
                    use_short = 1;
            }
            if (passno == 1 || passno == 2) {
                jcount[passno]++;
                jbytes[passno] += use_short ? 2 :
                    ((opcode == 0xB0 || opcode == 0xB1) ? 5 : 6);
            }

            if (use_short) {
                long shortpos;
                struct exp xcpy;
                long d;

                shortpos = dotp->e_xvalue;  /* save BEFORE outb */
                if (ap[0].a_xp)
                    bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                if (opcode == 0xB0) {
                    outb(0xEB);  /* JMP short */
                } else {
                    outb(0x70 | (opcode & 0x0F));  /* Jcc short */
                }
                flushfield(1);
                /* Resolve at assembly time.  Short branches are 2 bytes. */
                if (passno == 2 && ap[0].a_xp) {
                    d = xcpy.e_xvalue - (shortpos + 2);
                    /*
                     * A short branch has an 8-bit signed displacement.
                     * Truncating a larger one sends control somewhere
                     * arbitrary, which is very hard to diagnose from the
                     * far end of a boot, so say so instead.
                     */
                    if (d < -128 || d > 127) {
                        yyerror("branch out of range (%ld) at %ld",
                            d, shortpos);
                        d = 0;
                    }
                    outb(d & 0xFF);
                } else {
                    outb(0);
                }
            } else {
                long callpos;
                struct exp xcpy;
                int is_jcc;
                long d;

                callpos = dotp->e_xvalue;  /* save BEFORE outb */
                if (ap[0].a_xp)
                    bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                is_jcc = 0;
                if (opcode == 0xB0) {
                    outb(0xE9);  /* JMP near: 5 bytes */
                } else if (opcode == 0xB1) {
                    outb(0xE8);  /* CALL near: 5 bytes */
                } else {
                    outb(0x0F);
                    outb(0x80 | (opcode & 0x0F));  /* Jcc near: 6 bytes */
                    is_jcc = 1;
                }
                flushfield(4);
                /* Use bcopy'd expression — uncorrupted by previous calls */
                if (passno == 2 && ap[0].a_xp) {
                    d = xcpy.e_xvalue - (callpos + (is_jcc ? 6 : 5));
                    outl(d);
                    /* emit relocation for external symbols (ACK style) */
                    makreloc(&xcpy, callpos + (is_jcc ? 2 : 1),
                             TYPL|RELOC_PCREL);
                } else {
                    outl(0);
                }
            }
            return;
        }

        /*
         * 0x44-0x4B → Protected mode (0F 00/01).  From Coherent S_PROT.
         */
        if (opcode >= 0x44 && opcode <= 0x4B) {
            int ext = opcode & 3;
            outb(0x0F);
            outb(opcode >= 0x48 ? 0x00 : 0x01);
            encodearg(ext, ap);
            return;
        }

        /*
         * 0x40/0x41 → x87 control word, one m16 operand.
         * FLDCW is D9 /5 and FNSTCW is D9 /7.
         */
        if (opcode == 0x40 || opcode == 0x41) {
            outb(0xD9);
            encodearg(opcode == 0x40 ? 5 : 7, ap);
            return;
        }

        /*
         * 0x60-0x6F → FPU 1-operand memory (ESC + ModR/M).
         * 0x60:FLDS  0x61:FLDL  0x62:FSTPS 0x63:FSTPL
         * 0x64:FADDS 0x65:FADDL 0x66:FMULS 0x67:FMULL
         * 0x68:FSUBS 0x69:FSUBL 0x6A:FDIVS 0x6B:FDIVL
         * 0x6C:FISTPL 0x6D:FILDL 0x6E:FCOMPS 0x6F:FCOMPL
         */
        if (opcode >= 0x60 && opcode <= 0x6F) {
            static u_char fpu1_esc[] = {
                0xD9, 0xDD, 0xD9, 0xDD,
                0xD8, 0xDC, 0xD8, 0xDC,
                0xD8, 0xDC, 0xD8, 0xDC,
                0xDB, 0xDB, 0xD8, 0xDC,
            };
            static u_char fpu1_ext[] = {
                0, 0, 3, 3,
                0, 0, 1, 1,
                4, 4, 6, 6,
                3, 0, 3, 3,
            };
            outb(fpu1_esc[opcode - 0x60]);
            encodearg(fpu1_ext[opcode - 0x60], ap);
            return;
        }

        /*
         * 0xC0-0xCF → SETcc group (0F 9x /0).
         * SETcc r/m8: 0F 90+cond, ModR/M(reg/op=0, r/m=dst).
         */
        if (opcode >= 0xC0 && opcode <= 0xCF) {
            outb(0x0F);
            outb(0x90 | (opcode & 0x0F));
            encodearg(0, ap);
            return;
        }

        /*
         * 0xDA → BSWAP: byte-swap register (0F C8+reg).
         */
        if (opcode == 0xDA) {
            outb(0x0F);
            outb(0xC8 + getreg(ap[0].a_areg1));
            return;
        }

        /* Other 1-operand: emit opcode with /opcode=0 */
        outb(opcode);
        encodearg(0, ap);
        return;
    }

    /*
     *	A shift needs both operands, and says so.
     *
     *	The shift encoder lives inside `if (nact == 2)' below because it
     *	reads the count from ap[0] and the destination from ap[1].  The
     *	table entry used to declare ONE operand, so "shll $1" produced
     *	nact == 1, skipped that block entirely, and fell through to
     *	another encoder -- emitting something that was not a shift.  The
     *	entry now declares two (instrs), and this guard makes the
     *	one-operand spelling an error rather than a different instruction.
     *
     *	Pass 1 only, like the other validations here: pass 2 replays the
     *	tokens and would report the same error a second time.
     */
    if (passno == 1 && opcode >= 0xA0 && opcode <= 0xAF && nact != 2) {
        yyerror("a shift takes a count and a destination");
        return;
    }

    if (nact == 2) {
        /*
         * Port I/O 0x4C-0x4F (E4-E7 imm8, EC-EF DX). Coherent S_IN/S_OUT.
         * IN: ap[0]=port, ap[1]=reg.  OUT: ap[0]=reg, ap[1]=port.
         */
        if (opcode >= 0x4C && opcode <= 0x4F) {
            static u_char imm_io[] = { 0xE4, 0xE5, 0xE6, 0xE7 };
            static u_char dx_io[]  = { 0xEC, 0xED, 0xEE, 0xEF };
            int portno = (opcode <= 0x4D) ? 0 : 1;  /* port operand index */
            if (ap[portno].a_atype == AREG) {
                outb(dx_io[opcode - 0x4C]);
            } else {
                outb(imm_io[opcode - 0x4C]);
                outb(imm_long(&ap[portno]) & 0xFF);
            }
            return;
        }

        /*
         * Shift synthetic 0xA0-0xAF: shift-by-CL or shift-by-imm8.
         * shll $imm, r/m → C1 /ext + ModR/M + imm8
         * shll %cl, r/m → D3 /ext + ModR/M
         */
        if (opcode >= 0xA0 && opcode <= 0xAF) {
            int ext = opcode & 7;

            /*
             * The count is an immediate or %cl, and that is the whole
             * list: x86 has no shift by an arbitrary register, and 0xD3
             * always reads CL.  This block used to accept *any* register,
             * so
             *
             *      shll    %eax,%ebx
             *
             * assembled to 0xD3 with the count taken from whatever was in
             * CL -- a legal instruction doing something else, which is the
             * failure mode that costs an afternoon.
             *
             * A memory count was worse: it fell off the end of this block
             * into the default path, where "memory operand and a register"
             * selects outb(opcode | 2), and 0xA4/0xA5/0xA7 are the real x86
             * bytes for MOVSB, MOVSL and CMPSL.  So
             *
             *      shll    _count,%eax     ->  cmpsb
             *
             * The compiler is untouched by this -- local2.c emits only
             * "$imm" or "%cl" -- so it is hand-written assembly, which is
             * exactly what the rest of the port is written in.
             *
             * Register numbering comes from the instrs table, where ecx and
             * cl are both 1 (eax 0, ecx 1, edx 2, ...).  So the test is
             * a_areg1 == 1, and %ecx is the same register.
             */
            if (ap[0].a_atype == AREG && ap[0].a_areg1 != 1) {
                yyerror("shift count must be %%cl or an immediate");
                return;
            }
            if (ap[0].a_atype == AREG) {
                outb(0xD3);  /* shift r/m32, CL */
                encodearg(ext, &ap[1]);
                return;
            }
            if (ap[0].a_atype == AIMM) {
                outb(0xC1);  /* shift r/m32, imm8 */
                encodearg(ext, &ap[1]);
                outb(imm_long(&ap[0]) & 0xFF);
                return;
            }
            /*
             * Anything else -- a memory operand in particular -- is not a
             * shift count.  Say so and emit nothing, rather than dropping
             * into the default path and producing a string instruction.
             */
            yyerror("shift count must be %%cl or an immediate");
            return;
        }

        /*
         * CASE: Immediate source
         */
        if (ap[0].a_atype == AIMM) {
            long imm = imm_long(&ap[0]);

            /*
             * IMUL $imm, reg -> 0x69 /r id.
             *
             * This has to come before the Group1 ALU handling further
             * down: imull reduces to a generic opcode here and Group1
             * has no multiply, so the last-resort path emitted 0x81 /0
             * which is ADDL.  "imull $10,%eax" assembled to
             * "addl $10,%eax" -- a valid instruction, one opcode away
             * from the intended one, and the reason
             * "a + b*10 + c*100" returned 116 instead of 321.
             *
             * Nothing caught it because the register/memory form of
             * imull takes the 0x0F AF path below and works, and a
             * multiply by a constant only shows up once a compiler
             * folds something into one.
             */
            if (opcode == 0xED && ap[1].a_atype == AREG) {
                int r = getreg(ap[1].a_areg1);
                outb(0x69);
                emit_modrm(3, r, r);
                immpos = dotp->e_xvalue;
                if (ap[0].a_xp && passno == 2) {
                    struct exp xcpy;
                    bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                    outl(xcpy.e_xvalue);
                    makreloc(&xcpy, immpos, TYPL);
                } else {
                    outl(imm);
                }
                return;
            }


            /* TEST $imm, r/m → F6/F7 /0 (Group3, not Group1) */
            if (opcode == 0x84 || opcode == 0x85) {
                if (opcode == 0x84) {
                    outb(0xF6);
                    encodearg(0, &ap[1]);
                    outb(imm & 0xFF);
                } else if (wordmode) {
                    /* F7 /0 with a two-byte immediate under 0x66. */
                    outb(0xF7);
                    encodearg(0, &ap[1]);
                    outimm_word(imm);
                } else {
                    outb(0xF7);
                    encodearg(0, &ap[1]);
                    outl(imm);
                }
                return;
            }

            /* MOV $imm, reg → B8+reg + imm32 (or B0+reg for byte) */
            if ((opcode == 0x89 || opcode == 0x88) &&
                ap[1].a_atype == AREG) {
                if (opcode == 0x88) {
                    outb(0xB0 + getreg(ap[1].a_areg1));
                    outb(imm & 0xFF);
                    return;
                }
                outb(0xB8 + getreg(ap[1].a_areg1));
                                immpos = dotp->e_xvalue;
                /*
                 *	A 16-bit immediate is decided by the encoding, not
                 *	by the pass: check wordmode before the pass-2-only
                 *	relocation branch, or pass 1 emits two bytes and
                 *	pass 2 four and every label after it shifts.
                 */
                if (wordmode) {
                	outimm_word(imm);
                } else if (ap[0].a_xp && passno == 2) {
                	struct exp xcpy;
                	bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                	outl(xcpy.e_xvalue);
                	makreloc(&xcpy, immpos, TYPL);
                } else {
                	outl(imm);
                }
                return;
            }

            /* MOV $imm, mem → C7 /0 + ModR/M + imm32 */
            if ((opcode == 0x89 || opcode == 0x88) &&
                is_memory(&ap[1])) {
                if (opcode == 0x88) {
                    outb(0xC6);
                    encodearg(0, &ap[1]);
                    outb(imm & 0xFF);
                    return;
                }
                outb(0xC7);
                encodearg(0, &ap[1]);
                                immpos = dotp->e_xvalue;
                /*
                 *	A 16-bit immediate is decided by the encoding, not
                 *	by the pass: check wordmode before the pass-2-only
                 *	relocation branch, or pass 1 emits two bytes and
                 *	pass 2 four and every label after it shifts.
                 */
                if (wordmode) {
                	outimm_word(imm);
                } else if (ap[0].a_xp && passno == 2) {
                	struct exp xcpy;
                	bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                	outl(xcpy.e_xvalue);
                	makreloc(&xcpy, immpos, TYPL);
                } else {
                	outl(imm);
                }
                return;
            }

            /*
             * ALU $imm, r/m — Group1.  0x80 is the r/m8 form with an
             * 8-bit immediate; 0x81 is the r/m32 form with a 32-bit
             * immediate.  Which one is wanted follows from the
             * mnemonic itself: the byte forms are the even opcodes
             * (0x38 CMPB), the long forms the odd ones (0x39 CMPL).
             * A comparison against 0 in a loop condition is the most
             * common instruction in any C program, so getting this
             * wrong breaks every while and for.
             */
            if (is_memory(&ap[1])) {
                int slash = group1_slash(opcode);
                int wide = (opcode & 1);

                outb(wide ? 0x81 : 0x80);
                encodearg(slash, &ap[1]);
                if (!wide) {
                    outb(imm & 0xFF);
                } else if (wordmode) {
                    outimm_word(imm);
                } else {
                    immpos = dotp->e_xvalue;
                    if (ap[0].a_xp && passno == 2) {
                        struct exp xcpy;
                        bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                        outl(xcpy.e_xvalue);
                        makreloc(&xcpy, immpos, TYPL);
                    } else {
                        outl(imm);
                    }
                }
                return;
            }

            /* ALU $imm, reg → 0x81(imm32) — always use full form for pass consistency */
            if (ap[1].a_atype == AREG) {
                int slash = group1_slash(opcode);
                outb(0x81);
                emit_modrm(3, slash, getreg(ap[1].a_areg1));
                                immpos = dotp->e_xvalue;
                /*
                 *	A 16-bit immediate is decided by the encoding, not
                 *	by the pass: check wordmode before the pass-2-only
                 *	relocation branch, or pass 1 emits two bytes and
                 *	pass 2 four and every label after it shifts.
                 */
                if (wordmode) {
                	outimm_word(imm);
                } else if (ap[0].a_xp && passno == 2) {
                	struct exp xcpy;
                	bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                	outl(xcpy.e_xvalue);
                	makreloc(&xcpy, immpos, TYPL);
                } else {
                	outl(imm);
                }
                return;
            }

            /* ALU $imm, mem → 0x81(imm32) — always use full form for pass consistency */
            if (is_memory(&ap[1])) {
                int slash = group1_slash(opcode);
                outb(0x81);
                encodearg(slash, &ap[1]);
                                immpos = dotp->e_xvalue;
                /*
                 *	A 16-bit immediate is decided by the encoding, not
                 *	by the pass: check wordmode before the pass-2-only
                 *	relocation branch, or pass 1 emits two bytes and
                 *	pass 2 four and every label after it shifts.
                 */
                if (wordmode) {
                	outimm_word(imm);
                } else if (ap[0].a_xp && passno == 2) {
                	struct exp xcpy;
                	bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                	outl(xcpy.e_xvalue);
                	makreloc(&xcpy, immpos, TYPL);
                } else {
                	outl(imm);
                }
                return;
            }
        }

        /*
         * IMUL 2-operand (0x0F AF): reg=dst, r/m=src.  No D-bit.
         */
        if (opcode == 0xED) {
            /*
             * IMUL has no 0F AF form with an immediate source; the
             * three-operand encoding is 0x69 /r id, and "imull $k,%r"
             * is its two-operand spelling with dst == src.
             */
            if (ap[0].a_atype == AIMM && ap[1].a_atype == AREG) {
                int r = getreg(ap[1].a_areg1);
                outb(0x69);
                emit_modrm(3, r, r);
                immpos = dotp->e_xvalue;
                if (ap[0].a_xp && passno == 2) {
                    struct exp xcpy;
                    bcopy(ap[0].a_xp, &xcpy, sizeof(struct exp));
                    outl(xcpy.e_xvalue);
                    makreloc(&xcpy, immpos, TYPL);
                } else {
                    outl(imm_long(&ap[0]));
                }
                return;
            }
            /*
             *  The two-operand form is "imul r/m, reg": the
             *  *destination* must be a register.  "imull _b,_c" is a
             *  memory destination, and there is no encoding for it --
             *  the ModR/M below is built from a register number, so a
             *  memory operand there encodes a different instruction.
             */
            if (ap[1].a_atype != AREG) {
                yyerror("imul destination must be a register");
                return;
            }
            outb(0x0F);
            outb(0xAF);
            encodearg(getreg(ap[1].a_areg1), &ap[0]);
            return;
        }

        /*
         * MOVSX/MOVZX 0xD0-0xD3: sign/zero extend.  No D-bit.
         * 0xD0: MOVSBL (0F BE)  0xD1: MOVSWL (0F BF)
         * 0xD2: MOVZBL (0F B6)  0xD3: MOVZWL (0F B7)
         */
        if (opcode >= 0xD0 && opcode <= 0xD3) {
            static u_char movx_op[] = { 0xBE, 0xBF, 0xB6, 0xB7 };

            /*
             *	MOVSX and MOVZX have no memory destination: the
             *	destination is always a register, because the point of
             *	the instruction is to widen into somewhere wider.
             *
             *	Encoding this without checking took a_areg1 -- the base
             *	register of the *source* addressing mode when the
             *	destination was memory -- and wrote it into the ModR/M
             *	reg field.  So "movsbl (%eax),-16(%ebp)" assembled as
             *	"movsbl (%eax),%ebp": a legal instruction that does not
             *	do what was asked, with the destination never stored.
             *	Every "int = char" in the kernel went through this.
             */
            if (ap[1].a_atype != AREG) {
                yyerror("movsx/movzx destination must be a register");
                return;
            }
            outb(0x0F);
            outb(movx_op[opcode - 0xD0]);
            encodearg(getreg(ap[1].a_areg1), &ap[0]);
            return;
        }

        /*
         * BSF/BSR 0xD8-0xD9: bit scan.  No D-bit.
         * 0xD8: BSF (0F BC)  0xD9: BSR (0F BD)
         */
        if (opcode >= 0xD8 && opcode <= 0xD9) {
            static u_char bitscan_op[] = { 0xBC, 0xBD };
            /* Same constraint: BSF/BSR write a register. */
            if (ap[1].a_atype != AREG) {
                yyerror("bsf/bsr destination must be a register");
                return;
            }
            outb(0x0F);
            outb(bitscan_op[opcode - 0xD8]);
            encodearg(getreg(ap[1].a_areg1), &ap[0]);
            return;
        }

        /*
         * CMPXCHG 0xDB-0xDC: compare & exchange.  No D-bit.
         * 0xDB: CMPXCHGB (0F B0)  0xDC: CMPXCHGL (0F B1)
         */
        if (opcode == 0xDB || opcode == 0xDC) {
            outb(0x0F);
            outb(opcode == 0xDB ? 0xB0 : 0xB1);
            encodearg(getreg(ap[0].a_areg1), &ap[1]);
            return;
        }

        /*
         * XCHG and TEST: commutative, so either operand may be the
         * register half -- but one of them HAS to be.
         *
         *	Both handlers used to take ap[0] as the register operand
         *	unconditionally:
         *
         *		encodearg(getreg(ap[0].a_areg1), &ap[1]);
         *
         *	and for a memory ap[0] the register field then held its
         *	*base register* rather than a register operand, so the
         *	memory reference was dropped and a register-to-register
         *	instruction came out:
         *
         *		testl 0x1234,%eax   ->  85 c0   (testl %eax,%eax)
         *		xchgl 0x1234,%eax   ->  87 c0   (xchgl %eax,%eax)
         *		xchgb 0x1234,%al    ->  86 c0
         *
         *	The first is a no-op, the second and third exchange a
         *	register with itself.  Silent wrong code, which is the one
         *	class this assembler must not produce.
         *
         *	Commutativity means the operand order does not matter to the
         *	encoding, so the fix is to find the register rather than to
         *	refuse: whichever operand is AREG becomes the reg field and
         *	the other becomes r/m.  Two memory operands have no register
         *	at all and are refused by the caller's memory-to-memory
         *	check before this runs.
         */
        if (opcode == 0x84 || opcode == 0x85 ||
            opcode == 0x86 || opcode == 0x87) {
            struct arg *ro, *mo;

            if (ap[0].a_atype == AREG) {
                ro = &ap[0];
                mo = &ap[1];
            } else if (ap[1].a_atype == AREG) {
                /*
                 * The register is second.  TEST has no D-bit and XCHG is
                 * commutative, so swapping is the whole correction --
                 * but say so rather than leaving it implicit.
                 */
                ro = &ap[1];
                mo = &ap[0];
            } else {
                yyerror("xchg/test need a register operand");
                return;
            }
            /*
             * The short form 90+reg is XCHG with EAX and a register.
             * Only when both operands are registers, and only for the
             * 32-bit form: 90+reg is `xchgl %eax,%r', not a byte xchg.
             */
            if ((opcode == 0x87) && ro->a_atype == AREG &&
                mo->a_atype == AREG) {
                if (getreg(ro->a_areg1) == EAX) {
                    outb(0x90 + getreg(mo->a_areg1));
                    return;
                }
                if (getreg(mo->a_areg1) == EAX) {
                    outb(0x90 + getreg(ro->a_areg1));
                    return;
                }
            }
            outb(opcode);
            encodearg(getreg(ro->a_areg1), mo);
            return;
        }

        /*
         * LEA: reg=dst, r/m=src always — no D-bit.
         * 0x8D is the only opcode; destination is always a register.
         */
        if (opcode == 0x8D) {
            outb(0x8D);
            encodearg(getreg(ap[1].a_areg1), &ap[0]);
            return;
        }

        /*
         * CASE: Register/memory operands — D-bit selection
         *
         * D-bit functions:
         *   D=0 (opcode as-is):  reg field = source,  r/m = destination
         *   D=1 (opcode | 2):    reg field = dest,    r/m = source
         *
         * When source is memory and dest is register, we flip to D=1
         * so that dest (the register) is in the reg field (3 bits only)
         * and source (memory) uses the full r/m encoding.
         */
        use_d1 = is_memory(&ap[0]) && ap[1].a_atype == AREG;

        if (use_d1) {
            outb(opcode | 2);
            encodearg(getreg(ap[1].a_areg1), &ap[0]);
        } else {
            outb(opcode);
            encodearg(getreg(ap[0].a_areg1), &ap[1]);
        }
        return;
    }

    /* Default */
    outb(opcode);
}

/* --- Branch relaxation stubs --- */

/*
 * initijxxx -- start a fresh set of branch statistics.
 *
 *	These two were the reset hooks for the pass-1 decision array that
 *	jump sizing no longer keeps.  They still have a job: the phase
 *	check in jumpcheck() compares the two passes' totals, so the totals
 *	have to be per-run rather than accumulating across runs of a driver
 *	that assembled several files.
 */
initijxxx()
{
    if (passno == 1) {
        jcount[1] = jcount[2] = 0;
        jbytes[1] = jbytes[2] = 0;
    }
}

jxxxfix()
{
    /* pass 2's totals start here; pass 1's are kept for comparison */
    jcount[2] = 0;
    jbytes[2] = 0;
}

/*
 *	.align n	-- align the location counter to a multiple of 2**n.
 *
 *	The argument is an exponent, as in the 4.3BSD assembler, not a byte
 *	count: .align 2 is 4-byte alignment.  This is what code.c and the
 *	syscall stubs expect (.align 1, .align 2).
 *
 *	Only word (4-byte) alignment survives when the loader concatenates
 *	the text and data of several objects -- ld.i386 rounds each object's
 *	segments to sizeof(long) -- so a finer request cannot be honoured
 *	across object boundaries.  MAXALIGN_SHIFT (as.h) is that ceiling, and
 *	anything above it is clamped to it WITH A WARNING that names both the
 *	operand and the byte alignment it asked for:
 *
 *		.align 3 requests 8-byte alignment; i386 a.out supports at
 *		most 4 bytes, using .align 2
 *
 *	Clamped rather than refused, deliberately: inherited 4.3BSD sources
 *	come from the VAX build guest and some of them ask for 8.  Raising
 *	the ceiling is a coordinated a.out ABI change (X86ABI.md), not
 *	something this file can do on its own.
 *
 *	The scanner allocates a scratch symbol for every .align.  It must be
 *	tagged and counted here, or symwrite() writes it out as an empty-name
 *	undefined symbol -- which is what made ld print a spurious
 *	"Undefined:" for every object that contained an .align.
 */
int 
alignmask(xp)
	struct exp *xp;
{
	int	mask;

	if (   ((xp->e_xtype & XTYPE) != XABS)
	    || (xp->e_xvalue < 0)
	    || (xp->e_xvalue > 16)
	    ) {
		yyerror("Illegal `align' argument");
		return(-1);
	}
	if (xp->e_xvalue > MAXALIGN_SHIFT) {
		/*
		 *	The operand is a POWER OF TWO, so `.align 3' asks for
		 *	eight bytes and `.align 2' for four.  The warning says
		 *	both, because a reader told only ".align 3 converted to
		 *	.align 2" has to work out for himself that the request
		 *	was twice what he will get.
		 *
		 *	Warned, not refused: inherited 4.3BSD sources come from
		 *	the VAX build guest and some of them ask for more than
		 *	this toolchain can keep.  Clamping keeps them building.
		 */
		if (passno == 1)
			yywarning(".align %d requests %d-byte alignment; i386 a.out supports at most %d bytes, using .align %d",
			    xp->e_xvalue, 1 << xp->e_xvalue,
			    MAXALIGN, MAXALIGN_SHIFT);
		xp->e_xvalue = MAXALIGN_SHIFT;
	}
	mask = (1 << xp->e_xvalue) - 1;
	return(mask);
}

/*
 *	Record the scratch symbol so that it never reaches the object file.
 */
int
alignsym(sp, mask)
	struct symtab *sp;
	int mask;
{
	if (passno != 1)
		return(0);
	sp->s_tag = JXALIGN;
	sp->s_jxfear = mask;
	sp->s_type = dotp->e_xtype;
	sp->s_index = dotp - usedot;
	sp->s_value = dotp->e_xvalue;
	njxxx++;
	return(0);
}

djalign(xp, sp)
	struct exp *xp;
	struct symtab *sp;
{
	int	mask;

	if ((mask = alignmask(xp)) < 0)
		return;
	flushfield(NBPW/4);
	while (dotp->e_xvalue & mask)
		Outb(0);		/* data padding is zero, not NOP */
	alignsym(sp, mask);
}

jalign(xp, sp)
	struct exp *xp;
	struct symtab *sp;
{
	int	mask;

	if ((mask = alignmask(xp)) < 0)
		return;
	flushfield(NBPW/4);
	while (dotp->e_xvalue & mask)
		Outb(0x90);		/* NOP, so text disassembles sanely */
	alignsym(sp, mask);
}

void
outrb(exp, reloc)
    struct exp *exp;
    int reloc;
{
    flushfield(1);
    if (reloc && exp->e_xvalue != 0) {
        long target = exp->e_xvalue;
        long disp = target - (dotp->e_xvalue);
        outb(disp & 0xFF);
    } else if (reloc) {
        outb(0);
    } else
        outrel(exp, LEN1);
}

/*
 * jumpcheck -- did the two passes size the branches the same way?
 *
 *	The assembler walks the source twice and expects identical output.
 *	A branch emitted short in one pass and near in the other changes
 *	every label after it by a byte or more, and the result is an object
 *	whose jumps land in the wrong place with nothing to show why.  That
 *	was possible before: the decision was remembered in a fixed-size
 *	array, and past the end of it pass 2 quietly chose "near".
 *
 *	Nothing is remembered now, so this compares the totals instead --
 *	how many branches and how many bytes they occupy.  Called from
 *	pass2()'s caller, after the second pass.
 */
jumpcheck()
{

	if (jcount[1] != jcount[2])
		yyerror("phase error: %d branches in pass 1, %d in pass 2",
		    jcount[1], jcount[2]);
	else if (jbytes[1] != jbytes[2])
		yyerror("phase error: branches take %ld bytes in pass 1, %ld in pass 2",
		    jbytes[1], jbytes[2]);
}
