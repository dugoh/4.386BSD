/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)trap.c	7.4 (Berkeley) 9/15/02
 */

/*
 * trap.c -- traps and interrupts, after vax/trap.c.
 *
 * 4.3BSD's VAX trap() is called from locore with the interrupted stack
 * pointer, the exception type, the error code, the pc and the psl.  That is
 * the shape kept here: the same five arguments in the same order, so code
 * written against the VAX version is readable against this one.
 *
 * What differs is the machine, and it is worth being explicit about it
 * rather than pretending otherwise:
 *
 *	VAX				i386
 *	trap type in the SCB vector	interrupt number, 0-255
 *	SCB at 0x80000000		IDT, loaded by lidt
 *	PSL				EFLAGS
 *	IPL (spl*)			PIC mask registers
 */

#include "param.h"
#include <machine/i386.h>
#include <machine/psl.h>	/* PSL_T, the single-step bit */
#include <machine/trap.h>	/* T_*, the codes a handler is given */
#include <machine/vmparam.h>	/* USRTEXT, USRSTACK, for the stack limit */
#include "systm.h"
#include "dir.h"		/* NULL */
#include "user.h"
#include "proc.h"
#include "signal.h"
#include "errno.h"		/* EFAULT, for a faulted user access */

/*
 * The IDT and the lidt operand.
 *
 * Both are byte-for-byte contracts with the processor, so neither is
 * written as a structure.  A C structure here would depend on how this
 * compiler pads and orders its members -- and this compiler is itself
 * under test.  It was measured doing something unexpected with two
 * adjacent `unsigned char' members in a padded structure: the selector
 * landed at offset 4 instead of 2 and the gate type was lost, which turned
 * every trap into a triple fault and a silent reset.
 *
 * So the table is an array of 32-bit words and the fields are packed by
 * hand.  That is not a workaround; it is the correct way to describe
 * hardware whose layout is fixed and which no compiler is entitled to
 * rearrange.
 *
 *	entry word 0   bits  0-15  handler, low half
 *	               bits 16-31  code selector
 *	entry word 1   bits  0-7   zero
 *	               bits  8-15  gate type and DPL
 *	               bits 16-31  handler, high half
 */
unsigned long	idt[NIDT * 2];

/*
 * lidt takes six bytes: a 16-bit limit and a 32-bit base.  As three shorts
 * there is no padding to get wrong.
 */
unsigned short	idtptr[3];

/*
 * Names for the exceptions, in the order Intel numbers them, so a trap
 * report says "page fault" instead of "type 14".
 */
char	*excname[32] = {
	"divide error",		"debug",	"NMI",
	"breakpoint",		"overflow",	"bound range",
	"invalid opcode",	"device not available",
	"double fault",		"coprocessor overrun",
	"invalid TSS",		"segment not present",
	"stack fault",		"general protection",
	"page fault",		"reserved",
	"x87 exception",	"alignment check",
	"machine check",	"SIMD exception",
	"reserved",		"reserved",
	"reserved",		"reserved",
	"reserved",		"reserved",
	"reserved",		"reserved",
	"reserved",		"reserved",
	"reserved",		"reserved",
};

/*
 * The stub addresses come from locore.s, as data.  Building the array here
 * would mean casting function pointers to integers, which this compiler
 * warns about -- and the addresses are only ever used as numbers, so the
 * assembly is both simpler and more honest about that.
 */
extern	int	trapvec[32];
extern	int	trapdefault();
extern	int	irq0();		/* vector 32, the timer */
extern	int	syscall_entry();	/* vector 0x80, int $0x80 */

int	trapcount;

/*
 * Deliberate traps.  The self-test raises a breakpoint to prove the path
 * works; without this the first int3 would halt the machine and there would
 * be no way to tell a working trap from a broken one.
 */
int	trapexpect;
int	traptype;
int	trappc;

/*
 * Install a gate.  `type' is GATE_INT, GATE_TRAP or GATE_USER; the
 * difference that matters is the DPL, and a DPL-0 gate on the system call
 * vector is a general protection fault for every call.
 */
idt_set(v, fn, type)
	int v;
	int fn;
	int type;
{
	unsigned f = (unsigned)fn;

	idt[v*2]   = (f & 0xffff) | (IDT_SEL << 16);
	idt[v*2+1] = ((unsigned)type << 8) | ((f >> 16) & 0xffff) << 16;
}

/*
 * Build the table and load it.  This happens before anything that can
 * fault: with no IDT a divide error is a triple fault and the machine
 * resets without a word, which is the least useful way for a kernel to
 * fail.
 */
