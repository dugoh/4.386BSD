/*
 * execl.s -- execl(file, arg1, arg2, ..., 0)
 *
 * 4.3BSD's version, on the VAX:
 *
 *	ENTRY(execl)
 *		pushab	8(ap)		# the address of arg1: the varargs are
 *		pushl	4(ap)		# already contiguous and NUL-terminated
 *		calls	$2,_execv
 *		ret
 *
 * It does not copy the arguments anywhere.  The caller's own stack *is* the
 * argv array, terminated by the 0 the caller passed last, so the address of
 * the first variable argument is the array.
 *
 * The port's version made two mistakes: it pushed only two words for the
 * three-argument execve (so execve read envp out of the caller's frame), and
 * it read argv from 12(%ebp) -- the third argument -- rather than the
 * address of the second, so "arg1" became argv[0] on some calls and
 * something else on others.
 */

#include "SYS.h"

ENTRY(execl)
	movl	%esp,%eax
	addl	$8,%eax			# -> arg1, which is argv[0]
	pushl	%eax			# argv
	pushl	8(%esp)			# file: 4(%esp) before the push
	call	_execv
	addl	$8,%esp
	ret
