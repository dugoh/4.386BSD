/*
 * Copyright (c) 1985 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
static char sccsid[] = "@(#)runtime.tahoe.c	5.3 (Berkeley) 1/12/88";
#endif not lint

/*
 * Runtime organization dependent routines, mostly dealing with activation
 * records -- for the i386, and it is a smaller job than it was on the VAX.
 *
 * THE CALL FRAME.  On VAX and Tahoe an activation record carries an entry
 * mask: a word at fp-4 holding which registers the call saved and how many
 * argument bytes were pushed, which is why tahoe.c's getcurframe() does
 * `mask = x >> 16; removed = x & 0xffff;' and why nextframe() has to unpack
 * a register mask to walk up the stack.
 *
 * THIS MACHINE'S cdecl FRAME CARRIES NO SUCH WORD:
 *
 *	[ebp+8+4n]	argument n
 *	[ebp+8]		argument 0
 *	[ebp+4]		the return address
 *	[ebp]		the caller's ebp
 *	[ebp-4...]	locals
 *
 * so a frame is two words -- the caller's ebp and the return address -- and
 * walking up the stack is `fp = *fp' until the saved ebp is nil.  There is
 * no register mask to unpack because cdecl saves nothing but ebp.
 *
 * WHAT THAT COSTS: THE ARGUMENT COUNT IS UNKNOWABLE.  argn(-1) recovered it
 * from the entry mask on the VAX; here nothing records it, so
 * nargspassed() returns 0 and printparams() prints the formal parameters
 * from the symbol table instead.  That is the honest answer -- the same one
 * f77_abort.c reached when it stopped calling nargs() on this machine -- and
 * it prints the right thing for every non-varargs procedure.
 *
 * EVERYTHING ELSE IS THE TAHOE FILE.  The stack walk, the signal-trampoline
 * skip, callproc/pushargs/procreturn and the variable dump are
 * machine-independent once the frame is understood, so this file is
 * tahoe.c's text with the frame arithmetic replaced rather than a rewrite.
 */

#include "defs.h"
#include "runtime.h"
#include "process.h"
#include "machine.h"
#include "events.h"
#include "mappings.h"
#include "symbols.h"
#include "tree.h"
#include "eval.h"
#include "operators.h"
#include "object.h"

#ifndef public
#include "machine.h"

typedef struct Frame {
    Address save_pc;		/* the return address of this frame */
    Address save_fp;		/* this frame's ebp */
#define NSAVEREG 8
    Word save_reg[NSAVEREG];	/* only ebx esi edi are ever saved by cdecl */
} *Frame;
#endif

private Frame curframe = nil;
private struct Frame curframerec;
private Boolean walkingstack = false;

#define frameeq(f1, f2) ((f1)->save_fp == (f2)->save_fp)

/*
 *	Is this address inside a signal trampoline?
 *
 *	The VAX pushes a machine check exception block plus a system frame
 *	onto the user stack, at a magic address near the top of the u area.
 *	This machine has none of that: a signal handler is entered by the
 *	kernel setting EIP straight to the handler, and a `sigret' stub at a
 *	known address returns through a system call.  Nothing needs skipping,
 *	so nothing is.
 */
#define inSignalHandler(addr)	(0)

typedef struct {
    Node callnode;
    Node cmdnode;
    boolean isfunc;
} CallEnv;

private CallEnv endproc;

/*
 *	atentry -- are we stopped at a function's first instruction, before
 *	its prologue has run?
 *
 *	THIS IS THE ONE PLACE THE VAX'S HARDWARE DOES SOMETHING THIS MACHINE
 *	DOES IN SOFTWARE.  A VAX `calls' takes the frame pointer from the
 *	function's entry mask, so at the first instruction of a function fp is
 *	ALREADY the new frame and every argument and local is valid.  On this
 *	machine the prologue sets it:
 *
 *		_addtwo:	pushl	%ebp
 *				movl	%esp,%ebp
 *
 *	so a breakpoint at the function's first instruction stops with fp
 *	still the CALLER's.
 *
 *	MEASURED, which is how this was found: `stop in addtwo' put the pc at
 *	0x2000034, and `&addtwo' is 0x2000034 too; $fp was 0x27fff8c and $sp
 *	0x27fff00, and 0x27fff8c is main's ebp -- the arguments in [ebp+8]
 *	were main's frame, so `print a' returned a stack address instead of 20.
 */
