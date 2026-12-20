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
	.asciz "@(#)wait3.s	5.5 (Berkeley) 6/27/88"
#endif /* SYSLIBC_SCCS and not lint */

/*
 * C library -- wait3
 *
 * pid = wait3(&status, flags, &rusage);
 *
 * pid == -1 if error
 * status indicates fate of process, if given
 * flags may indicate process is not to hang or
 * that untraced stopped children are to be reported.
 * rusage optionally returns detailed resource usage information
 *
 * The VAX stub puts the rusage pointer in r0 and the flags in r1 before
 * the trap, because 4.3BSD reads the extra arguments there.  This port's
 * kernel reads every syscall's arguments from the user stack instead (see
 * SYS.h), so the flags and the rusage pointer are already where it looks
 * for them at 8(%esp) and 12(%esp) and the stub need not move them.
 *
 * What it must not do is write them back.  The stub used to store %ecx
 * and to store the status into 4(%esp) rather than through the pointer --
 * the same dropped asterisk as wait.s.  The VAX wait3 never writes a
 * rusage out in the stub either: there is a pointer to fill in, and the
 * kernel copyout()s into it.  So only the status store happens here, and
 * it goes through the caller's pointer.
 *
 * How the kernel learns which of the two it is: the sentinel below, which
 * is 4.3BSD's arrangement and is what both boards do.  kern_exit.c reads
 * PSL_ALLCC off the saved flags and looks at 8(%esp) and 12(%esp) only for
 * wait3, so the two extra arguments cost a plain wait() nothing.
 */
#include "SYS.h"

/*
 * wait3(&status, options, &rusage) -- the same syscall as wait, told apart
 * by a condition-code sentinel.
 *
 * 4.3BSD's arrangement, and the reason it is not a syscall of its own is
 * historical: 4.3BSD has one slot (84) for both, and wait3.s marks itself
 * with `bispsw $0xf' -- set all four condition codes -- so that kern_exit.c's
 * wait() can tell which it is and where the extra arguments are.  The VAX
 * stub puts the options in r0 and the rusage pointer in r1 for the kernel to
 * read out of the register save block.
 *
 * The port had the #define and not the sentinel, which is the worst of the
 * three possible states: `#define SYS_wait3 SYS_wait' made wait3 dispatch to
 * wait() as a plain call, so the options were never delivered and
 *
 *	while (wait3(&st, WNOHANG, &ru) > 0)
 *
 * -- the shape inetd and every other daemon uses -- blocked on the first
 * iteration instead of returning 0.  A daemon looped once and hung.
 *
 * Here the sentinel is set with pushfl/popfl rather than bispsw.  %eax
 * carries the call number on this machine and cannot be borrowed first, so
 * the flags are read and written through the stack; sahf would do it in one
 * instruction but cannot set V (OF), and PSL_ALLCC needs all four.
 *
 * The options and the rusage pointer go where their VAX counterparts did:
 * %edx for r0, %ecx for r1.  They are read off the stack BEFORE pushfl
 * moves it.  Both are saved by saveuframe() now, which is what makes this
 * expressible at all -- before the trap frame existed there was nowhere for
 * the kernel to read them from.
 */
	err:	jmp	cerror
	ENTRY(wait3)
	movl	8(%esp),%edx		/* options   -- r0's slot */
	movl	12(%esp),%ecx		/* rusage     -- r1's slot */
	pushfl
	popl	%eax
	orl	$0x8c1,%eax		/* set C|V|Z|N: "this is wait3" */
	pushl	%eax
	popfl
	movl	$SYS_wait,%eax
	int	$0x80
	jb	err
	movl	4(%esp),%ecx		/* status desired? */
	cmpl	$0,%ecx
	je	1f
	movl	%edx,(%ecx)		/* store the child's status */
1:
	ret
