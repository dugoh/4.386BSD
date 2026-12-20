/*
 * fpuinit.s -- read and write the x87 control word.
 *
 *	fpucwget(int *p)	fnstcw (%p)  -- two bytes written
 *	fpucwset(int *p)	fldcw  (%p)  -- two bytes read
 *
 *	The high half of the caller's int is untouched by fnstcw, which is
 *	why the C side masks.  Both are ordinary unprivileged instructions;
 *	each still takes #NM if CR0.TS is armed, which is the point of
 *	asking for them first thing in the child.
 */

	.text
	.globl	_fpucwget
	.globl	_fpucwset

_fpucwget:
	movl	4(%esp),%eax
	fnstcw	(%eax)
	ret

_fpucwset:
	movl	4(%esp),%eax
	fldcw	(%eax)
	ret
