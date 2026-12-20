/*
 * f77as.s -- one instance of every assembly form f77pass1 emits.
 *
 * F2 of the Fortran plan (AFORTPLAN1 6.F2, task 2): "one hand-written file
 * that contains one instance of every instruction and directive the front
 * end emits, and a gate stage that assembles it.  This is the equivalent of
 * the C self-test, but at the assembler boundary: it needs no target OS."
 *
 * Every instruction below appears in i386.c, i386x.c or putpcc.c after the
 * F2 translation; F77SURFACE.md is the table and the argument.  The gate
 * assembles this file and requires all of it.
 *
 * TWO THINGS IT HAS TO PROVE THAT "IT ASSEMBLED" DOES NOT.
 *
 * 1. THE FRAME SYMBOL RESOLVES.  An undefined symbol ASSEMBLES: `subl
 *    $LF0,%esp' with LF0 never defined produces a relocation and no error,
 *    and only the link fails.  So LF0 is referenced at the TOP and defined
 *    by `.set' at the BOTTOM, which is the real shape -- f1's eobl2() emits
 *    the .set at FRBRAC, after the prologue has already used the symbol.
 *    The gate removes the `.set' and requires the result to differ, which
 *    is how it knows the definition is doing work.
 *
 * 2. THE DOUBLE TEST IS THE x87 ONE.  `tstd' became fldl/ftst/fstsw/sahf/
 *    fstpl, and if any of those five did not assemble the arithmetic IF on
 *    a DOUBLE PRECISION value would be the first thing to break.  They are
 *    here as a group so a failure names the group.
 */

	.text
	.globl	_MAIN_
	.stabs	"fm001.f",0x64,0,0,0
	.align	2

_MAIN_:
/* THE FRAME, in the order prsave() emits it.  On the VAX this was the entry
 * mask (`.word LWM0') and then `subl2 $LF0,sp' and nothing more, because
 * `calls' had already saved the registers the mask named.  i386 has no entry
 * mask, so the three callee-saved registers are pushed here by hand, and
 * `subl' comes after them.  The size is defined later, at the bottom. */
	pushl	%ebp
	movl	%esp,%ebp
	pushl	%ebx
	pushl	%esi
	pushl	%edi
	subl	$LF0,%esp

/* Branch and call: jbr/jsb became jmp/call. */
	jmp	L1
	call	_mcount
L1:

/* movab Lx,r0 became leal. */
	leal	L2,%eax

/* addl3 $n,fp,ap built an argument pointer; i386 has no three-operand add,
 * and no argument pointer, so this is an lea into a scratch register. */
	leal	12(%ebp),%eax

/* One step of mvarg: memory to register to memory, because i386 cannot move
 * memory to memory. */
	movl	4(%ebp),%eax
	movl	%eax,8(%ebp)

/* The tstl / tstw branches: a sign test is a compare against zero. */
	cmpl	$0,%eax
	jl	L3
	je	L4
	jmp	L5
L3:
L4:
L5:
	cmpl	$0,%eax
	jl	L3
	cmpl	$0,%eax
	jl	L3
/* The 16-bit test, `tstw' before the translation. */
	cmpw	$0,%ax
	jl	L3

/* Computed GOTO: `casel r0,$1,$n-1' was a VAX instruction, and this is the
 * i386 replacement -- a bounds check, a scale, a table base and an indirect
 * jump.  `ja' is the unsigned above that makes one comparison cover both
 * ends (a negative difference is huge unsigned); `shll' turns the index into
 * a byte offset; `addl' forms the entry address.
 *
 * NOTE the two steps at the end: the entry is LOADED and then jumped
 * through, because `jmp *tab(,%eax,4)' does not assemble here.  That form
 * appearing in this file would be the bug, so it is not. */
	cmpl	$1,%eax
	jb	L3
	cmpl	$3,%eax
	ja	L3
	shll	$2,%eax
	addl	$LGT,%eax
	movl	(%eax),%eax
	jmp	*%eax
	.align	2
LGT:
	.long	L3
	.long	L3
	.long	L3

/* The SINGLE test, which prarif needs for a REAL.  `fldl' here read eight
 * bytes out of a four-byte slot and turned -1.5f into a positive denormal --
 * see HISTORY.  Both widths, so the group cannot rot in one of them. */
	flds	-64(%ebp)
	fstps	-64(%ebp)

/* The DOUBLE test: tstd became these five.  Grouped so a failure names the
 * group rather than one instruction of it. */
	fldl	-64(%ebp)
	ftst
	fstsw
	sahf
	fstpl	-64(%ebp)
	jb	L3
	je	L4
	jmp	L5

/* The BSS base load (`movl $v.1,%ecx') was F2 scaffolding and is GONE: it
 * pointed at a locals block that i386 does not use, because locals are at
 * negative %ebp offsets.  Nothing emits it any more, so nothing is checked
 * for it here -- the .lcomm below is still emitted and still assembled. */

/* Data and storage, one of each width and kind the front end uses. */
L2:
	.word	L2
	.long	L2
	.byte	00,00
	.space	4
	.lcomm	v.1,4

/* The computed-GOTO table: a list of offsets, exactly as vaxgoto emits.
 * The dispatch that reaches it is F3's (prcmgoto refuses). */
/* The table's entries are plain label words: an expression difference
 * between two local labels is not something this assembler's .word takes,
 * and the VAX form `L%d-L%d' only exists to make a position-independent
 * table on a machine that wants one.  Offsets within a section are what
 * the dispatch needs, and a label is enough. */
vaxgoto_table:
	.word	L2
	.word	L3

/* THE EPILOGUE, in the order goret() emits it.  `leal -12(%ebp),%esp' is
 * not decoration: %esp is below the frame here, so without it the three pops
 * read the bottom of the local area and the CALLER's %ebx/%esi/%edi are
 * replaced with whatever was there. */
	leal	-12(%ebp),%esp
	popl	%edi
	popl	%esi
	popl	%ebx
	leave
	ret

/*
 * The frame size, at the END of the function -- the real shape.  Referenced
 * above, defined here, so the gate's differential test has something real
 * to check.  Defining it at the top would test the easier case and would
 * pass even if forward references did not work.
 */
	.set	LF0,12
