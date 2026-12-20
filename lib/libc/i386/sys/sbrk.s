/*
 * i386 sbrk — program break management.
 */
#include "SYS.h"

#define	SYS_brk		17

	/*
	 *	minbrk and curbrk carry the leading underscore because the
	 *	profiling runtime (mon.c / gmon.c) names minbrk from C; with
	 *	the underscore the assembly and C spellings are the same
	 *	symbol, as every other C-visible name here is.
	 */
	.globl	_end
	.globl	_minbrk
	.globl	_curbrk

	.data
_minbrk:	.long	_end
_curbrk:	.long	_end
	.text

ENTRY(sbrk)
	/*
	 *	sbrk(incr): the new break is _curbrk+incr, the syscall is asked
	 *	for it, and the OLD break is returned.
	 *
	 *	The stack shape matters and got broken here once.  brk's
	 *	argument must be one word above the stack pointer at the trap,
	 *	because that word is otherwise the return address -- so one
	 *	word of padding goes on top of the request.  Afterwards the
	 *	padding and the request are popped, and only then is
	 *	4(%esp) the caller's increment again.
	 *
	 *	An earlier version popped first and then read 4(%esp) to add
	 *	the increment to _curbrk: that read the *return address*, so
	 *	_curbrk became old_break + code_address, setbrk() made brkend
	 *	from it, and the shell's whole storage arena was nonsense.
	 *	The shell then read its input through garbage and died.
	 */
	movl	_curbrk,%eax	/* old break */
	addl	4(%esp),%eax	/* new break */
	pushl	%eax		/* the request */
	pushl	$0		/* padding: puts the request at 4(%esp) */
	movl	$SYS_brk,%eax
	SYSTRAP
	jb	1f
	popl	%ecx		/* padding */
	popl	%ecx		/* the new break */
	movl	%ecx,_curbrk
	movl	%ecx,%eax
	subl	4(%esp),%eax	/* old break = new - incr */
	ret
1:
	addl	$8,%esp
	jmp	cerror
