/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

/*
 * libg on the i386 -- the debugging archive.
 *
 * WHAT THIS IS FOR.  libg holds the two routines a symbolic debugger calls
 * to run a procedure inside the program being debugged, plus the flag that
 * tells the Fortran runtime a debugger is present:
 *
 *	__dbsubc	take a function address and its arguments out of
 *			__dbargs, call it, and return to __dbsubn
 *	__dbsubn	a sink the debugger catches, so it can regain control
 *			when the call returns
 *	__lg_flag	non-zero when -lg was linked, which libI77's
 *			f77_abort() reads to decide whether to dump core
 *
 * Only __lg_flag is used by anything in this tree today, and the NAMES LINE
 * UP IN A WAY THAT IS WORTH WRITING DOWN because it is easy to get wrong:
 * libI77's f77_abort.c declares `int _lg_flag;', this file defines the
 * assembler symbol `__lg_flag', and cc prepends exactly ONE underscore to a
 * C name.  MEASURED on this machine -- a file containing `int _lg_flag;' and
 * `extern int _lg_ref;' assembles to `C __lg_flag' and `U __lg_ref', not to
 * three underscores -- so `_lg_flag' in C IS `__lg_flag' in assembly.  The
 * count is easy to get wrong because a C name that already begins with an
 * underscore gains a second one.
 *
 * f77_abort's `int _lg_flag;' is a TENTATIVE definition, so it emits a
 * COMMON: a program that never links this archive resolves it as zero,
 * meaning "no -lg, do not dump".  That is the correct default, and it is why
 * the absence of this archive has never been visible.  The .data definition
 * below is a strong symbol, so linking the archive turns the common into 1.
 *
 * THE ONE THING THE i386 CANNOT INHERIT, and it is the same defect the port
 * already recorded in f77_abort.c:  THE VAX HAS AN ARGUMENT-COUNT WORD AND
 * THIS MACHINE HAS NONE.  The VAX writes
 *
 *		callg	__dbargs+4,*__dbargs
 *
 * and callg takes a POINTER to an argument list whose first word is the
 * byte count.  Tahoe writes `calls __dbargs+4,*__dbargs', the same shape.
 * An i386 call passes values on the stack and the callee can never see how
 * many there were -- so a faithful trampoline has nowhere to read the count
 * from, and inventing one would be a policy dressed as a fact.
 *
 * So the count is a companion word, __dbargc, and the debugger that wants
 * to call through here sets it.  That makes the layout
 *
 *		__dbargs[0]	the function's address
 *		__dbargs[4..]	the arguments themselves, in cdecl order
 *		__dbargc	how many BYTES of them, a multiple of four
 *
 * and it is this port's definition rather than the VAX's, which is why it is
 * written down here instead of being inferred from ten lines of assembly.
 *
 * NOTHING IN THIS TREE REFERS TO __dbsubc or __dbsubn.  cc.c says so where
 * it declines to add -lg to a -g link.  They are provided because a debugger
 * ported here will, and because an archive that exports less than the
 * contract would be worse than none.
 */

	.data
	.globl	__dbargs
	.comm	__dbargs,512

/*
 *	__dbargc -- how many bytes of arguments __dbargs+4 holds.
 *
 *	A definition, not a common: a debugger that forgets to set it must read
 *	zero and call the function with no arguments, not read whatever was in
 *	BSS at that address from some other program's linkage.
 */
	.data
	.globl	__dbargc
__dbargc:
	.long	0

	.text

/*
 *	__dbsubc -- call *__dbargs with the arguments at __dbargs+4.
 *
 *	The arguments are copied to the stack a long at a time, from the last
 *	to the first, so they end up in the order a cdecl callee expects:
 *	argument 1 at the lowest address above the return address.  The
 *	function address is loaded before the pushes so that the copy cannot
 *	clobber it.
 *
 *	Both spellings are exported.  4.3BSD's VAX spells it __dbsubc and its
 *	Tahoe __dsubc; sdb's display.c special-cases the former by name, so a
 *	port that provided only the latter would be silently wrong in a stack
 *	trace.
 */
	.globl	__dbsubc
	.globl	__dsubc
	.globl	__dbsubn
	.globl	__lg_flag

__dbsubc:
__dsubc:
	pushl	%ebp
	movl	%esp,%ebp
	pushl	%esi

	movl	__dbargs,%eax		/* the function to call */
	movl	__dbargc,%edx		/* bytes of arguments */
	movl	%edx,%esi
	addl	$__dbargs+4,%esi	/* one past the LAST argument */
	movl	%edx,%ecx
	shrl	$2,%ecx			/* ... as a count of words */
	testl	%ecx,%ecx
	jz	done
copy:
	subl	$4,%esi
	pushl	(%esi)
	decl	%ecx
	jnz	copy
done:
	call	*%eax

	/*
	 *	Drop the arguments.  The count is RELOADED rather than kept in a
	 *	register across the call: cdecl makes nothing but %ebx, %esi and
	 *	%edi survive a call, and the first version of this kept it in
	 *	%edx -- which add3() used for its own arithmetic.  Measured: the
	 *	stack was then adjusted by whatever the callee had left there,
	 *	the return went to address 0, and the machine reported "page
	 *	fault at pc 0" with the correct answer already in %eax.
	 */
	movl	__dbargc,%ecx
	addl	%ecx,%esp

	popl	%esi
	popl	%ebp
	ret

/*
 *	__dbsubn -- the sink.
 *
 *	VAX and Tahoe halt here, which raises a privileged-instruction trap and
 *	hands control to the debugger.  On this machine that instruction is
 *	int $3: the one-byte breakpoint, which ptrace reports as SIGTRAP and
 *	which the kernel's trap handler already delivers (adbexec and
 *	ptracetest in the gate prove the path).
 *
 *	The ret is for the case where no debugger is present: a trap with no
 *	handler kills the process, so reaching the ret means somebody caught
 *	it and wants execution to continue.
 */
__dbsubn:
	int	$3
	ret

/*
 *	__lg_flag -- non-zero when this archive was linked.
 *
 *	f77_abort() reads it to decide whether an abort should leave a core
 *	file.  A tentative definition of the same name exists in libI77, which
 *	is why a program without this archive still links; see the head of this
 *	file.
 */
	.data
__lg_flag:
	.long	1
	.text
