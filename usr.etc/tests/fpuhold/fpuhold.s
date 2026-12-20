/*
 * fpuhold.s -- the x87 half of fpuhold(1).
 *
 *	fpuload()	put eight exact values on the stack (all of it)
 *	fpuspin(n)	burn n iterations touching nothing but %ecx
 *	fpuget()	pop all six into the C globals, top of stack first
 *
 *	The constants are written as bytes rather than left to the
 *	assembler's floating-point syntax: they have to be exact, and a
 *	silently wrong constant would turn this test into one that passes on
 *	a broken machine.  Each is an exact binary fraction.
 *
 *	%ecx is caller-saved in this ABI, so burning it costs nothing.
 */

	.text
	.globl	_fpuload
	.globl	_fpuspin
	.globl	_fpuget

_fpuload:
	fldl	_fpv1
	fldl	_fpv2
	fldl	_fpv3
	fldl	_fpv4
	fldl	_fpv5
	fldl	_fpv6
	fldl	_fpv7
	fldl	_fpv8			/* the stack is now FULL */
	ret

_fpuspin:
	movl	4(%esp),%ecx
	testl	%ecx,%ecx
	jle	2f
1:
	decl	%ecx
	jnz	1b
2:
	ret

/*
 *	Popping in load order reversed: st(0) is the last value loaded, so
 *	fpout0 gets v8 and fpout7 gets v1.
 */
_fpuget:
	fstpl	_fpout0
	fstpl	_fpout1
	fstpl	_fpout2
	fstpl	_fpout3
	fstpl	_fpout4
	fstpl	_fpout5
	fstpl	_fpout6
	fstpl	_fpout7
	ret

	.data
	.align	2
_fpv1:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0xf8,0x3f	/*  1.5 */
_fpv2:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x04,0x40	/*  2.5 */
_fpv3:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x12,0x40	/*  4.5 */
_fpv4:	.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x21,0x40	/*  8.5 */
_fpv5:	.byte	0x00,0x00,0x00,0x00,0x00,0x80,0x30,0x40	/* 16.5 */
_fpv6:	.byte	0x00,0x00,0x00,0x00,0x00,0x40,0x40,0x40	/* 32.5 */
_fpv7:	.byte	0x00,0x00,0x00,0x00,0x00,0x20,0x50,0x40	/* 64.5 */
_fpv8:	.byte	0x00,0x00,0x00,0x00,0x00,0x10,0x60,0x40	/* 128.5 */
