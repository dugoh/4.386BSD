/*
 * execle -- execve with the environment given at the end of the argument list.
 *
 *	execle(file, arg0, arg1, ..., (char *)0, envp)
 *
 * This is 4.3BSD's lib/libc/vax/sys/execle.s, written in C because the
 * assembly cannot be translated and the trap conventions differ:
 *
 *	movl	(ap),r0			; the VAX passes the argument count
 *	pushl	(ap)[r0]		; so envp is the last argument
 *	pushab	8(ap)			; and argv starts at ap+8
 *	pushl	4(ap)
 *	calls	$3,_execve
 *
 * i386's int $0x80 carries no count, so "the last argument" is not
 * addressable: argv has to be walked to its NULL terminator and the word
 * after it taken as envp, which is the same thing the VAX instruction does
 * by different means.
 *
 * The port had a hand-written i386 stub that took &arg1 as envp -- the word
 * holding the *first* argument, not the last -- so
 *
 *	execle("/etc/halt", "halt", "-l", nosync, 0, 0)
 *
 * passed {"-l", 0} as the environment, and a call with arguments never
 * passed the environment the caller wrote at all.  shutdown(8) uses exactly
 * that shape to run halt(8) at the end of its countdown, and the effect was
 * that `shutdown -h now' printed its message, failed to exec, and killed
 * init instead -- a halt with no sync, every time.
 */

/*
 *	execve is declared here rather than assumed.
 *
 *	The function calls it and the compiler has to know it returns int
 *	and takes three pointers.  Without a declaration ccom treats it as
 *	an implicit int function taking whatever it is handed, which is
 *	wrong for a variadic-looking call whose third argument is a char **
 *	-- and this file, alone in i386/sys, was the one that failed to
 *	compile inside the recursive build while the same file compiled in
 *	the per-directory check.  The declaration removes the difference
 *	between the two, and it is what the file should have had.
 */
extern int execve();

execle(name, arg0)
	char *name, *arg0;
{
	register char **argp;

	argp = &arg0;
	while (*argp++)
		;
	/*
	 *	*argp, not argp.
	 *
	 *	The walk stops ON the NULL, and the post-increment leaves argp
	 *	pointing at the word AFTER it -- which is the caller's last
	 *	argument, the environment pointer itself.  Passing argp passes
	 *	the ADDRESS of that word, so execve treats the pointer as a
	 *	character string: it reads the array's own bytes as text, and
	 *	the child gets one environment entry made of three addresses.
	 *
	 *	Measured, and it cost the login.  getty hands login its
	 *	environment this way --
	 *
	 *		execle(LO, "login", "-p", name, (char *) 0, env);
	 *
	 *	-- and the -p makes login keep it, so the shell inherited
	 *	"H\x7f\x7f\x02S\x7f\x7f\x02v\x7f\x7f\x02" and reported
	 *	that it is not an identifier.  Four earlier theories about the
	 *	console, vhangup and the compiler were all wrong; the value in
	 *	a register was one word off.
	 *
	 *	Upstream does this in assembly, and gets it right:
	 *
	 *		movl	(ap),r0		# argument count
	 *		pushl	(ap)[r0]	# the LAST argument's VALUE
	 *
	 *	which is *argp by another means.
	 */
	return (execve(name, &arg0, *argp));
}
