/*
 * bcopy.s -- bcopy(src, dst, len)
 *
 * 4.3BSD keeps this in the machine's directory (gen/gen.vax/bcopy.s) and
 * implements it with the machine's block-move instruction: movc3 on the
 * VAX, `rep movsb` here.  The C version in gen/bcopy.c is *not* portable --
 * it contains
 *
 *	*((long *)dst)++ = *((long *)src)++;
 *
 * which parses as incrementing a cast, and neither this compiler nor the
 * VAX's own cc accepts it.  That file was never compiled on any machine;
 * every 4.3BSD system supplied bcopy this way instead.
 *
 * The overlap rule is 4.3BSD's: bcopy is safe when the regions overlap and
 * dst > src, so the copy runs backwards in that case.  It has no return
 * value, unlike memcpy.
 *
 * Written with plain addressing and simple mnemonics deliberately: the
 * first version used `js` and leal with two registers, and neither is a
 * form this assembler accepts.
 */

#include "SYS.h"

ENTRY(bcopy)
	/*
	 * %esi and %edi are callee-saved, and this routine uses both as
	 * scratch: src in %esi, dst in %edi, because rep movsb takes its
	 * operands there and nowhere else.
	 *
	 * The VAX original in gen/gen.vax/bcopy.s needs no prologue for
	 * this.  movc3 takes its arguments from a descriptor and clobbers
	 * only r0-r5, which are caller-saved on the VAX.  Translating the
	 * instruction without translating that fact is a silent error: the
	 * caller's registers come back holding a string pointer and a
	 * destination pointer, and _doprnt -- which keeps the FILE in %edi
	 * across call _bcopy -- then writes through an address that used to
	 * be a buffer.  That is what broke sprintf.
	 */
	pushl	%esi
	pushl	%edi
	movl	12(%esp),%esi		# src
	movl	16(%esp),%edi		# dst
	movl	20(%esp),%ecx		# len
	testl	%ecx,%ecx
	jle	9f
	cmpl	%esi,%edi
	jb	1f			# dst < src: forward is safe
	je	9f			# same address: nothing to do

	/*
	 * dst > src and they may overlap, so copy from the end downwards.
	 * An explicit loop rather than `std`/`rep movsb`: the direction flag
	 * is global state, and leaving it set by accident would break every
	 * later string instruction in the process.
	 */
	addl	%ecx,%esi
	addl	%ecx,%edi
2:	testl	%ecx,%ecx
	jle	9f
	decl	%esi
	decl	%edi
	movb	(%esi),%al
	movb	%al,(%edi)
	decl	%ecx
	jmp	2b

1:	cld
	rep
	movsb
9:	popl	%edi
	popl	%esi
	ret
