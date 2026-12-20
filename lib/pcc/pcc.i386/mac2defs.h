/*	mac2defs.h — i386 PCC additional machine definitions	*/

/*
 * i386 Registers
 */

/*
 * Scratch registers (caller-save)
 */
#define EAX	0
#define EDX	1
#define ECX	2

/*
 * Saved registers (callee-save)
 */
#define EBX	3
#define ESI	4
#define EDI	5

/*
 * Special purpose registers
 */
#define EBP	6		/* frame pointer */
#define ESP	7		/* stack pointer */

#define FP	EBP		/* frame pointer */
#define SP	ESP		/* stack pointer */

#define TMPREG	EBP		/* reg off which temporaries are referenced */

/*
 * Legacy register names (Tahoe R0-R5 → i386 registers)
 * Tahoe had 6 scratch regs (R0-R5) and 7 saved regs (R6-R12).
 * i386 has 3 scratch (EAX,EDX,ECX) and 3 saved (EBX,ESI,EDI).
 * We map R0-R5 directly so the Tahoe .c files compile as-is.
 */
#define R0	EAX
#define R1	EDX
#define R2	ECX
#define R3	EBX
#define R4	ESI
#define R5	EDI

/*
 * The i386 has only one register class (A regs).
 * No separate B register class like Tahoe.
 *
 * R2REGS is ON, as it is for vax and tahoe (both write "#define R2REGS 1").
 * The two-index path emits "l^sym[%idx]", meaning "scale the index by the
 * element size".  This assembler does not implement that prefix and drops
 * it, so the index goes in unscaled -- see CCOMPILER.md section 9a, which
 * is where that family lives.  Leaving it undefined is not the answer either:
 * the
 * ordinary path then computes the scaled index into %eax and loads the
 * value into %eax too, so "arr[i] = value" stores through a pointer built
 * out of the value.  Turned on because that one corrupts memory silently;
 * the other just computes the wrong element.
 */
#define	R2REGS	1		/* permit double indexing */

extern	int fregs;
extern	int maxargs;

/*
 * Byte offset within a register word (for bitfield operations).
 */
#define BYTEOFF(x)	((x)&03)
#define wdal(k)		(BYTEOFF(k)==0)		/* word align */
#define BITOOR(x)	((x)>>3)		/* bit offset to oreg offset */

/*
 * Macros for store() — argument handling.
 */
#define STOARG(p)
#define STOFARG(p)
#define STOSTARG(p)

/*
 * Frequently-called routines as macros.
 *
 * szty(t): number of register slots needed for type t.
 *   floats/doubles take 1 x87 register slot, not integer registers.
 *   All other types take 1 integer register.
 */
#define	szty(t)	((t) == DOUBLE || (t) == FLOAT ? 1 : 1)

/*
 * shltype: can this node shape be used as the left operand of a shift?
 */
#define	shltype(o, p) \
	((o) == REG || (o) == NAME || (o) == ICON || \
	 (o) == OREG || ((o) == UNARY MUL && shumul((p)->in.left)))

#define	ncopy(q, p)	((q)->in = (p)->in)

/*
 * SIREG: special shape for indexed OREG (base + index*scale).
 * Used by the tree matcher to recognize complex addressing modes.
 */
#define	SIREG		(SPECIAL|7)
int	special();

/*
 * Optimizer hook.
 */
int	optim2();

/*
 * callchk: check for function call argument evaluation.
 */
#define callchk(p)	if ((p)->in.op != FORTCALL) allchk()