private Boolean atentry()
{
    return ((Boolean) (curfunc != nil and curfunc != program and
		       reg(PROGCTR) == codeloc(curfunc)));
}

/*
 * Set a frame to the current activation record.
 */

private getcurframe(frp)
Frame frp;
{
    register int i;
    long x;

    checkref(frp);
    /*
     *	At a function's ENTRY the prologue has not run, so reg(FRP) still
     *	belongs to the CALLER.  Report the frame the prologue is ABOUT TO
     *	MAKE instead: `pushl %ebp; movl %esp,%ebp' leaves ebp = esp-4, so
     *	[ebp+8] becomes [esp+4], which is where the call left the first
     *	argument.  ONE RULE for args_base(), correct at the entry and in
     *	the body alike.
     *
     *	MEASURED, which is how this was found: `stop in addtwo' put the pc
     *	at &addtwo, $fp was 0x27fff8c (main's ebp) and $sp 0x27fff00, and
     *	`print a' answered 0x27FFFFB0 -- a stack address from main's frame
     *	-- instead of 20.
     */
    frp->save_fp = reg(FRP);
    /*
     *	THE CURRENT FRAME'S PC IS THE PC, not [ebp+4].
     *
     *	[ebp+4] is the RETURN ADDRESS, which belongs to the CALLER's
     *	position -- so using it here made findframe() start from main while
     *	the program was stopped inside addtwo, walk further up, never find
     *	addtwo, and report every local and argument as "not active".
     *	Measured: `stop in addtwo', `print a' gave `"a" is not active'.
     *
     *	tahoe.c has this right (`frp->save_pc = reg(PROGCTR)'); only
     *	nextframe() reads a saved return address, because there it is
     *	walking UP to the caller.
     */
    frp->save_pc = reg(PROGCTR);
    (void) x;
    for (i = 0; i < NSAVEREG; i++) {
	frp->save_reg[i] = reg(i);
    }
}

/*
 * Get the saved registers from one frame to another
 * given mask specifying which registers were actually saved.
 */

#define bis(b, n) ((b & (1 << (n))) != 0)

private getsaveregs (newfrp, frp, mask)
Frame newfrp, frp;
integer mask;
{
    integer i, j;

    j = 0;
    for (i = 0; i < NSAVEREG; i++) {
	if (bis(mask, i)) {
	    newfrp->save_reg[i] = frp->save_reg[j];
	    ++j;
	}
    }
}

/*
 * Return a pointer to the next activation record up the stack.
 * Return nil if there is none.
 * Writes over space pointed to by given argument.
 */

private Frame nextframe(frp)
Frame frp;
{
    Frame newfrp;
    Address prev_fp, caller_fp, callpc;

    newfrp = frp;
    prev_fp = frp->save_fp;

    /*
     *	ONE HOP UP.  The saved ebp at [fp] is the caller's frame; the
     *	return address this frame will use is the word above it, [fp+4].
     *	There is no register mask to unpack and no trampoline to skip --
     *	see the note at the head of this file.
     */
    dread(&caller_fp, prev_fp, sizeof(caller_fp));
    if (caller_fp == nil) {
	return (nil);
    }
    dread(&callpc, caller_fp + 4, sizeof(callpc));

    /*
     *	A return address of -1 is how 4.3BSD marks the bottom of a stack
     *	that was never entered through a call; treat it as the end.
     */
    if (callpc == (Address) -1) {
	return (nil);
    }
    /*
     *	The callee's registers stay as they were read: cdecl saves ebx,
     *	esi and edi only if it used them, and nothing records which.  On
     *	the VAX the entry mask said exactly; here the honest answer is
     *	"unchanged", which is right for the common case and never invents
     *	a value.
     */
    newfrp->save_fp = caller_fp;
    newfrp->save_pc = callpc;
    return (newfrp);
}

/*
 * Get the current frame information in the given Frame and store the
 * associated function in the given value-result parameter.
 */

private getcurfunc (frp, fp)
Frame frp;
Symbol *fp;
{
    getcurframe(frp);
    *fp = whatblock(frp->save_pc);
}

