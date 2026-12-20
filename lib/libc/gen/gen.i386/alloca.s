/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)alloca.s	5.3 (Berkeley) 3/9/86
 */

/*
 * alloca -- automatic storage in the caller's frame, for the i386.
 *
 *	4.3BSD keeps this in lib/libc/gen/gen.vax/alloca.s because it cannot
 *	be written in C: the storage has to be released by the CALLER's
 *	return, and a C function cannot move its caller's stack pointer.
 *	This port had no i386 version, so the linker answered
 *	"Undefined: _alloca" for ucb/20b.c and nothing else in the tree
 *	happened to call it.
 *
 *	WHY THE CALLER'S RETURN RELEASES IT.  This code generator gives every
 *	function a frame pointer -- the prologue is
 *
 *		pushl	%ebp
 *		movl	%esp,%ebp
 *
 *	and the epilogue is
 *
 *		leal	-12(%ebp),%esp
 *		...
 *		leave
 *
 *	So %esp is restored from %ebp on return no matter what moved it in
 *	between, and storage taken out of %esp is gone at exactly the moment
 *	alloca promises.  On a compiler that returned %esp from an internal
 *	counter instead, this routine would have to walk frame chains.
 *
 *	THE RETURN ADDRESS HAS TO BE CARRIED, AND THE CALLER'S OWN CLEANUP
 *	HAS TO LAND AT THE BLOCK'S BASE.  This compiler is cdecl: the caller
 *	pushes the size, calls, and then does `addl $4,%esp' (generated as
 *	"addl $4,%esp # gc=4").  After that addl, %esp must be at the BASE
 *	of the new block, or the next pushed argument overwrites the block's
 *	first word.  Popping the argument here (as the first i386 version of
 *	this file did) makes the caller's addl pop the word ABOVE the block
 *	instead: %esp ends four bytes into the block, and the next call
 *	clobbers it.  Measured by the two-alloca test in shelltest's cc
 *	group: the second alloca's pushed argument is written over a[0].
 *
 *	So the sequence is: pop the return address and the size (which
 *	takes the argument out of the frame, so the caller's addl is the
 *	cleanup that puts %esp at the block base); subtract and align; the
 *	block base goes in %eax; then leave the return address EIGHT bytes
 *	below the base so `ret' leaves %esp four below the base and the
 *	caller's addl $4 lands exactly on it.
 *
 *	4-BYTE ALIGNMENT, as the VAX original has: `bicl2 $3,sp' clears the
 *	low two bits.  The same instruction on this machine is `andl
 *	$0xfffffffc'.  The size is rounded up first so the caller gets at
 *	least what it asked for.
 */

#include "SYS.h"

	.globl	_alloca

_alloca:
	popl	%edx			# return address
	popl	%ecx			# size requested
	addl	$3,%ecx
	andl	$0xfffffffc,%ecx
	subl	%ecx,%esp
	andl	$0xfffffffc,%esp	# 4-byte align, as bicl2 $3,sp
	movl	%esp,%eax		# the block
	subl	$8,%esp		# ret at base-8 -> after ret, esp=base-4
	movl	%edx,0(%esp)		# the caller's addl $4 then lands on base
	ret