trap_init()
{
	int i;

	for (i = 0; i < 32; i++)
		idt_set(i, trapvec[i], GATE_INT);
	idt_set(32, (int)irq0, GATE_INT);	/* the clock */
	/*
	 * The system call gate must be DPL 3, or user code's int $0x80 is a
	 * general protection fault.
	 */
	idt_set(0x80, (int)syscall_entry, GATE_USER);
	/*
	 * AND SO MUST THE BREAKPOINT GATE (vector 3), for the same reason.
	 *
	 *	int $3 -- the one-byte form, 0xCC -- is how a debugger plants a
	 *	breakpoint, and it is the only instruction a user program has for
	 *	entering the kernel deliberately other than int $0x80.  With a
	 *	DPL-0 gate it raises #GP instead, so the CPU faults on the fetch
	 *	of the 0xCC and the process dies of SIGSEGV at the breakpoint
	 *	address.  Measured, and it is what hid behind two earlier
	 *	attempts at text breakpoints: the patch was planted correctly
	 *	(BP-NOW 53e589cc) and the child still stopped with signal 11 at
	 *	02000034, with no page fault anywhere -- a general protection
	 *	fault on the breakpoint instruction itself.
	 *
	 * A breakpoint is a deliberate entry into the kernel from ring 3;
	 * that is what the gate is FOR, and every 386 kernel installs it
	 * this way.
	 */
	idt_set(3, (int)trapvec[3], GATE_USER);
	/*
	 * Everything above the timer is unassigned -- *except* 0x80, which is
	 * the system call gate just installed.  Filling the table without
	 * that exception silently replaces the DPL-3 gate with an exception
	 * stub, so every int $0x80 from user code becomes "unexpected trap".
	 */
	for (i = 33; i < NIDT; i++)
		if (i != 0x80)
			idt_set(i, (int)trapdefault, GATE_INT);

	idtptr[0] = (unsigned short)(sizeof idt - 1);
	idtptr[1] = (unsigned short)((unsigned)idt & 0xffff);
	idtptr[2] = (unsigned short)(((unsigned)idt >> 16) & 0xffff);
	lidt(&idtptr[0]);
}

/*
 * Mask every line on both 8259s.
 *
 * This is not caution, it is the fix for a real failure.  The console
 * leaves the mask as it found it, the 8254 keeps counting, and the default
 * 8259 vector assignment puts IRQ0 on vector 8 -- the double fault.  Any
 * later `sti' then delivers a timer interrupt to the double-fault handler,
 * which reads a frame that has no error code and reports a fault that never
 * happened.  Masking here means an interrupt cannot arrive unless this
 * kernel asks for it.
 */
pic_mask_all()
{
	outb(ICU1MASK, 0xff);
	outb(ICU2MASK, 0xff);
}

/*
 * pic_enable(irq) -- unmask one line.
 *
 * The mask is read and written rather than kept in a shadow: the 8259's
 * mask register is readable, and a shadow would be one more thing to get out
 * of step with the hardware.  Writing a bit back as it was read is also what
 * makes this safe to call for a line somebody else already unmasked.
 *
 * IRQ2 is special: it is the cascade to the slave, and the slave's lines
 * arrive through it, so anything on 8..15 has to leave the master's IRQ2
 * unmasked as well.
 *
 * Nothing calls this yet, deliberately: a line belongs unmasked beside the
 * handler that will answer it, and no driver has one.  It is here so that
 * the first driver to grow an interrupt routine has the primitive rather
 * than a reason to write its own.
 */
pic_enable(irq)
	register int irq;
{
	register int port, bit;

	if (irq < 0 || irq > 15)
		return;
	if (irq < 8) {
		port = ICU1MASK;
		bit = irq;
	} else {
		port = ICU2MASK;
		bit = irq - 8;
		outb(ICU1MASK, inb(ICU1MASK) & ~0x04);
	}
	outb(port, inb(port) & ~(1 << bit));
}

/*
 * Remap the 8259 so IRQ0 lands on vector 0x20, clear of the CPU's
 * exceptions.
 *
 * This is trap 2 in vax386/docs/kernel-porting.md and it caught this kernel
 * exactly as described.  The BIOS leaves IRQ0 on vector 8 -- the *double
 * fault* vector -- so the first timer interrupt went to trap8, whose stub
 * pushes only its vector because it expects the CPU's error code.  A
 * hardware interrupt pushes no error code, so the whole frame came out one
 * word short: the report showed a uarea address as the type, an eip as the
 * error code and 0x8 as the eip.  Nothing was wrong with the handler.
 *
 * Masking is not enough; the vectors have to move.
 */
pic_remap()
{
	outb(ICU1, 0x11);		/* ICW1: edge, cascade, need ICW4 */
	outb(ICU2, 0x11);
	outb(ICU1MASK, 0x20);		/* ICW2: master vectors at 0x20 */
	outb(ICU2MASK, 0x28);		/* ICW2: slave vectors at 0x28 */
	outb(ICU1MASK, 0x04);		/* ICW3: slave on IRQ2 */
	outb(ICU2MASK, 0x02);
	outb(ICU1MASK, 0x01);		/* ICW4: 8086 mode */
	outb(ICU2MASK, 0x01);
	outb(ICU1MASK, 0xff);		/* and leave everything masked */
	outb(ICU2MASK, 0xff);
}

/*
 * traptocode -- the T_* code a signal handler is given for a fault.
 *
 *	4.3BSD hands a handler u.u_code, and on the VAX that is the T_* value
 *	the trap machinery uses (vax/trap.c: `u.u_code = type &~ USER'), not a
 *	hardware number: signal.h derives ILL_RESOP_FAULT and its neighbours
 *	from exactly those constants, so a handler comparing against them gets
 *	the right answer only if this is the same numbering.
 *
 *	The i386 traps on INTEL vector numbers, so the translation has to
 *	happen somewhere, and here is where.  Where the VAX has no counterpart
 *	the i386 exception nearest in meaning is used -- #DE and #OF are both
 *	"arithmetic trap", and #GP is a protection fault, which is what the
 *	VAX calls a reserved addressing fault when it is not a page fault.
 */