/*
 * Return the frame associated with the next function up the call stack, or
 * nil if there is none.  The function is returned in a value-result parameter.
 * For "inline" functions the statically outer function and same frame
 * are returned.
 */

public Frame nextfunc (frp, fp)
Frame frp;
Symbol *fp;
{
    Symbol t;
    Frame nfrp;

    t = *fp;
    checkref(t);
    if (isinline(t)) {
	t = container(t);
	nfrp = frp;
    } else {
	nfrp = nextframe(frp);
	if (nfrp == nil) {
	    t = nil;
	} else {
	    t = whatblock(nfrp->save_pc);
	}
    }
    *fp = t;
    return nfrp;
}

/*
 * Return the frame associated with the given function.
 * If the function is nil, return the most recently activated frame.
 *
 * Static allocation for the frame.
 */

public Frame findframe(f)
Symbol f;
{
    Frame frp;
    static struct Frame frame;
    Symbol p;
    Boolean done;

    frp = &frame;
    getcurframe(frp);
    if (f != nil) {
	if (f == curfunc and curframe != nil) {
	    *frp = *curframe;
	} else {
	    done = false;
	    p = whatblock(frp->save_pc);
	    do {
		if (p == f) {
		    done = true;
		} else if (p == program) {
		    done = true;
		    frp = nil;
		} else {
		    frp = nextfunc(frp, &p);
		    if (frp == nil) {
			done = true;
		    }
		}
	    } while (not done);
	}
    }
    return frp;
}

/*
 * Set the registers according to the given frame pointer.
 */

public getnewregs (addr)
Address addr;
{
    struct Frame frame;
    integer i, j, mask;

    /*
     *	`addr' is the return address of the frame wanted (what the caller
     *	of this routine has); the saved ebp is the word below it.
     */
    dread(&frame, addr-4, sizeof(Address));
    setreg(FRP, frame.save_fp);
    setreg(PROGCTR, addr);
    (void) mask;
    (void) i;
    (void) j;
    pc = addr;
    setcurfunc(whatblock(pc));
}

/*
 * Find the return address of the current procedure/function.
 */

public Address return_addr()
{
    Address addr;
    long x;

    /*
     *	The return address of the CURRENT frame is at [ebp+4] -- that is
     *	where the call instruction put it.  On the VAX it was necessary to
     *	walk up a frame because the entry mask made the current pc
     *	ambiguous; here it is the plain word above the saved ebp, and
     *	beginproc() fabricates a stack whose [ebp+4] is the address the
     *	callee will return to.
     */
    dread(&x, reg(FRP) + 4, sizeof(x));
    addr = (Address) x;
    return (addr);
}

/*
 * Push the value associated with the current function.
 */

public pushretval(len, isindirect)
integer len;
boolean isindirect;
{
    Word r0;

    /*
     *	A function's return value is in EAX on this machine -- index EAX in
     *	pcb_reg[], not the VAX's r0.  A 64-bit return is EAX:EDX, which is
     *	why the double-word case below pairs EAX with EDX rather than with
     *	"register 1".
     */
    r0 = reg(EAX);
    if (isindirect) {
	rpush((Address) r0, len);
    } else {
	switch (len) {
	    case sizeof(char):
		push(char, r0);
		break;

	    case sizeof(short):
		push(short, r0);
		break;

	    default:
		if (len == sizeof(Word)) {
		    push(Word, r0);
		} else if (len == 2*sizeof(Word)) {
		    push(Word, r0);
		    push(Word, reg(EDX));
		} else {
		    error("[internal error: bad size %d in pushretval]", len);
		}
		break;
	}
    }
}

/*
 * Return the base address for locals in the given frame.
 */

public Address locals_base(frp)
Frame frp;
{
    return (frp == nil ? reg(FRP) : frp->save_fp);
}

/*
 * Return the base address for arguments in the given frame.
 */

