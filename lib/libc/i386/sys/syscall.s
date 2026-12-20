/*
 * syscall.s -- indirect system call: syscall(number, arg1, arg2, ...)
 *
 * The VAX does this by handing the number to chmk from a register and
 * then removing the number from the argument list the kernel will read:
 *
 *     movl    4(ap),r0        # syscall number
 *     subl3   $1,(ap)+,(ap)   # one fewer arguments
 *     chmk    r0
 *
 * On i386 the number goes in %eax and the trap is fixed at 0x80, so the
 * same problem remains: the kernel reads arguments from one word above
 * the user stack pointer and wants the first *real* argument there.  At
 * entry the stack is
 *
 *     (%esp)          return address
 *     4(%esp)         syscall number
 *     8(%esp)         arg1
 *
 * so the stub steps the stack pointer over the number before trapping,
 * which puts arg1 exactly where the kernel expects it, and steps back
 * afterwards.  The kernel ignores the word below the pointer, so leaving
 * the number there is harmless.  The number is still part of the
 * caller's argument list, so the caller's own `addl $n,%esp` disposes of
 * it -- no count word to decrement here, unlike the VAX.
 *
 * The carry flag has to be tested before %esp is moved, because `addl`
 * would destroy it.  `jb` and `jae` are the carry tests (below / above-
 * or-equal); this assembler has no `jc`/`jnc` spelling.
 */

#include "SYS.h"

/*
 *	THE STACK IS NOT TOUCHED, and that is the whole point of this
 *	version.
 *
 *	It used to step %esp over the syscall number before trapping, so the
 *	kernel -- which reads arguments from one word above the saved stack
 *	pointer -- would find arg1 where it expected it.  That works for the
 *	call itself and is WRONG FOR EVERYTHING ELSE that looks at the stack:
 *
 *	  - a signal delivered on the return builds its frame from the
 *	    shifted %esp, and the process resumed with a stack four bytes
 *	    out of step.  Measured: fnsys, a SIGSYS handler entered from
 *	    syscall(9999), returned and then executed zeros on its own
 *	    stack -- a page fault at address 0 with the pc inside the
 *	    stack;
 *	  - a debugger's unwind across syscall() saw the same four-byte
 *	    error.
 *
 *	Upstream does not have this problem because the kernel has an
 *	"indirect" system call in slot 0: the arguments stay where they are,
 *	and the kernel reads the number from the first argument word and
 *	re-dispatches with the rest.  That is what syscall_dispatch() does,
 *	so the shift is gone.
 *
 *	THE TRAP MUST ASK FOR SLOT 0.  %eax is the trap's call number, and
 *	leaving the caller's number there (the first version of this file
 *	did) makes the call direct: the kernel dispatches sysent[N] with
 *	the number still sitting where its first argument belongs.  For a
 *	number with no argument that was harmless; for syscall(55, howto)
 *	the handler got 55 as its argument and reboot(2) did nothing.
 *	Slot 0 makes the dispatcher take N out of the first word and point
 *	the argument copy at the word after it, which is the upstream
 *	shape.
 *
 *	4.3BSD's syscall() returns the call's result in %eax with errno
 *	reported through the carry flag, which is what SYSTRAP and cerror
 *	already implement.
 */
ENTRY(syscall)
	xorl	%eax,%eax	/* slot 0: indirect, number is 4(%esp) */
	SYSTRAP
	jb	cerror		/* carry: failed, cerror sets errno */
	ret
