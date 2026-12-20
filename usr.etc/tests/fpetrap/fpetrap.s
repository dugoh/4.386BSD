/*
 * fpetrap.s -- the x87 half: control word, fnclex, and 0.0 / 0.0.
 *
 *	Everything here is written as bytes.  These encodings have no
 *	assembler mnemonic in this port (the fnsave/frstor case in
 *	locore.s is the same), and a wrong encoding does not fail to
 *	compile -- it silently does nothing, or the wrong thing.  Each
 *	comment names the instruction the bytes encode so they can be
 *	checked by eye.
 */

	.text
	.globl	_fpe_cwset
	.globl	_fpe_cwget
	.globl	_fpe_clear
	.globl	_fpe_divzero

_fpe_cwset:
	movl	4(%esp),%eax
	.byte	0xD9, 0x28		/* fldcw (%eax) */
	ret

_fpe_cwget:
	movl	4(%esp),%eax
	.byte	0xD9, 0x38		/* fnstcw (%eax), two bytes */
	ret

_fpe_clear:
	.byte	0xDB, 0xE2		/* fnclex: drop the latched exception */
	ret

/*
 *	fpe_divzero(double *out) -- 1.0 / 0.0, then fwait.
 *
 *	WHY THE `fwait'.  An x87 exception has to be reported at a
 *	synchronising point: that is what the waiting forms of the x87
 *	instructions are for, and `fwait' is the one with no other job.  The
 *	divide itself only latches the status bit.
 *
 *	WHY 1.0 / 0.0 AND NOT 0.0 / 0.0.  Both are errors, but this
 *	emulator classifies a divide by zero as the ZERO-DIVIDE exception
 *	rather than the invalid-operation one (target-i386/op_helper.c:
 *	helper_fdiv sets FPUS_ZE when the divisor is 0.0).  The test
 *	unmasks zero-divide to match.  Which bit is set is the emulator's
 *	business; the kernel path under test -- vector 16 becoming SIGFPE
 *	with T_ARITHTRAP -- does not depend on which exception it was.
 *
 *	THE ORDER MATTERS and the first version had it backwards.
 *	`fdivp %st,%st(1)' computes st(1) / st(0) and pops, so the DIVIDEND
 *	has to be loaded first and the DIVISOR second: fld1 then fldz gives
 *	st(1)=1.0 and st(0)=0.0, which is 1.0/0.0.  Written the other way it
 *	computed 0.0/1.0 -- a silent zero, no exception, and the test
 *	reported "no-signal" against a kernel that was working.
 */
_fpe_divzero:
	movl	4(%esp),%eax
	.byte	0xD9, 0xE8		/* fld1:   st(0) = 1.0  (the dividend) */
	.byte	0xD9, 0xEE		/* fldz:   st(0) = 0.0, st(1) = 1.0 */
	.byte	0xDE, 0xF9		/* fdivp %st,%st(1) = 1.0 / 0.0 */
	.byte	0x9B			/* fwait: report it */
	.byte	0xDD, 0x18		/* fstpl (%eax) */
	ret
