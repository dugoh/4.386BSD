/*
 * crt0.s — i386 C runtime startup for 386BSD
 */
	.text
	.byte	0x00, 0xc0, 0x00, 0xc0
	.align	2
	.globl	start
	.globl	_environ
start:
	/*
	 * Stack: argc, argv[0], ..., argv[argc-1], NULL, envp[0], ...
	 *
	 * Compute envp = argv + (argc + 1) * 4
	 * Save argc and argv first.
	 */
	movl	(%esp),%eax	/* argc */
	leal	4(%esp),%ecx	/* argv */
	/* envp = argv + (argc + 1) * 4 */
	movl	%eax,%edx
	incl	%edx
	shll	$2,%edx
	addl	%ecx,%edx	/* envp in %edx */

	pushl	%ebp
	movl	%esp,%ebp

	/* Store environ pointer */
	movl	%edx,_environ

	/* Push main(argc, argv, environ) — right to left */
	pushl	%edx		/* environ */
	pushl	%ecx		/* argv */
	pushl	%eax		/* argc */
	call	_main
	addl	$12,%esp	/* clean up 3 args */

	/*
	 *	exit(main_return_value) -- and note WHICH exit.
	 *
	 *	PCC prefixes a C name with an underscore, so:
	 *
	 *		C `exit'  is the symbol `_exit'   <- wanted here
	 *		C `_exit' is the symbol `__exit'  <- not this one
	 *
	 *	This called `__exit', i.e. 4.3BSD's `_exit(2)', which does
	 *	not run _cleanup() and therefore never closes the stdio
	 *	streams.  A program whose output was BLOCK-buffered --
	 *	anything redirected to a file or a pipe -- lost all of it:
	 *	the process exited with the bytes still in the stdio buffer.
	 *
	 *	Output to the console still worked, because a tty is
	 *	line-buffered and the newline flushed it. That made the bug
	 *	invisible in every test that read output from the terminal,
	 *	and it is why the port's own ccom appeared to compile
	 *	nothing: run as `ccom < in > out' it produced a 0-byte file,
	 *	while `ccom < in' printed correct assembly.
	 *
	 *	4.3BSD's own vax crt0 (lib/libc/vax/csu/crt0.c) ends with
	 *
	 *		exit(main(kfp->kargc, argv, environ));
	 *
	 *	-- `exit', not `_exit'.  An earlier version of this comment
	 *	asserted the opposite; it was wrong, and the wrongness cost
	 *	five passes of hunting a compiler bug that was not there.
	 */
	pushl	%eax
	call	_exit
	ret

	.data
	.align	2
_environ:
	.long	0
