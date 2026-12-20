/*
 * moncrt0.s -- C runtime startup for profiling (-p and -pg), i386.
 *
 *	The same startup as crt0.s with two profiling steps wrapped round
 *	main: monstartup(&eprol, &_etext) before main, and monitor(0) on the
 *	way out to flush the profile.  The release's crt0.c does both under
 *	MCRT0; this is that shape in the port's assembly.
 *
 *	This file is linked relocatably with mon.o to make mcrt0.o (prof,
 *	-p) and with gmon.o to make gcrt0.o (gprof, -pg):
 *
 *		mcrt0.o = moncrt0.o + mon.o
 *		gcrt0.o = moncrt0.o + gmon.o
 *
 *	so one startup serves both runtimes.
 *
 *	_exit IS REDEFINED HERE.  libc's exit(code) is what crt0 calls after
 *	main returns, and a program may call exit() itself at any point; the
 *	profile must be written either way.  Upstream's MCRT0 crt0.c defines
 *	exit() in the crt0 object for exactly this reason.  The wrapper calls
 *	monitor(0) -- which for mon.c writes mon.out and for gmon.c writes
 *	gmon.out -- then the release's _cleanup() and _exit().
 *
 *	eprol marks the low end of the profiled text; _etext, the linker's
 *	end-of-text symbol, is the high end.  All of the program's own
 *	text follows this startup in the link (crt0.o is the first file on
 *	ld's line).
 */
	.text
	.byte	0x00, 0xc0, 0x00, 0xc0
	.align	2
	.globl	start
	.globl	_environ
	.globl	_exit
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

	/*
	 * Push main's arguments first, then call monstartup: the stack
	 * below them is the call's, and the three arguments survive the
	 * call untouched above its frame.
	 */
	pushl	%edx		/* environ */
	pushl	%ecx		/* argv */
	pushl	%eax		/* argc */
eprol:
	pushl	$_etext
	pushl	$eprol
	call	_monstartup
	addl	$8,%esp
	call	_main
	addl	$12,%esp	/* clean up 3 args */
	pushl	%eax
	call	_exit
	ret

/*
 * exit(code) -- the profiling exit.  Defined here so the crt0 object
 * provides it ahead of libc's exit.o in the archive search order.
 */
_exit:
	pushl	%ebp
	movl	%esp,%ebp
	pushl	$0
	call	_monitor
	addl	$4,%esp
	call	__cleanup
	pushl	8(%ebp)
	call	__exit
	ret

	.data
	.align	2
_environ:
	.long	0
