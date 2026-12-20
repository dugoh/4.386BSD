#include "SYS.h"

#define	SYS_brk		17

	.globl	_curbrk
	.globl	_minbrk

ENTRY(brk)
	movl	4(%esp),%eax
	cmpl	_minbrk,%eax
	jae	1f
	movl	_minbrk,%eax
1:
	/*
	 *	THE ARGUMENT GOES AT 4(%esp) AT THE TRAP, not 0(%esp).
	 *
	 *	The dispatcher points u_ap one word past the user's trap-time
	 *	stack pointer -- user.c does "ap++" with the note that arg1 is
	 *	at 4(%esp) -- because on a normal call that word is the return
	 *	address that `call' pushed.
	 *
	 *	This pushed the request alone, so the first argument was read
	 *	from 4(%esp) AFTER that push: the return address.  brk() was
	 *	asking the kernel to set the break to an address inside the
	 *	program's own text, and sort(1), whose startup is
	 *
	 *		while((int)brk(ep) == -1) ep -= 512;
	 *
	 *	never came back out of it.  sbrk.s has pushed this padding
	 *	all along and says why; brk.s was written separately and did
	 *	not.
	 */
	pushl	%eax		/* the request */
	pushl	$0		/* padding: puts the request at 4(%esp) */
	movl	$SYS_brk,%eax
	SYSTRAP
	jb	2f
	popl	%ecx		/* padding */
	popl	%ecx		/* the new break */
	/*
	 *	Two instructions, not one.  "movl %ecx,_curbrk" is fine, but
	 *	the value must go through a register either way: a
	 *	memory-to-memory move has no encoding on x86, and this
	 *	assembler once accepted one and encoded something else, so
	 *	_curbrk never received the new break.
	 */
	movl	%ecx,_curbrk
	xorl	%eax,%eax
	ret
2:
	addl	$8,%esp
	jmp	cerror
