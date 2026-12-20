/*
 * fpucore.s -- load the x87 control word from *p.
 */
	.text
	.globl	_fpu_setcw
_fpu_setcw:
	movl	4(%esp),%eax
	.byte	0xD9, 0x28		/* fldcw (%eax) */
	ret
