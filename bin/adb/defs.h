/*	defs.h -- adb's common definitions, for this port	*/

/*
 *	4.3BSD's adb defs.h, adapted to i386 and to this port's struct user.
 *
 *	THE ONE STRUCTURAL CHANGE.  Upstream defines the register offsets as
 *	constants such as
 *
 *		#define	PC	(ctob(UPAGES)-2*sizeof(int))
 *
 *	because on the VAX the process's registers live at fixed places in a
 *	u area that is a 16-page block.  This port's u area is one struct user
 *	of a different shape, and its registers are a dense array (pcb_reg[],
 *	machine/reg.h) rather than scattered words.  Writing those offsets as
 *	constants would be re-deriving the layout by hand, and getting it
 *	quietly wrong the first time the struct changed.
 *
 *	So they are COMPUTED at startup from the struct itself:
 *
 *		off_PC = (char *)&u.u_pcb.pcb_reg[PC] - (char *)&u;
 *
 *	An offset computed from the thing it describes cannot drift from it,
 *	which is the property the constants were trying to have.
 */
#include <machine/psl.h>

/*
 *	pcb_reg[] indices, from machine/reg.h, given distinct names.
 *
 *	They cannot keep their own names here.  adb's PC, PS, ESP and EBP are
 *	OFFSETS INTO THE U AREA -- upstream's meaning -- and machine/reg.h's
 *	PC and ESP are INDICES INTO pcb_reg[].  Both are needed and they are
 *	different numbers, so the indices get an R_ prefix and adb's names stay
 *	as 4.3BSD uses them.  Getting this wrong would not fail to compile; it
 *	would read the wrong word of the register block, which is worse.
 */
#define	R_EDI	0
#define	R_ESI	1
#define	R_EBP	2
#define	R_EBX	3
#define	R_EDX	4
#define	R_ECX	5
#define	R_EAX	6
#define	R_PC	7
#define	R_PS	8
#define	R_ESP	9

#include <sys/param.h>
#include <sys/dir.h>
#include <sys/signal.h>	/* NSIG, which struct user needs */
#include <sys/user.h>

#include <ctype.h>
#include <a.out.h>
#include <sys/ptrace.h>

/*
 *	reg.h (through sys/user.h above) defines SP as the esp pcb_reg index.
 *	mac.h wants SP to be a space character, and the port's cpp refuses the
 *	redefinition, so it is dropped first.
 */
#undef	SP
#include "mac.h"
#include "mode.h"
#include "head.h"

/* access modes */
#define	RD	0
#define	WT	1

#define NSP	0
#define	ISP	1
#define	DSP	2
#define STAR	4
#define STARCOM 0200

/* symbol types: one window, so I and D are indistinct, as on the VAX */
#define NSYM	0
#define DSYM	1
#define ISYM	DSYM

#define BKPTSET	1
#define BKPTEXEC 2

#define	MAXOFF	255
#define MAXPOS	80
#define MAXLIN	128
#define EOR	'\n'
#define QUOTE	0200
#define EVEN	-2

/*
 *	The register offsets, computed from the struct at startup (see above).
 */
/*
 *	machine/reg.h arrives through sys/user.h whether or not it is included
 *	here, and it defines PC, PS, ESP and SP as pcb_reg[] INDICES.  adb's
 *	names mean OFFSETS INTO THE U AREA, so the indices are dropped and adb
 *	gets its own meaning back.  Without this the two silently disagree --
 *	and the port's cpp refuses the redefinition, which is the only reason
 *	this was found before it became a wrong register.
 */
#undef	PC
#undef	PS
#undef	ESP

extern	int	off_PC, off_PS, off_ESP, off_EBP, off_EAX;
extern	int	off_EDI, off_ESI, off_EBX, off_EDX, off_ECX;
#define	PC	off_PC
#define	PSL	off_PS
#define	USERPS	off_PS
#define	USERPC	off_PC
#define	ESP	off_ESP
#define	FP	off_EBP
#define	AP	off_EBP
#define	BPT	0xcc		/* int3: a debugger breakpoint */
#define	TBIT	PSL_T
/*
 *	A breakpoint is written into the instruction stream by replacing its
 *	low byte.  4.3BSD uses the VAX's BPT (03); this machine's is int3
 *	(0xcc), and the rest of the word is kept so the original instruction
 *	can be restored.
 */
#define	SETBP(ins)	((int)(((ins) & ~0xFF) | BPT))
#define	FD	0200

/* puns from <sys/ptrace.h> */
#define	CONTIN	PT_CONTINUE
#define	SINGLE	PT_STEP

/* long to ints and back.  This machine is little-endian. */
union {
	INT	I[2];
	L_INT	L;
} itolws;

#define leng(a)		((long)((unsigned)(a)))
#define shorten(a)	((int)(a))
#define itol(a,b)	(itolws.I[0]=(a), itolws.I[1]=(b), itolws.L)

/*
 *	The kernel-debugging flags.
 *
 *	THIS COMMENT USED TO SAY -k DID NOTHING, and it was wrong in a way
 *	worth recording: i386/mem.c HAS provided /dev/mem and /dev/kmem since
 *	the beginning (major 7, minors 0 and 1) and the medium creates both
 *	nodes, so `adb -k /vmunix /dev/mem' was reading real kernel memory all
 *	along.  MEASURED: _boottime read 0x6b15dc29 and _msgbuf read 0x63061,
 *	which is MSG_MAGIC exactly.
 *
 *	kcore stays zero: it means "the core file IS the kernel", and a core
 *	here never contains the kernel.  kernel is the -k flag and it is set.
 */
int	kernel;
int	kcore;

/* result type declarations */
L_INT		inkdot();
POS		get();
POS		chkget();
STRING		exform();
L_INT		round();
BKPTR		scanbkpt();
VOID		fault();

/*
 *	setexit()/reset(): upstream's are VAX assembly that saves r2-r12 and
 *	jumps back.  This port has setjmp/longjmp with the same contract.
 *
 *	setexit() MUST expand to a setjmp in the frame main() will return to.
 *	A call through an intervening function would arm a frame that is dead
 *	by the time longjmp returns into it -- the stale-label hazard this
 *	port has already been bitten by twice.
 */
#include <setjmp.h>
extern	jmp_buf	adbsave;
/*
 *	setexit() must be a macro so that the setjmp lands in main's own
 *	frame.  reset() is a function because every call site in this adb is
 *	`reset()' with no argument -- upstream's value was never used -- and a
 *	function cannot get the frame wrong.
 */
#define	setexit()	setjmp(adbsave)
extern	void	reset();
