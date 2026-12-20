/*
 * fpusig.s -- the x87 half of fpusig(1).
 *
 *	fpucwget(int *p)	fnstcw
 *	fpucwset(int *p)	fldcw
 *	fpuload()		fill the stack with eight exact values
 *	fpuget()		pop them into got0..got7, top first
 *	fpuclobber(int *p)	the handler: change the control word and
 *				fill every register with 1.0
 *
 *	The constants are bytes rather than assembler floating-point syntax
 *	so that they are exactly right; they were checked against IEEE-754
 *	before being written down.
 */

	.text
	.globl	_fpucwget
	.globl	_fpucwset
	.globl	_fpuload
	.globl	_fpuget
	.globl	_fpuclobber

_fpucwget:
	movl	4(%esp),%eax
	fnstcw	(%eax)
	ret

_fpucwset:
	movl	4(%esp),%eax
	fldcw	(%eax)
	ret

_fpuload:
	fldl	_fpw1
	fldl	_fpw2
	fldl	_fpw3
	fldl	_fpw4
	fldl	_fpw5
	fldl	_fpw6
	fldl	_fpw7
	fldl	_fpw8			/* the stack is now full */
	ret

_fpuget:
	fstpl	_got0
	fstpl	_got1
	fstpl	_got2
	fstpl	_got3
	fstpl	_got4
	fstpl	_got5
	fstpl	_got6
	fstpl	_got7
	ret

/*
 *	The handler's damage: a different rounding mode, and eight ones on
 *	a stack that is already full -- so every one of the interrupted
 *	values is pushed off if the kernel has not saved them.
 */
_fpuclobber:
	movl	4(%esp),%eax
	fldcw	(%eax)
	fld1
	fld1
	fld1
	fld1
	fld1
	fld1
	fld1
	fld1
	ret

	.data
	.align	2
_fpw1:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0xf8,0x3f	/*   1.5 */
_fpw2:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x04,0x40	/*   2.5 */
_fpw3:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x12,0x40	/*   4.5 */
_fpw4:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x21,0x40	/*   8.5 */
_fpw5:	.byte	0x00,0x00,0x00,0x00,0x00,0x80,0x30,0x40	/*  16.5 */
_fpw6:	.byte	0x00,0x00,0x00,0x00,0x00,0x40,0x40,0x40	/*  32.5 */
_fpw7:	.byte	0x00,0x00,0x00,0x00,0x00,0x20,0x50,0x40	/*  64.5 */
_fpw8:	.byte	0x00,0x00,0x00,0x00,0x00,0x10,0x60,0x40	/* 128.5 */