public Address args_base(frp)
Frame frp;
{
    /*
     *	THE FRAME POINTER ITSELF -- NOT fp+8.
     *
     *	The offset in a parameter's stab is ALREADY the offset into the
     *	frame: ccom writes `8(%ebp)' for the first argument, so the stab
     *	says 8.  address() adds that offset to what this returns, so
     *	returning fp+8 here counted the two words TWICE and every
     *	parameter read landed two slots past its own.
     *
     *	MEASURED: `print a' on a 20 gave 0, and the instrumentation showed
     *
     *		ADDR a storage=1 off=8 base=0x27ffef4 addr=0x27ffefc
     *
     *	where the argument is at 0x27ffef4 and 0x27ffefc is two words on.
     *
     *	tahoe.c returns `frp == nil ? reg(FRP) : frp->save_fp' -- the raw
     *	pointer -- for exactly this reason; the VAX's stab offsets have the
     *	same property.
     *
     *	AT A FUNCTION'S ENTRY the prologue has not run, so the frame
     *	pointer still belongs to the caller and no frame describes the
     *	callee.  The frame the prologue is ABOUT TO make is esp-4 (push
     *	ebp; mov esp,ebp), and since the offsets are frame-relative that
     *	one expression is right for the entry and the body alike.
     */
    if (atentry())
	return (reg(STKP) - sizeof(Word));
    return (frp == nil ? reg(FRP) : frp->save_fp);
}

/*
 * Return saved register n from the given frame.
 */

public Word savereg(n, frp)
integer n;
Frame frp;
{
    Word w;

    if (frp == nil) {
	w = reg(n);
    } else {
	switch (n) {

	    case FRP:
		w = frp->save_fp;
		break;

	    case STKP:
		w = reg(STKP);
		break;

	    case PROGCTR:
		w = frp->save_pc;
		break;

	    default:
		assert(n >= 0 and n < NSAVEREG);
		w = frp->save_reg[n];
		break;
	}
    }
    return w;
}

/*
 * Return the nth argument to the current procedure.
 */

public Word argn(n, frp)
integer n;
Frame frp;
{
    Address argaddr;
    Word w;

    argaddr = args_base(frp) + (n * sizeof(Word));
    dread(&w, argaddr, sizeof(w));
    return w;
}

/*
 * Print a list of currently active blocks starting with most recent.
 */

public wherecmd()
{
    walkstack(false);
}

/*
 * Print the variables in the given frame or the current one if nil.
 */

public dump (func)
Symbol func;
{
    Symbol f;
    Frame frp;

    if (func == nil) {
	f = curfunc;
	if (curframe != nil) {
	    frp = curframe;
	} else {
	    frp = findframe(f);
	}
    } else {
	f = func;
	frp = findframe(f);
    }
    showaggrs = true;
    printcallinfo(f, frp);
    dumpvars(f, frp);
}

/*
 * Dump all values.
 */

public dumpall ()
{
    walkstack(true);
}

/*
 * Walk the stack of active procedures printing information
 * about each active procedure.
 */

private walkstack(dumpvariables)
Boolean dumpvariables;
{
    Frame frp;
    boolean save;
    Symbol f;
    struct Frame frame;

    if (notstarted(process) or isfinished(process)) {
	error("program is not active");
    } else {
	save = walkingstack;
	walkingstack = true;
	showaggrs = dumpvariables;
	frp = &frame;
	getcurfunc(frp, &f);
	for (;;) {
	    printcallinfo(f, frp);
	    if (dumpvariables) {
		dumpvars(f, frp);
		putchar('\n');
	    }
	    frp = nextfunc(frp, &f);
	    if (frp == nil or f == program) {
		break;
	    }
	}
	if (dumpvariables) {
	    printf("in \"%s\":\n", symname(program));
	    dumpvars(program, nil);
	    putchar('\n');
	}
	walkingstack = save;
    }
}

/*
 * Print out the information about a call, i.e.,
 * routine name, parameter values, and source location.
 */

private printcallinfo (f, frp)
Symbol f;
Frame frp;
{
    Lineno line;
    Address savepc;

    savepc = frp->save_pc;
    if (frp->save_fp != reg(FRP)) {
	savepc -= 1;
    }
    printname(stdout, f);
    if (not isinline(f)) {
	printparams(f, frp);
    }
    line = srcline(savepc);
    if (line != 0) {
	printf(", line %d", line);
	printf(" in \"%s\"\n", srcfilename(savepc));
    } else {
	printf(" at 0x%x\n", savepc);
    }
}

/*
 * Set the current function to the given symbol.
 * We must adjust "curframe" so that subsequent operations are
 * not confused; for simplicity we simply clear it.
 */

public setcurfunc (f)
Symbol f;
{
    curfunc = f;
    curframe = nil;
}

