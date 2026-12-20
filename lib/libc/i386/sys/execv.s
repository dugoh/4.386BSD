/*
 * execv.s -- execv(file, argv)
 *
 * 4.3BSD's execv is a library function, not a system call: the VAX version
 * is
 *
 *	ENTRY(execv)
 *		.globl	_environ
 *		pushl	_environ
 *		pushl	8(ap)
 *		pushl	4(ap)
 *		calls	$3,_execve
 *		ret
 *
 * -- it supplies the environment from _environ and calls execve, which is
 * the three-argument system call.
 *
 * This port's version pushed only two words for a three-argument call, so
 * execve() read its third argument from whatever happened to be above argv.
 * The symptom was an exec from a C program failing with EFAULT while the
 * same exec from hand-written assembly worked: the assembly test had built
 * the frame by hand, and the stub had not.
 *
 * The three pushes, the frame on entry being
 *	0(%esp) return address, 4(%esp) file, 8(%esp) argv
 * are _environ, then argv (at 12(%esp) once _environ is on), then file (also
 * at 12(%esp) once argv is on): execve(file, argv, envp).
 *
 * execve does not return on success, so the addl is reached only after a
 * failure, and execv then returns whatever execve returned -- -1, with errno
 * set by cerror.
 */

#include "SYS.h"

ENTRY(execv)
	.globl	_environ
	pushl	_environ		# envp
	pushl	12(%esp)		# argv: 8(%esp) before the push
	pushl	12(%esp)		# file: 4(%esp) before the pushes
	call	_execve
	addl	$12,%esp
	ret