static
traptocode(type)
	register int type;
{

	switch (type) {

	case 1:				/* #DB, single step */
		return (T_TRCTRAP);
	case 3:				/* int3 */
		return (T_BPTFLT);
	case 6:				/* #UD, invalid opcode */
		return (T_RESOPFLT);
	case 10:			/* #TS, invalid TSS */
	case 11:			/* #NP, segment not present */
	case 12:			/* #SS, stack fault */
		return (T_SEGFLT);
	case 13:			/* #GP, general protection */
		return (T_PROTFLT);
	case 14:			/* #PF, page fault */
		return (T_PAGEFLT);
	case 0:				/* #DE, divide error */
	case 4:				/* #OF, from INTO */
	case 7:				/* #NM, no x87 */
	case 16:			/* #MF, x87 exception */
		return (T_ARITHTRAP);
	}
	return (T_RESADFLT);
}

/*
 * The trap itself.
 *
 * Anything unexpected is fatal and says why.  A kernel that halts silently
 * cannot be debugged, and on this machine silence is the default: without a
 * handler the CPU triple-faults and resets.
 */
trap(sp, type, code, pc, psl, cs)
	unsigned sp;
	int type;
	unsigned code;
	int pc, psl, cs;
{
	register struct proc *p;

	trapcount++;

	if (trapexpect) {
		traptype = type;
		trappc = pc;
		trapexpect = 0;
		return;
	}

	/*
	 * A fault taken in user mode is the process's own business.
	 *
	 * This used to panic -- every trap did -- and the consequence was not
	 * theoretical: one null pointer in fsck, a userland program doing a
	 * perfectly ordinary read-only check, brought the machine down with a
	 * register dump and a "panic: trap".  A process cannot be allowed to
	 * stop the system by having a bug, so a user-mode exception becomes
	 * the signal 4.3BSD would have given it and the process dies alone.
	 *
	 * The interrupted frame is recorded in the pcb first, because that is
	 * where sendsig() reads it from when it builds a handler's frame.  On
	 * the syscall path saveuframe() does this; a fault is the other way
	 * into the kernel and needs it too.
	 *
	 * The signal numbers are 4.3BSD's, not i386's -- both machines call a
	 * bad address a segmentation violation and a bad divisor a floating
	 * point exception, and the shell has to print the same words either
	 * way.
	 */
	/*
	 *	#NM, the lazy FPU switch.  cr0.TS is set on every context
	 *	switch, so the first x87 instruction of a process that has not
	 *	run since traps here; fpu_nm() clears TS, reloads that
	 *	process's 108 bytes and returns, and the instruction runs
	 *	again.  It has to come BEFORE the signal path below, because a
	 *	#NM caused by TS is not a floating point error and must not
	 *	become SIGFPE -- which is what it used to be for every process
	 *	that touched the FPU after a switch.
	 */
	if (type == 7) {
		extern int fpu_nm(), fpu_kernel_nm();

		u.u_error = 0;
		if ((cs & 3) == 3)
			(void)fpu_nm();
		else
			(void)fpu_kernel_nm();
		return;
	}

	if ((cs & 3) == 3) {
		register unsigned *r;
		int sig;

		p = u.u_procp;
		/*
		 *	A page fault on a page that is merely not present yet is
		 *	not the process's fault -- it is demand paging.  Make the
		 *	page and let the instruction run again.
		 *
		 *	It has to come before the register dump and before the
		 *	signal, or every first touch of a BSS page would kill the
		 *	program.  pmap_demand() answers 0 for an address outside
		 *	the window or for a protection fault, and those fall
		 *	through to the signal as they should.
		 */
		if (type == 14) {
			extern unsigned cr2read();
			extern int pmap_fault();
			extern int pmap_freecount(), swapnpages;
			register unsigned va = cr2read();

			/*
			 *	RLIMIT_STACK, 4.3BSD's grow() test moved to the
			 *	fault that would do the growing.
			 *
			 *	Upstream refuses to grow a stack past the
			 *	limit:
			 *
			 *	  if ((unsigned)v < (unsigned)USRSTACK -
			 *	      (unsigned)(si = u.u_rlimit[RLIMIT_STACK]
			 *	      .rlim_cur)) return (0);
			 *
			 *	which is the same sentence here: a fault
			 *	below USRSTACK - limit is beyond the stack the
			 *	process is allowed, so it is a real fault and
			 *	the process gets SIGSEGV -- not a new zero
			 *	page, which is what it would otherwise get.
			 *
			 *	Only addresses ABOVE the break can be stack:
			 *	the heap grows through brk(), which does its
			 *	own checking, so a demand fault up there is a
			 *	push, and that is the one the limit governs.
			 *	Getting this boundary wrong in the other
			 *	direction would charge heap pages to the stack
			 *	limit and kill a program with a small heap.
			 */
			/*
			 *	The break is past the TEXT and then the
			 *	DATA.  u_dsize is the data segment alone,
			 *	as exec sets it and as obreak now sets it;
			 *	it used to be read as if it were measured
			 *	from USRTEXT, which was true of obreak's
			 *	old value and false after exec.
			 */
			if (va >= (unsigned)USRTEXT + ctob(u.u_tsize) +
			    ctob(u.u_dsize) &&
			    va < (unsigned)USRSTACK -
			    (unsigned)u.u_rlimit[RLIMIT_STACK].rlim_cur) {
				u.u_error = 0;
			} else {
				register int kind;

				kind = pmap_fault(p->p_ndx, va, code);
				if (kind == 3) {
					/*
					 *	THE MACHINE, NOT THE PROGRAM.
					 *
					 *	The page could not be made
					 *	because the pool and the swap
					 *	area are both exhausted.  Left
					 *	to fall through, this becomes
					 *	SIGSEGV -- the least
					 *	informative failure a kernel
					 *	can produce, and one that reads
					 *	as a bug in the program.  Its
					 *	author then spends an afternoon
					 *	looking for a bad pointer that
					 *	does not exist.
					 *
					 *	Measured with oomtest: two
					 *	children killed for want of
					 *	memory, signal 11, and /dev/klog
					 *	containing nothing about it.
					 *
					 *	So say what happened, who it
					 *	happened to, and give the
					 *	numbers -- then kill the process
					 *	with SIGKILL rather than
					 *	SIGSEGV, because the signal a
					 *	program dies of is what its
					 *	author reads first.
					 */
					printf("pid %d: killed -- out of memory (address %x, free %d, swap %d)\n",
					    u.u_procp->p_pid, va,
					    pmap_freecount(), swapnpages);
					psignal(u.u_procp, SIGKILL);
					u.u_error = 0;
					return;
				}
				if (kind) {
					/*
					 *	Charge the fault to the process
					 *	that took it, as 4.3BSD's
					 *	vm_fault() does.  pmap_fault()
					 *	says whether the page came
					 *	from memory or from the swap
					 *	device or the executable, which
					 *	is the minor/major split --
					 *	and it is the split a pressure
					 *	test uses to prove a page was
					 *	evicted rather than never
					 *	having left.
					 */
					if (kind == 2)
						u.u_ru.ru_majflt++;
					else
						u.u_ru.ru_minflt++;
					u.u_error = 0;
					return;
				}
				/*
				 * kind == 0: the pager looked and declined.
				 *
				 *	A SIGSEGV whose reason is never stated is
				 *	the least useful failure this kernel can
				 *	produce, and the reason is always one of
				 *	a handful.  Print the numbers rather than
				 *	leaving the reader to reconstruct them
				 *	from a register dump:
				 *
				 *	  brk   where this process's heap is
				 *		allowed to end, page-rounded, as
				 *		exec set it and obreak maintains
				 *		free  frames left in the pool, which
				 *		separates "out of memory" from
				 *		"bad address" -- pmap_demand()
				 *		only reports the former
				 *
				 *	Seen in the report: fault 2003000 with
				 *	brk 2003000 is a write AT the break,
				 *	which is one byte past the last valid
				 *	heap byte, and no amount of paging can
				 *	make it legal.
				 */
				{
					extern unsigned pmap_pte();
					static int said;

					/*
					 *	Bounded, like the out-of-memory
					 *	message above: a program that
					 *	catches SIGSEGV and faults again
					 *	must not be able to turn the
					 *	console into a log.  The first
					 *	eight name the problem; the
					 *	rest are the same line.
					 */
					if (said < 8) {
						said++;
						printf("fault %x not served: code %x pte %x brk %x dsize %d free %d\n",
						    va, code,
						    pmap_pte(p->p_ndx, va),
						    (unsigned)USRTEXT +
						    ctob(u.u_tsize) +
						    ctob(u.u_dsize),
						    u.u_dsize, pmap_freecount());
					}
				}
			}
		}
		/*
		 * Five words were pushed before `sp' itself, so the register
		 * block starts five words up -- not six.
		 *
		 *	E+0 edi  E+4 esi  E+8 ebp  E+12 saved esp
		 *	E+16 ebx  E+20 edx  E+24 ecx  E+28 eax
		 *	E+32 vector  E+36 error  E+40 eip  E+44 cs
		 *	E+48 eflags  E+52 user esp  E+56 ss
		 *
		 * This said +6, which is one word too far: every index was
		 * shifted by one, so this call passed `cs' where the user's
		 * stack pointer belongs.  A signal frame built on that is
		 * built at address 0x1b.  Nothing had noticed because a fault
		 * that kills its process needs no frame -- only a *caught*
		 * signal does, and until now nothing caught one.
		 */
		/*
		 * The frame base, and the same table saveuframe() uses for
		 * the syscall path.  This used to pass seven registers
		 * picked out of the frame by index; the indices now live in
		 * saveuframe() itself, so a fault and a system call cannot
		 * disagree about where a register is.
		 */
		r = (unsigned *)sp + 5;
		saveuframe((int *)r);

		/*
		 * A fault a user program took is a sample like any other:
		 * 4.3BSD charges it with addupc(pc, &u.u_prof, 1).
		 */
		{
			extern profmark();

			profmark(pc);
		}

		/*
		 * A single-step trap leaves EFLAGS.TF SET in the frame the
		 * CPU pushed -- the CPU sets it, the trap does not clear it
		 * -- so a process resumed through this frame would trap
		 * again after one instruction, for ever.  The VAX's T-bit
		 * behaves differently: the hardware clears it as the trap is
		 * taken, which is why 4.3BSD's ptrace never has to.
		 *
		 * So it is cleared here, in both places the resumed state is
		 * kept: the frame the iret will use, and the pcb a debugger
		 * reads and the return path may apply.  PT_STEP sets it
		 * again for the next instruction; PT_CONTINUE leaves it
		 * clear and the process runs freely, which is the difference
		 * between the two requests.
		 */
		if (type == 1) {
			r[12] &= ~PSL_T;
			u.u_pcb.pcb_eflags &= ~PSL_T;
		}

		switch (type) {
		case 0:				/* divide error */
		case 4:				/* overflow, from INTO */
		case 7:				/* no x87 present */
		/*
		 *	16 is #MF, an unmasked x87 exception.  It was MISSING
		 *	here -- traptocode() maps it to T_ARITHTRAP, so the
		 *	handler's `code' would have been right, but the signal
		 *	fell through to default: and every floating-point
		 *	exception arrived as SIGSEGV.  A program that installs
		 *	a SIGFPE handler and tests it with 0.0/0.0 could not
		 *	tell a broken float unit from a segfault.
		 *
		 *	It needs CR0.NE set for the CPU to raise vector 16 at
		 *	all; fptest() sets and checks that at boot.
		 */
		case 16:			/* #MF, x87 exception */
			sig = SIGFPE;
			break;
		/*
		 * A breakpoint and a single-step are the same thing to a
		 * debugger: control stopped where the program was, and the
		 * program should be told SIGTRAP so that a traced process
		 * stops there rather than dying.  On the VAX a single-step
		 * traps through the T-bit on vector 4; here it is EFLAGS.TF
		 * and vector 1, #DB.
		 *
		 * Vector 1 without TF set is a hardware breakpoint or a
		 * data-breakpoint fault -- still a trap, still SIGTRAP, and
		 * nothing here uses those, so it is not distinguished.
		 */
		case 1:				/* debug: single-step (#DB) */
		case 3:				/* breakpoint: int $3 */
			sig = SIGTRAP;
			break;
		case 6:				/* invalid opcode */
			sig = SIGILL;
			break;
		default:			/* 5, 12, 13, 14 and the rest */
			sig = SIGSEGV;
			break;
		}
		/*
		 * A traced process's faults are its debugger's business, and
		 * saying "killed" about one is not a cosmetic problem: a
		 * single step raises a #DB before every instruction, so a
		 * debugger that steps ten instructions would be told ten
		 * times that the program had been killed, with a register
		 * dump each time.  The process is not killed -- it is
		 * stopped, the debugger is told, and it resumes.
		 *
		 * So the dump is for untraced faults only.  Nothing else
		 * changes: the signal is still raised below and ptracestop()
		 * still stops the process for its debugger.
		 */
		/*
		 *	ONE PROCESS CANNOT EMIT FOR EVER.
		 *
		 *	A fault dump is printed per fault, which is right when a
		 *	fault is fatal: one report, the process dies.  It is
		 *	catastrophic when the fault is NOT fatal, and a Fortran
		 *	program is exactly that case -- libF77's main() installs
		 *	signal handlers, so a SIGSEGV caught by one of them
		 *	returns to the FAULTING INSTRUCTION, which faults again,
		 *	for ever.
		 *
		 *	Measured: FCVS fm099 took one such fault and produced a
		 *	197 MB console log -- 935,151 identical dumps -- in the
		 *	300 seconds before BOOTMAX killed the boot.  The suite
		 *	stage timed out, so the gate lost not just fm099 but the
		 *	measurement of everything after it.
		 *
		 *	So the FULL dump is printed only the first time a given
		 *	process faults at a given pc.  Repeats print one short
		 *	line, and only every REPEAT_QUIET-th one, so a reader
		 *	still sees that it is looping without the log growing.
		 *	Nothing about the signal changes: psignal() is called
		 *	and the handler still runs.
		 */
		if ((p->p_flag & STRC) == 0) {
		/*
		 *	A LIVELOCK IS FATAL, AND THE KERNEL HAS TO END IT.
		 *
		 *	A SIGSEGV handler that RETURNS resumes at the faulting
		 *	instruction, which faults again.  If the program's state
		 *	has not changed in between, that is an infinite loop with
		 *	no way out: the handler cannot make progress, and nothing
		 *	above it ever gets control back.
		 *
		 *	Measured on FCVS fm099: libF77 installs handlers, fm099
		 *	took a fault at pc 200d76a, the handler returned, and the
		 *	process faulted there again -- 935,151 times, a 197MB
		 *	console log, and the boot spent its whole 300-second
		 *	BOOTMAX on it.  The gate lost the measurement of every
		 *	program after fm099, not just fm099.
		 *
		 *	A first attempt suppressed only CONSECUTIVE repeats at the
		 *	same (pid,pc) and did not work: the handler runs at its
		 *	own pc and may fault too, so the sequence alternates and
		 *	every dump looked new -- 438,581 dumps, 64MB.
		 *
		 *	So: after LIVE_N faults at the same pc the process is
		 *	killed outright.  SIGKILL cannot be caught, so psignal()
		 *	will exit it.  The console says why, once.
		 *
		 *	LIVE_N is 64, not 2.  A program may legitimately take a
		 *	handful of faults at one instruction -- a lazily grown
		 *	stack region is faulted in word by word -- and killing on
		 *	the second would break those.  Sixty-four identical
		 *	faults at one pc is not progress by any reading.
		 */
#define	LIVE_N	64
		static int faultpid = -1;
		static unsigned faultpc;
		static int nfaults;

		if (p->p_pid == faultpid && pc == faultpc) {
			nfaults++;
		} else {
			faultpid = p->p_pid;
			faultpc = pc;
			nfaults = 1;
		}
		if (nfaults > LIVE_N) {
			if (nfaults == LIVE_N + 1)
				printf("pid %d (%s) faulted %d times at pc %x; killed\n",
				    p->p_pid, u.u_comm, LIVE_N, (unsigned)pc);
			sig = SIGKILL;
			goto faulted;
		}
		if (nfaults > 8) {
			if ((nfaults % 16) != 0)
				goto faulted;
			printf("%s at pc %x, pid %d (%s): fault %d\n",
			    excname[type], (unsigned)pc, p->p_pid,
			    u.u_comm, nfaults);
			goto faulted;
		}
		printf("\n");
		printf("%s at pc %x\n", excname[type], (unsigned)pc);
		if (type == 14) {
			extern unsigned cr2read();

			printf("address %x, ", cr2read());
		}
		/*
		 * Name the program as well as the pid.  A bare pid means
		 * nothing to whoever reads the console -- "pid 16 killed"
		 * during a shutdown could be any of the processes halt(8)
		 * signals, and the only way to know which was to add a probe.
		 * u_comm holds the name the program was exec'd with, which is
		 * exactly the answer wanted.
		 */
		printf("pid %d (%s) killed\n", p->p_pid, u.u_comm);
		/*
		 * The user's registers at the fault.
		 *
		 *	A one-line report answers "who died" and nothing else.  The
		 *	first question after that is always "what was it doing",
		 *	and without the registers the only way to answer is to
		 *	disassemble the program and guess which path was taken.
		 *	The pusha block is six words above the argument pointer;
		 *	see the layout comment at the top of this function.
		 */
		{
			register unsigned *q;

			q = (unsigned *)sp + 5;
			printf("  esi %x  edi %x  eax %x  edx %x\n",
			    q[1], q[0], q[7], q[5]);
			printf("  ebx %x  ebp %x  esp %x\n",
			    q[4], q[2], q[13]);
			/*
			 * And the bytes the CPU was trying to execute.
			 *
			 *	A fault reports where the program was and what it
			 *	touched, and from those two a reader still has to
			 *	guess what the instruction WAS.  Eight bytes at pc
			 *	settle it: they disassemble, and a page of zeros
			 *	reads as `add %al,(%eax)' at once, which is how a
			 *	jump past the end of an image announces itself.
			 *
			 *	pc is a user address and the window is mapped, so
			 *	this is an ordinary read.  It is also the only
			 *	evidence that cannot be produced wrongly: the
			 *	two rounds of printf probes that came before this
			 *	each introduced a bug of their own.
			 */
			{
				register unsigned char *ib;
				register int k;

				/*
				 *	Two hex digits by hand: this kernel's
				 *	printf has no %02x width-and-pad form --
				 *	it printed "2x 2x" -- and a fault dump
				 *	that needs its own format to be right is
				 *	one more thing that can be wrong.
				 */
				/*
				 *	BOTH reads below are guarded, because a
				 *	fault dump that faults is the worst
				 *	possible diagnostic: it turns "this
				 *	program touched a page it does not
				 *	have" into "the machine is down".
				 *
				 *	Measured: a program overran its
				 *	RLIMIT_STACK, the fault was refused
				 *	as it should be, and this dump then
				 *	read the stack word it had failed to
				 *	get and panicked with `trap: page
				 *	fault, cr2 23efdcc'.  The register
				 *	dump was printing the very address
				 *	that had just been refused.
				 *
				 *	pmap_slot_phys() answers -1 for a
				 *	page that is not present.  That is
				 *	the question -- not useracc(), which
				 *	says the address is in the window
				 *	and nothing about whether anything
				 *	is there.
				 */
				extern unsigned pmap_slot_phys();

				if ((int)pmap_slot_phys(p->p_ndx,
				    (unsigned)pc) < 0) {
					printf("  code: (page absent)\n");
				} else {
					ib = (unsigned char *)pc;
					printf("  code:");
					for (k = 0; k < 8; k++) {
						printf(" %x%x",
						    (ib[k] >> 4) & 0xf,
						    ib[k] & 0xf);
					}
					printf("\n");
				}
				printf("  stk :");
				for (k = 0; k < 6; k++)
					if ((int)pmap_slot_phys(p->p_ndx,
					    (unsigned)(q[13] + k * 4)) < 0)
						printf(" --");
					else
						printf(" %x",
						    ((unsigned *)q[13])[k]);
				printf("\n");
			}
		}
		}
faulted:
		/*
		 * The "code" that goes with the signal.  4.3BSD passes it to a
		 * handler as sf_code and upstream sets it from the trap type
		 * (vax/trap.c: `u.u_code = type &~ USER').  The vector number
		 * is this machine's equivalent, and it is what
		 * sendsig() reads for SIGILL and SIGFPE.
		 */
		u.u_code = traptocode(type);

		psignal(p, sig);

		/*
		 * Returning is enough.  _trapcommon calls userret() for every
		 * trap taken in user mode, and userret() is where a pending
		 * signal is acted on -- including the fatal case, which exits
		 * the process instead of entering a handler.
		 */
		return;
	}

	/*
	 * A fault while the kernel is reaching into user space is the
	 * ordinary way a copyin fails, not a kernel bug.
	 *
	 * The recovery point is set by the primitive itself (uenter() in
	 * Locore.c) and the fault abandons the access, not the syscall:
	 * control returns to the primitive, which reports EFAULT, and the
	 * caller decides what that means.  4.3BSD catches the same fault in
	 * assembly around every copy; this catches it here, and the reason
	 * it has to be here is that there is no other place a kernel-mode
	 * fault is allowed to end.
	 *
	 * It comes before the dump and before panic() because both are wrong
	 * for this case.  A process handing the kernel a bad address is not
	 * a reason to stop the machine, and the dump would be of the
	 * kernel's own copy loop rather than of anything the process did.
	 */
	if (u.u_copyfix > 0) {
		extern longjmp();
		u.u_copyfix = 0;
		u.u_error = EFAULT;
		longjmp(&u.u_copylab, 1);
	}

	printf("\n*** TRAP ***\n");
	printf("type    %d  %s\n", type,
	    type >= 0 && type < 32 ? excname[type] : "unexpected");
	printf("code    %x\n", code);
	printf("pc      %x\n", (unsigned)pc);
	printf("psl     %x\n", (unsigned)psl);
	printf("sp      %x\n", (unsigned)sp);
	{
		/*
		 * The general registers, as they were when the machine
		 * faulted.
		 *
		 * _trapcommon pushes six arguments (sp, type, code, pc,
		 * psl, cs) and passes as sp the address of the first of
		 * them -- not the address of the register block.  So the
		 * pusha frame begins six words further up, in the order
		 * pusha writes it: edi, esi, ebp, the original esp, ebx,
		 * edx, ecx, eax -- and past those, the interrupted eip, cs,
		 * eflags, user esp and ss.
		 *
		 * This is not decoration.  A fault reports the address it
		 * touched and the instruction that touched it, and from
		 * those two a reader can tell what went wrong only if it is
		 * also possible to see what the registers held.  Without
		 * them the only recourse is to guess at the code generator,
		 * which is a much worse use of the evidence.
		 */
		register unsigned *r;

		r = (unsigned *)sp + 5;
		printf("edi     %x   esi %x\n", r[0], r[1]);
		printf("ebp     %x   esp %x\n", r[2], r[3]);
		printf("ebx     %x   edx %x\n", r[4], r[5]);
		printf("ecx     %x   eax %x\n", r[6], r[7]);
	}
	{
		/*
		 * The call chain, from the frame pointer saved in the pusha
		 * block.  Each frame is (saved ebp, return address), so walking
		 * is following %ebp and reporting what it points at.
		 *
		 * This is what turns "the fault is at 0x2001828" into "the
		 * fault is in malloc, called from fwrite, called from
		 * gzcompat" -- and a wild pointer is otherwise a hunt through
		 * whatever the address happens to land in.
		 *
		 * Bounded, and abandoned as soon as a return address leaves
		 * the text segment: a corrupted frame pointer must not turn a
		 * fault report into a second fault.
		 */
		register unsigned *fr;
		register int i;
		int frames[16];
		int nframes;

		fr = (unsigned *)((unsigned *)sp + 5)[2];
		printf("back\n");
		nframes = 0;
		for (i = 0; i < 8 && fr != (unsigned *)0; i++) {
			/*
			 *	THE FRAME POINTER MAY BE LOW; THE RETURN
			 *	ADDRESS MAY NOT.  The previous bound demanded
			 *	a frame pointer above 0x100000, which is where
			 *	TEXT begins -- and a fault taken on the boot
			 *	stack (0x8ff..) therefore produced no trace at
			 *	all, even though its chain was perfectly good.
			 *	What actually distinguishes a real frame is its
			 *	RETURN ADDRESS: that has to point into text.
			 *	So the pointer is only sanity-checked, and the
			 *	return address is the test.
			 */
			if ((unsigned)fr < 0x1000 || (unsigned)fr > 0x40000000)
				break;
			if ((unsigned)fr[1] < 0x100000)
				break;
			printf("        %x %x\n", (unsigned)fr, fr[1]);
			frames[nframes++] = (int)fr[1];
			/*
			 * Frames are pushed downwards, so a chain that stops
			 * rising is a chain that has come apart -- which is
			 * exactly what a corrupted frame pointer looks like.
			 */
			if ((unsigned)fr[0] <= (unsigned)fr)
				break;
			fr = (unsigned *)fr[0];
		}
		/*
		 * The dump gets the same two lists that were just printed, so
		 * the console and the dump cannot disagree about them.  A panic
		 * from a fault is the only panic with registers worth reading:
		 * panic() from an ordinary call has a boot-stack frame chain
		 * that stops immediately.
		 */
		{
			extern pbrecord();
			register unsigned *r;
			int regs[10];

			r = (unsigned *)sp + 5;
			regs[0] = r[0];		/* edi */
			regs[1] = r[1];		/* esi */
			regs[2] = r[2];		/* ebp */
			regs[3] = r[4];		/* ebx */
			regs[4] = r[5];		/* edx */
			regs[5] = r[6];		/* ecx */
			regs[6] = r[7];		/* eax */
			/*
			 *	pc, ps and esp come from the trap's own
			 *	arguments and from the pusha-saved esp.  The
			 *	interrupted eip LOOKS like it should be at
			 *	r[8], and it is not: pusha saved eight
			 *	registers, and the words above them are this
			 *	stub's type, the CPU's error code, then eip,
			 *	cs, eflags, esp, ss -- so eip is r[10].  An
			 *	earlier version read r[8], r[10], r[11] and
			 *	reported type as the pc and cs as the esp.
			 */
			regs[7] = (int)pc;
			regs[8] = (int)psl;
			regs[9] = r[3];		/* esp when the fault was taken */
			pbrecord(regs, nframes, frames);
		}
	}
	if (type == 14) {			/* page fault */
		extern unsigned cr2read();

		printf("cr2     %x        (the address that faulted)\n",
		    cr2read());
	}
	printf("\n");

#ifdef	DUMPTEST
	/*
	 * The gate's dump test needs a panic message that no other kernel
	 * path could have left in memory, so that finding it in the dump
	 * proves the round trip.  Everything else about this panic is the
	 * ordinary trap panic -- and that is the point: it is a REAL fault,
	 * so the register block and the backtrace above are the machine's
	 * own, not a decoration written by the test.
	 */
	panic("dumptest: deliberate fault -- this line should read back");
#else
	panic("trap");
#endif
}