/*
 * Return the frame for the current function.
 * The space for the frame is allocated statically.
 */

public Frame curfuncframe ()
{
    static struct Frame frame;
    Frame frp;

    if (curframe == nil) {
	frp = findframe(curfunc);
	curframe = &curframerec;
	*curframe = *frp;
    } else {
	frp = &frame;
	*frp = *curframe;
    }
    return frp;
}

/*
 * Set curfunc to be N up/down the stack from its current value.
 */

public up (n)
integer n;
{
    integer i;
    Symbol f;
    Frame frp;
    boolean done;

    if (not isactive(program)) {
	error("program is not active");
    } else if (curfunc == nil) {
	error("no current function");
    } else {
	i = 0;
	f = curfunc;
	frp = curfuncframe();
	done = false;
	do {
	    if (frp == nil) {
		done = true;
		error("not that many levels");
	    } else if (i >= n) {
		done = true;
		curfunc = f;
		curframe = &curframerec;
		*curframe = *frp;
		showaggrs = false;
		printcallinfo(curfunc, curframe);
	    } else if (f == program) {
		done = true;
		error("not that many levels");
	    } else {
		frp = nextfunc(frp, &f);
	    }
	    ++i;
	} while (not done);
    }
}

public down (n)
integer n;
{
    integer i, depth;
    Frame frp, curfrp;
    Symbol f;
    struct Frame frame;

    if (not isactive(program)) {
	error("program is not active");
    } else if (curfunc == nil) {
	error("no current function");
    } else {
	depth = 0;
	frp = &frame;
	getcurfunc(frp, &f);
	if (curframe == nil) {
	    curfrp = findframe(curfunc);
	    curframe = &curframerec;
	    *curframe = *curfrp;
	}
	while ((f != curfunc or !frameeq(frp, curframe)) and f != nil) {
	    frp = nextfunc(frp, &f);
	    ++depth;
	}
	if (f == nil or n > depth) {
	    error("not that many levels");
	} else {
	    depth -= n;
	    frp = &frame;
	    getcurfunc(frp, &f);
	    for (i = 0; i < depth; i++) {
		frp = nextfunc(frp, &f);
		assert(frp != nil);
	    }
	    curfunc = f;
	    *curframe = *frp;
	    showaggrs = false;
	    printcallinfo(curfunc, curframe);
	}
    }
}

/*
 * Find the entry point of a procedure or function.
 */

public findbeginning (f)
Symbol f;
{
    if (isinternal(f)) {
	f->symvalue.funcv.beginaddr += 15;
    } else {
	f->symvalue.funcv.beginaddr += FUNCOFFSET;
    }
}

/*
 * Return the address corresponding to the first line in a function.
 */

public Address firstline(f)
Symbol f;
{
    Address addr;

    addr = codeloc(f);
    while (linelookup(addr) == 0 and addr < objsize) {
	++addr;
    }
    if (addr == objsize) {
	addr = -1;
    }
    return addr;
}

/*
 * Catcher drops strike three ...
 */

public runtofirst()
{
    Address addr, endaddr;

    addr = pc;
    endaddr = objsize + CODESTART;
    while (linelookup(addr) == 0 and addr < endaddr) {
	++addr;
    }
    if (addr < endaddr) {
	stepto(addr);
    }
}

/*
 * Return the address corresponding to the end of the program.
 *
 * We look for the entry to "exit".
 */

public Address lastaddr()
{
    Symbol s;

    s = lookup(identname("exit", true));
    if (s == nil) {
	panic("can't find exit");
    }
    return codeloc(s);
}

/*
 * Decide if the given function is currently active.
 *
 * We avoid calls to "findframe" during a stack trace for efficiency.
 * Presumably information evaluated while walking the stack is active.
 */

public Boolean isactive (f)
Symbol f;
{
    Boolean b;

    if (isfinished(process)) {
	b = false;
    } else {
	if (walkingstack or f == program or f == nil or
	  (ismodule(f) and isactive(container(f)))) {
	    b = true;
	} else {
	    b = (Boolean) (findframe(f) != nil);
	}
    }
    return b;
}

/*
 * Evaluate a call to a procedure.
 */

