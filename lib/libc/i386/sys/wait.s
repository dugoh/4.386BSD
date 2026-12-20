/*
 * Copyright (c) 1983 Regents of the University of California.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms are permitted
 * provided that the above copyright notice and this paragraph are
 * duplicated in all such forms and that any documentation,
 * advertising materials, and other materials related to such
 * distribution and use acknowledge that the software was developed
 * by the University of California, Berkeley.  The name of the
 * University may not be used to endorse or promote products derived
 * from this software without specific prior written permission.
 * THIS SOFTWARE IS PROVIDED ``AS IS'' AND WITHOUT ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, WITHOUT LIMITATION, THE IMPLIED
 * WARRANTIES OF MERCHANTIBILITY AND FITNESS FOR A PARTICULAR PURPOSE.
 */

#if defined(SYSLIBC_SCCS) && !defined(lint)
	.asciz "@(#)wait.s	5.5 (Berkeley) 6/27/88"
#endif /* SYSLIBC_SCCS and not lint */

#include "SYS.h"

/*
 * The VAX stub this is derived from is
 *
 *	SYSCALL(wait)
 *		tstl	4(ap)
 *		jeql	1f
 *		movl	r1,*4(ap)
 *	1:
 *		ret
 *
 * and the store there is *through* the pointer: `movl r1,*4(ap)'.
 *
 * This file used to read `movl %edx,4(%esp)', which drops the asterisk.
 * That writes the status into the argument slot on the stack -- where the
 * caller's pointer used to be -- and leaves the caller's own status word
 * untouched.  Since the frame goes away on return, wait() then appeared to
 * succeed and to report nothing, so a shell read whatever the word at its
 * own status slot happened to hold and printed "Hangup" (status 1) or
 * "Bus error" (10) after every command that forked, successful ones too.
 *
 * %ecx is loaded after the trap rather than before: the trap restores
 * every register from the frame it saved, so either order works, but
 * loading it afterwards makes plain that the pointer is needed only for
 * the store.
 */

/*
 * WHY THIS CLEARS THE CONDITION CODES, WHICH 4.3BSD's DOES NOT.
 *
 * syscall 84 is `wait', and upstream distinguishes wait3 from wait by an
 * out-of-band sentinel: wait3.s sets ALL FOUR condition codes with
 * `bispsw $0xf' before the trap, and kern_exit.c's wait() asks whether
 * u_ar0[PS] still has them.  If it does, the caller is wait3 and the extra
 * arguments are read out of r0 and r1.
 *
 * That is a sentinel made of state the compiler never agreed to manage, and
 * upstream lives with the consequence: a plain wait() whose caller happens
 * to arrive with all four CCs set is misread as a wait3 and handed whatever
 * is in r0 and r1 -- garbage options and a garbage rusage pointer.  The VAX
 * stub does not clear them, so the hazard is real there.
 *
 * Here it is not, because this stub clears them.  Every call through libc
 * therefore states which it is, wait3 is the only caller that sets the
 * sentinel, and the dispatch is exact instead of one-in-sixteen.  The
 * mechanism stays 4.3BSD's; only the ambiguity is removed, and removing it
 * costs three instructions.
 *
 * The bits cleared are C, V, Z and N -- PSL_ALLCC in machine/psl.h, which
 * on this machine are EFLAGS bits 0, 11, 6 and 7.  IF is deliberately left
 * alone: popfl cannot change it in ring 3 anyway, and a caller running with
 * interrupts masked should get them back the way it left them.
 */
	err:	jmp	cerror
	ENTRY(wait)
	pushfl
	popl	%eax
	andl	$0xfffff73e,%eax	/* clear C|V|Z|N */
	pushl	%eax
	popfl
	movl	$SYS_wait,%eax
	int	$0x80
	jb	err
	movl	4(%esp),%ecx
	cmpl	$0,%ecx
	je	1f
	movl	%edx,(%ecx)
1:
	ret