/*
 * userret -- the last thing before a syscall returns to user mode.
 *
 * This is 4.3BSD's block at the foot of vax/trap.c's out: label, and it is
 * why roundrobin() bothers to set runrun ten times a second:
 *
 *	if (runrun) {
 *		(void) splclock();
 *		setrq(p);
 *		u.u_ru.ru_nivcsw++;
 *		swtch();
 *	}
 *
 * runrun means "something better may be runnable".  It is set by the clock
 * (roundrobin), by wakeup() when it finds a sleeper's priority better than
 * the current one, and by setrun().  Nothing can act on it while a process
 * is in the kernel -- the kernel is not preemptible, here or in 4.3BSD --
 * so the request waits until the process is about to leave, and this is
 * where it is honoured: put ourselves on a run queue at our user priority
 * and let swtch() decide.  If we are still the best, swtch() picks us and
 * this returns in a few instructions.
 *
 * p_pri is set to p_usrpri first, as upstream does: the priority a process
 * slept or ran at was temporary, and its place in the run queue is its user
 * priority, which schedcpu() recomputes once a second.
 *
 * Signals go at the top, where 4.3BSD puts psig() and ISSIG().  ptracestop()
 * is the trace arm of issig() and has to run BEFORE sendsig(): a traced
 * process stops for every signal, and the stop is what lets a debugger see
 * a breakpoint or a single-step instead of the program acting on it.
 */