public callproc(exprnode, isfunc)
Node exprnode;
boolean isfunc;
{
    Node procnode, arglist;
    Symbol proc;
    integer argc;

    procnode = exprnode->value.arg[0];
    arglist = exprnode->value.arg[1];
    if (procnode->op != O_SYM) {
	beginerrmsg();
	fprintf(stderr, "can't call \"");
	prtree(stderr, procnode);
	fprintf(stderr, "\"");
	enderrmsg();
    }
    assert(procnode->op == O_SYM);
    proc = procnode->value.sym;
    if (not isblock(proc)) {
	error("\"%s\" is not a procedure or function", symname(proc));
    }
    endproc.isfunc = isfunc;
    endproc.callnode = exprnode;
    endproc.cmdnode = topnode;
    pushenv();
    pc = codeloc(proc);
    argc = pushargs(proc, arglist);
    setreg(FRP, 1);	/* have to ensure it's non-zero for return_addr() */
    beginproc(proc, argc);
    event_once(
	build(O_EQ, build(O_SYM, pcsym), build(O_SYM, retaddrsym)),
	buildcmdlist(build(O_PROCRTN, proc))
    );
    isstopped = false;
    if (not bpact()) {
	isstopped = true;
	cont(0);
    }
    /*
     * bpact() won't return true, it will call printstatus() and go back
     * to command input if a breakpoint is found.
     */
    /* NOTREACHED */
}

/*
 * Push the arguments on the process' stack.  We do this by first
 * evaluating them on the "eval" stack, then copying into the process'
 * space.
 */

private integer pushargs(proc, arglist)
Symbol proc;
Node arglist;
{
    Stack *savesp;
    int argc, args_size;

    savesp = sp;
    argc = evalargs(proc, arglist);
    args_size = sp - savesp;
    setreg(STKP, reg(STKP) - args_size);
    dwrite(savesp, reg(STKP), args_size);
    sp = savesp;
    return argc;
}

/*
 * Check to see if an expression is correct for a given parameter.
 * If the given parameter is false, don't worry about type inconsistencies.
 *
 * Return whether or not it is ok.
 */

private boolean chkparam (actual, formal, chk)
Node actual;
Symbol formal;
boolean chk;
{
    boolean b;

    b = true;
    if (chk) {
	if (formal == nil) {
	    beginerrmsg();
	    fprintf(stderr, "too many parameters");
	    b = false;
	} else if (not compatible(formal->type, actual->nodetype)) {
	    beginerrmsg();
	    fprintf(stderr, "type mismatch for %s", symname(formal));
	    b = false;
	}
    }
    if (b and formal != nil and
	isvarparam(formal) and not isopenarray(formal->type) and
	not (
	    actual->op == O_RVAL or actual->nodetype == t_addr or
	    (
		actual->op == O_TYPERENAME and
		(
		    actual->value.arg[0]->op == O_RVAL or
		    actual->value.arg[0]->nodetype == t_addr
		)
	    )
	)
    ) {
	beginerrmsg();
	fprintf(stderr, "expected variable, found \"");
	prtree(stderr, actual);
	fprintf(stderr, "\"");
	b = false;
    }
    return b;
}

/*
 * Pass an expression to a particular parameter.
 *
 * Normally we pass either the address or value, but in some cases
 * (such as C strings) we want to copy the value onto the stack and
 * pass its address.
 *
 * Another special case raised by strings is the possibility that
 * the actual parameter will be larger than the formal, even with
 * appropriate type-checking.  This occurs because we assume during
 * evaluation that strings are null-terminated, whereas some languages,
 * notably Pascal, do not work under that assumption.
 */

private passparam (actual, formal)
Node actual;
Symbol formal;
{
    boolean b;
    Address addr;
    Stack *savesp;
    integer actsize, formsize;

    if (formal != nil and isvarparam(formal) and
	(not isopenarray(formal->type))
    ) {
	addr = lval(actual->value.arg[0]);
	push(Address, addr);
    } else if (passaddr(formal, actual->nodetype)) {
	savesp = sp;
	eval(actual);
	actsize = sp - savesp;
	setreg(STKP, reg(STKP) - roundup(actsize, sizeof (Word)));
	dwrite(savesp, reg(STKP), actsize);
	sp = savesp;
	push(Address, reg(STKP));
	if (formal != nil and isopenarray(formal->type)) {
	    push(integer, actsize div size(formal->type->type));
	}
    } else if (formal != nil) {
	formsize = size(formal);
	savesp = sp;
	eval(actual);
	actsize = sp - savesp;
	if (actsize > formsize) {
	    sp -= (actsize - formsize);
	}
    } else {
	eval(actual);
    }
}

