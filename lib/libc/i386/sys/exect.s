#include "SYS.h"

/*
 *	exect(path, argv, envp) -- exec, and stop at the first instruction.
 *
 *	4.3BSD's exect is execve with PSL_T set so the tracee traps on its very
 *	first instruction.  This machine does not need that bit: the kernel
 *	stops a TRACED exec with SIGTRAP of its own accord (kern_exec.c), which
 *	is precisely the stop adb's `:r' waits for.  So this is execve.
 *
 *	NO ARGUMENT SHUFFLING, and that is the whole of the fix.  The first two
 *	versions of this file pushed the three arguments onto the stack in a
 *	hand-computed order and got it wrong both times -- the offsets shift as
 *	each word is pushed, and the first version pushed from past the end of
 *	the argument list.  Measured, as adb's `:r' failing:
 *
 *	    /bin/axprog: Invalid argument / cannot execute
 *	    /bin/axprog: Permission denied / cannot execute
 *
 *	i386 syscalls read their arguments from the caller's stack, where they
 *	already are: at entry 4(%esp) is path, 8(%esp) argv and 12(%esp) envp,
 *	and the kernel wants exactly that.  Every other stub here is a bare
 *	SYSCALL() for the same reason (execve.s is the closest).
 */
/*
 *	PSEUDO, not the Syscall macro: the libc name is exect, the SYSTEM CALL
 *	is execve.  Using the Syscall macro with exect would name SYS_exect,
 *	which nothing defines -- measured as "exect.s references SYS_exect,
 *	which nothing defines".
 *
 *	The macro names are deliberately not spelled with parentheses here:
 *	tools/check_sysent.py scans these files as TEXT, and a macro call
 *	inside a comment is indistinguishable from a stub.  Measured: this
 *	comment made the gate report "libc names 1 syscalls with no
 *	implementation" -- a false alarm caused by documentation.
 */
PSEUDO(exect,execve)
	ret
