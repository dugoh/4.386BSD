/*
 * i386 pipe — returns two fds via argument array.
 */
#include "SYS.h"

SYSCALL(pipe)
	/* On 386BSD, pipe() fills the array passed as argument.
	   The fds are in %eax and %edx after the syscall. */
	movl	4(%esp),%ecx	/* get pointer to fd array */
	movl	%eax,(%ecx)	/* store fd[0] */
	movl	%edx,4(%ecx)	/* store fd[1] */
	xorl	%eax,%eax	/* return 0 */
	ret
