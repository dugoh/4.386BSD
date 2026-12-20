/*
 * cerror.s -- the failure path shared by every syscall stub.
 *
 * The kernel reports a failed system call by setting the carry flag and
 * leaving the error code in %eax.  SYS.h's stubs branch here; because
 * they reach it with a jump rather than a call, the return address on
 * the stack is still the one belonging to whoever called the stub, and
 * this routine's ret sends the caller their -1.  That is exactly how it
 * works on the VAX:
 *
 *     cerror:
 *             movl    r0,_errno
 *             mnegl   $1,r0
 *             ret
 *
 * and this is the same three instructions with %eax in place of r0.
 *
 * errno lives in perror.c, where 4.3BSD puts it.  The definition here is a
 * STRONG one and perror.c emits `.comm _errno,4`, a common symbol, so the
 * linker merges them and there is one `errno` -- the strong definition wins,
 * which is what 4.3BSD's ld is for.  It is kept here because the syscall
 * stubs are linked into programs that never call perror(), and a common
 * symbol with no strong definition would then have to be allocated by the
 * linker instead.
 */

	.text
	.globl	cerror
cerror:
	movl	%eax,_errno
	movl	$-1,%eax
	ret

	.data
	.globl	_errno
_errno:	.long	0
