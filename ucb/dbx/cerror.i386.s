/*
 * Copyright (c) 1985 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)cerror.i386.s -- the syscall failure path dbx owns
 *
 *
 * The idea, in dbx's own words (library.c): every time a system call fails,
 * a special function "syserr" is called.  That function either prints a
 * message and exits, or does nothing, depending on the defaults and on what
 * the user has said with "onsyserr".  This is how dbx notices that it has
 * itself just failed to read a process's memory, rather than reporting a
 * garbage value as if it were real.
 *
 * HOW THE LINKER IS MADE TO CHOOSE THIS ONE.  libc has its own cerror, and
 * dbx links libc.  dbx's library.c therefore names a symbol that exists
 * ONLY here -- `_mycerror', which is `__mycerror' in assembly -- so the
 * loader pulls this object in, and because dbx's objects precede libc's on
 * the link line, the `cerror' defined here is the one every `jb cerror'
 * in a libc stub resolves to.
 *
 * THE ONE MACHINE DIFFERENCE, and it is not cosmetic.  On the VAX, cerror
 * is reached with the error code in r0, and `mnegl $1,r0' leaves the
 * caller its -1.  On this machine a failed syscall leaves the error in
 * %eax with the carry flag set, and the stub reaches here by `jb' -- a
 * JUMP, not a call, so the return address on the stack is the caller's
 * and this routine's `ret' goes straight back to it.
 *
 * %eax must survive the call to _syserr because it is what the caller is
 * about to read as -1, and it is a CALLER-saved register.  It is pushed
 * rather than moved to a callee-saved one, which keeps the routine to four
 * instructions and cannot clobber anything the caller was keeping.
 */

	.text
	.globl	cerror
cerror:
	movl	%eax,_errno		/* syserr() reads errno, not an argument */
	pushl	%eax
	call	_syserr
	popl	%eax
	movl	$-1,%eax
	ret

/*
 *	__mycerror -- the handle that makes the loader fetch this object.
 *
 *	It is never called.  library.c declares `extern _mycerror();' and
 *	takes its address or names it, which is enough to make the reference.
 *	VAX and Tahoe give it a word and a ret; so does this.
 */
	.globl	__mycerror
__mycerror:
	.long	0
	ret

/*
 *	errno -- defined STRONGLY, and the first version of this file got it
 *	wrong.  MEASURED, three variants linked against libc:
 *
 *	  .comm _errno,4   ->  "cerror: libc.a(cerror.o): multiply defined"
 *	  strong _errno    ->  links, no complaint
 *	  no _errno at all ->  "multiply defined"
 *
 *	The reason is LINK ORDER and what pulls a member in.  An archive member
 *	is fetched only to resolve a symbol that is still UNDEFINED.  With
 *	`cerror' and `_errno' both defined here, nothing in libc has to be
 *	fetched for either, so libc's cerror.o is never loaded and cannot
 *	collide.  With _errno left as a COMMON the reference is still
 *	outstanding at archive-scan time, libc's cerror.o is pulled in, and
 *	this port's ld makes the duplicate an ERROR (ld.i386.c:1277) where
 *	4.3BSD took the first definition.
 *
 *	So this is not cosmetic.  A COMMON here is a link failure, and the
 *	error names `cerror' rather than `errno', which is why it is written
 *	down.
 */
	.data
	.globl	_errno
_errno:	.long	0
