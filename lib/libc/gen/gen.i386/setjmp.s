/*
 * setjmp.s — i386 setjmp/longjmp for 386BSD
 *
 * jmp_buf layout (offsets from env pointer):
 *   0: return address (where setjmp was called from)
 *   4: %ebx
 *   8: %esp
 *  12: %ebp
 *  16: %esi
 *  20: %edi
 *
 * setjmp(env) returns 0 after saving context.
 * longjmp(env, val) restores context, returns val (or 1 if val==0).
 */

	.text
	.globl	_setjmp
	.globl	_longjmp

_setjmp:
	movl	4(%esp),%ecx	/* env pointer */
	movl	(%esp),%edx	/* return address */
	movl	%edx,0(%ecx)	/* save return addr */
	movl	%ebx,4(%ecx)	/* save %ebx */
	movl	%esp,8(%ecx)	/* save %esp (before ret would pop) */
	movl	%ebp,12(%ecx)	/* save %ebp */
	movl	%esi,16(%ecx)	/* save %esi */
	movl	%edi,20(%ecx)	/* save %edi */
	xorl	%eax,%eax	/* return 0 */
	ret

_longjmp:
	movl	4(%esp),%edx	/* env pointer */
	movl	8(%esp),%eax	/* return value */
	movl	0(%edx),%ecx	/* saved return address */
	movl	4(%edx),%ebx	/* restore %ebx */
	movl	8(%edx),%esp	/* restore %esp */
	movl	12(%edx),%ebp	/* restore %ebp */
	movl	16(%edx),%esi	/* restore %esi */
	movl	20(%edx),%edi	/* restore %edi */
	cmpl	$0,%eax		/* if val == 0 */
	jne	1f
	movl	$1,%eax		/* return 1 instead */
1:	movl	%ecx,(%esp)	/* place return addr on stack */
	ret			/* jump to saved return address */
