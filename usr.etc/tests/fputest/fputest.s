/*
 * fputest.s -- read and write the x87 control word.
 *
 *	The test driver is C; these two are here because the control word is
 *	the one piece of x87 state a C program cannot reach.  Written as raw
 *	bytes rather than mnemonics for the same reason locore.s writes the
 *	control registers that way: the encodings are fixed by the
 *	architecture and do not depend on what this assembler's table
 *	happens to carry.
 *
 *		fnstcw mem16	D9 /7		D9 38 for (%eax)
 *		fldcw  mem16	D9 /5		D9 28 for (%eax)
 *
 *	Both are x87 instructions, so both trap with cr0.TS set -- which is
 *	the point: calling fpu_getcw() right after a context switch is what
 *	makes the kernel restore this process's state before it reads it.
 */
	.text
	.globl	_fpu_getcw
	.globl	_fpu_setcw

_fpu_getcw:
	movl	4(%esp),%eax
	.byte	0xD9, 0x38		/* fnstcw (%eax) */
	ret

_fpu_setcw:
	movl	4(%esp),%eax
	.byte	0xD9, 0x28		/* fldcw (%eax) */
	ret
