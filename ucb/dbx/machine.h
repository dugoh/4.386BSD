#ifndef i386_h
#define i386_h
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

int rloc[] ;
printinst(/* lowaddr, highaddr */);
printninst(/* count, addr */);
Address printdata(/* lowaddr, highaddr, format */);
printndata(/* count, startaddr, format */);
printvalue(/* v, format */);
printerror(/*  */);
printsig(/* signo */);
endprogram(/*  */);
dostep(/* isnext */);
Address nextaddr(/* startaddr, isnext */);
getpcb(/*  */);
copyregs(/* savreg, reg */);
Address vmap(/* addr */);
integer extractField(/* s */);
loophole(/* oldlen, newlen */);
setbp(/* addr */);
boolean isbpinstalled(/* addr */);
unsetbp(/* addr */);
beginproc(/* p, argc */);
integer masterpcbb; public integer slr;
struct pte *sbr;
#endif
