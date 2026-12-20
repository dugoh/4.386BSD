/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)abs.s	5.3 (Berkeley) 3/9/86
 */

/*
 * abs -- int absolute value, for the i386.
 *
 *	4.3BSD keeps this in lib/libc/gen/gen.vax/abs.s, as a machine
 *	routine, because the VAX has an instruction for it.  There is no
 *	i386 directory in the port's libc until something needs one, and
 *	ps(1) is the first: it calls abs(wcwidth) when it prints a wait
 *	channel, so the linker answered "Undefined: _abs" and there was no
 *	ps on this machine.
 *
 *	The VAX wants an argument count as well as the value -- "movl 4(ap),
 *	r0" after a call that passes one long on the stack -- and this
 *	machine's C leaves the argument at 4(%esp) with no count, which is
 *	the convention every other hand-written routine here uses.
 *
 *	negl is the negate, and the branch is the same conditional 4.3BSD
 *	writes as "bgeq 1f".  The numeric label is local to the file, so
 *	several routines can each have their own "1:".
 */

#include "SYS.h"

	.globl	_abs

_abs:
	movl	4(%esp),%eax
	cmpl	$0,%eax
	jge	1f
	negl	%eax
1:
	ret
