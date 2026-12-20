/*
 * SYS.h -- syscall stub macros for the i386 port.
 *
 * This follows 4.3BSD's own convention, which is the same on both of the
 * architectures that board carries:
 *
 *     VAX     err: jmp cerror; _x: .word 0; chmk $SYS_x; jcs err
 *     Tahoe   err: jmp cerror; _x: .word 0; kcall $SYS_x; jcs err
 *
 * One trap instruction takes the process into the kernel, the syscall
 * number travels with it, and the kernel reports failure by setting the
 * carry flag.  libc turns that into errno and -1.  The conventions map
 * across exactly:
 *
 *                          VAX 4.3BSD            i386 (here)
 *     trap                 chmk $SYS_x           int $0x80
 *     syscall number       in the instruction    %eax
 *     arguments            user stack, AP+4      user stack, ESP+4
 *     result               r0                    %eax
 *     second result        r1                    %edx
 *     failure              carry set, r0 = errno carry set, %eax = errno
 *
 * i386 cannot carry the call number in the trap instruction, so it goes
 * in %eax -- which is also where the result returns, exactly as r0 is on
 * the VAX.  Arguments are pushed right to left by the caller and the
 * kernel reads them from the user stack pointer, skipping one word: on
 * the VAX that word is the argument count that `calls` pushes, here it
 * is the return address that `call` pushes.  Both are at +4.
 *
 * There is no call gate here.  `lcall $7,$0` is the XENIX/386BSD
 * mechanism this tree started with, and it needs a GDT descriptor with a
 * chosen DPL that buys nothing over an interrupt gate; 4.3BSD has no
 * such concept, and on VAX and Tahoe the trap simply is the instruction.
 * Interrupt vector 0x80 is the conventional place to put it.
 *
 * The `__foo` aliases that used to be here are gone too.  They existed
 * because 386BSD's compiler and assembler each added an underscore; this
 * port's ccom emits `_foo` and the assembler adds nothing, so `__foo`
 * was an extra symbol that nothing referenced.
 *
 * See X86ABI.md, "System calls", for the kernel side of the contract.
 */

#include <sys/syscall.h>

#ifdef PROF
/*
 *	The profiling entry calls _mcount the same way the C compiler's
 *	prologue does (bin/pcc code.c): push the address of a per-function
 *	counter word, call _mcount, clean the argument off the stack.
 *	_mcount is a C function -- its symbol has the leading underscore --
 *	and reads the return addresses from the stack frame (see gmon.c).
 */
#define	ENTRY(x)	.globl _/**/x; .align 2; _/**/x:; \
			.data; 1:; .long 0; .text; pushl $1b; \
			call _mcount; addl $4,%esp
#else
#define	ENTRY(x)	.globl _/**/x; .align 2; _/**/x:
#endif PROF

/*
 *	SYSTRAP is the trap itself, named once so the mechanism appears in
 *	exactly one place.  Hand-written stubs use it too.
 */
#define	SYSTRAP		int $0x80

#define	SYSCALL(x)	err: jmp cerror; ENTRY(x); movl $SYS_/**/x,%eax; \
			SYSTRAP; jb err

#define	PSEUDO(x,y)	ENTRY(x); movl $SYS_/**/y,%eax; SYSTRAP

#define	CALL(x,y)	call _/**/y; addl $4*x,%esp

	.globl	cerror