int	nuserret;		/* times the return-to-user hook was reached */

userret()
{
	register struct proc *p;

	nuserret++;
	p = u.u_procp;
#ifdef	INET
	/*
	 *	THE NETWORK'S DEFERRED INPUT, at the same moment the VAX
	 *	delivers it: on the way out of the kernel.
	 *
	 *	schednetisr() raises it with `mtpr(SIRR, 12)' and the VAX takes
	 *	the interrupt at the next `rei'; this machine takes it here,
	 *	because userret() is the return-to-user `rei' and locore.s's
	 *	interrupt stubs make the same call on their ring-0 exit.
	 *	Netintr() returns at once when netisr is zero.
	 *
	 *	Those two places together are the whole set.  Delivering ONLY
	 *	here was measured and is not enough: a process waiting for a
	 *	packet is blocked inside the kernel and never returns to user
	 *	mode, so the packet it waits for is never handed up.
	 */
	{
		extern softintr();

		(void)softintr();
	}
#endif

	/*
	 * A pending signal is acted on here, before the priority is reset and
	 * before any preemption: it is the last moment at which the process
	 * is still wholly in the kernel and can be terminated cleanly.
	 */
	{
		extern ptracestop();
		extern int sendsig();
		extern profsample();

		/*
		 * A profile sample recorded since the last return to user
		 * mode.  Done here, not at the tick, because the write is a
		 * copyout and copyout arms u_copylab -- see the note on
		 * profsample() in kern_clock.c.
		 */
		profsample();

		/*
		 * A traced process stops here, before the signal is acted
		 * on, and may be asleep for a long time -- the debugger
		 * decides when it runs again.  It returns here, in this
		 * frame, because swtch() resumes where it left off.
		 */
		ptracestop();
		(void) sendsig();
	}
	p->p_pri = p->p_usrpri;
	if (runrun) {
		(void) splhigh();
		setrq(p);
		u.u_ru.ru_nivcsw++;
		swtch();
	}
	/*
	 *	The FPU invariant, last and unconditionally.  Reading a kernel
	 *	instruction's x87 results as the process's own is corruption,
	 *	and the kernel does use the x87 -- schedcpu() and swapper() --
	 *	so on the way out TS must be armed unless the registers really
	 *	are this process's.  See fpu_userret().
	 */
	{
		extern void fpu_userret();

		fpu_userret();
	}
}

/*
 * spuriousirq -- was the interrupt that reached trapdefault a phantom?
 *
 * The 8259 raises IRQ7 when it has no interrupt in service.  Every real IRQ
 * sets its bit in the In-Service register; a phantom does not.  So bit 7 of
 * the ISR (OCW3 command 0x0B selects the ISR for reading) distinguishes them,
 * and that is the only way to tell from inside a catch-all stub, because
 * trapdefault serves many vectors and cannot know which one it came through.
 *
 * Returning 1 means "ignore it": no EOI, because there is nothing in service
 * to end.  Sending an EOI for a phantom would end an unrelated interrupt.
 *
 * This exists because the boot was intermittently trapping with vector 255 in
 * clocktest -- twice in a few dozen runs, always with interrupts enabled,
 * always the same pc.  A gate that fails one run in twenty and passes on
 * retry is worse than one that fails every time, because the retry teaches
 * everyone to ignore it.
 */
int
spuriousirq()
{

	outb(0x20, 0x0B);		/* OCW3: read the In-Service register */
	return ((inb(0x20) & 0x80) == 0);
}