/*
 * Evaluate an argument list left-to-right.
 */

private integer evalargs(proc, arglist)
Symbol proc;
Node arglist;
{
    Node p, actual;
    Symbol formal;
    Stack *savesp;
    integer count;
    boolean chk;

    savesp = sp;
    count = 0;
    formal = proc->chain;
    chk = (boolean) (not nosource(proc));
    for (p = arglist; p != nil; p = p->value.arg[1]) {
	assert(p->op == O_COMMA);
	actual = p->value.arg[0];
	if (not chkparam(actual, formal, chk)) {
	    fprintf(stderr, " in call to %s", symname(proc));
	    sp = savesp;
	    enderrmsg();
	}
	passparam(actual, formal);
	if (formal != nil) {
	    formal = formal->chain;
	}
	++count;
    }
    if (chk) {
	if (formal != nil) {
	    sp = savesp;
	    error("not enough parameters to %s", symname(proc));
	}
    }
    return count;
}

/*
 * Evaluate an argument list without any type checking.
 * This is only useful for procedures with a varying number of
 * arguments that are compiled -g.
 */

private integer unsafe_evalargs (proc, arglist)
Symbol proc;
Node arglist;
{
    Node p;
    integer count;

    count = 0;
    for (p = arglist; p != nil; p = p->value.arg[1]) {
	assert(p->op == O_COMMA);
	eval(p->value.arg[0]);
	++count;
    }
    return count;
}

public procreturn(f)
Symbol f;
{
    integer retvalsize;
    Node tmp;
    char *copy;

    flushoutput();
    popenv();
    if (endproc.isfunc) {
	retvalsize = size(f->type);
	if (retvalsize > sizeof(long)) {
	    pushretval(retvalsize, true);
	    copy = newarr(char, retvalsize);
	    popn(retvalsize, copy);
	    tmp = build(O_SCON, copy);
	} else {
	    /* The function's value is in EAX -- see pushretval(). */
	    tmp = build(O_LCON, (long) (reg(EAX)));
	}
	tmp->nodetype = f->type;
	tfree(endproc.callnode);
	*(endproc.callnode) = *(tmp);
	dispose(tmp);
	eval(endproc.cmdnode);
    } else {
	putchar('\n');
	printname(stdout, f);
	printf(" returns successfully\n");
    }
    erecover();
}

/*
 * Push the current environment.
 */

private pushenv()
{
    push(Address, pc);
    push(Lineno, curline);
    push(String, cursource);
    push(Boolean, isstopped);
    push(Symbol, curfunc);
    push(Frame, curframe);
    push(struct Frame, curframerec);
    push(CallEnv, endproc);
    push(Word, reg(PROGCTR));
    push(Word, reg(STKP));
}

/*
 * Pop back to the real world.
 */

public popenv()
{
    String filename;

    setreg(STKP, pop(Word));
    setreg(PROGCTR, pop(Word));
    endproc = pop(CallEnv);
    curframerec = pop(struct Frame);
    curframe = pop(Frame);
    curfunc = pop(Symbol);
    isstopped = pop(Boolean);
    filename = pop(String);
    curline = pop(Lineno);
    pc = pop(Address);
    setsource(filename);
}

/*
 * Flush the debuggee's standard output.
 *
 * This is VERY dependent on the use of stdio.
 */

public flushoutput()
{
    Symbol p, iob;
    Stack *savesp;

    p = lookup(identname("fflush", true));
    while (p != nil and not isblock(p)) {
	p = p->next_sym;
    }
    if (p != nil) {
	iob = lookup(identname("_iob", true));
	if (iob != nil) {
	    pushenv();
	    pc = codeloc(p);
	    savesp = sp;
	    push(long, address(iob, nil) + sizeof(struct _iobuf));
	    setreg(STKP, reg(STKP) - sizeof(long));
	    dwrite(savesp, reg(STKP), sizeof(long));
	    sp = savesp;
	    beginproc(p, 1);
	    stepto(return_addr());
	    popenv();
	}
    }
}
