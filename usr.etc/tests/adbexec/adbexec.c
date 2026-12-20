/*
 * adbexec -- can adb run a program and stop at a breakpoint in it?
 *
 *	`:r' is the command everyone tries first, and it could not work:
 *	doexec() calls exect(), and opset.c defined exect() to return -1 with a
 *	comment claiming 4.3BSD had removed exect(2).  It had not -- exect(3) is
 *	an ordinary libc wrapper -- so the stub made `:r' print the program name
 *	as an error and exit.
 *
 *	Breakpoints had two problems of their own:
 *
 *	  - i386's int3 is a TRAP: the saved pc is one past the breakpoint, so
 *	    scanbkpt(userpc) missed and adb resumed in the middle of the
 *	    original instruction;
 *	  - readregs() looped 24 times over an 18-entry table, writing garbage
 *	    offsets into `u' from past the end of the array.
 *
 *	WHAT THIS MEASURES.  /bin/axprog prints the address of its own `mark'
 *	when asked, so the breakpoint can be set without a symbol table (the
 *	medium used to strip every binary; it now keeps symbols, so a name
 *	would work too, but a typed address keeps this test about the
 *	breakpoint and not about symbol lookup).  The session is then
 *
 *	    :b 0x<mark>     break there
 *	    :r              run the program
 *	    $r              the registers at the stop
 *	    :c              let it finish
 *
 *	and the gate compares the `eip' adb prints with the address the shell
 *	echoed under ADBEXEC MARK, and requires `process terminated'.  So a
 *	pass means: adb started a program, stopped it at a breakpoint, showed
 *	the right pc, and ran it to the end.
 *
 *	The address is printed by the SHELL rather than by this program,
 *	because the shell is what learns it: it runs `axprog -a' first.
 */

#include <stdio.h>

extern	int	execl();
extern	int	write();
extern	void	exit();

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

main()
{

	put("ADBEXEC START\n");

	/*
	 *	ONE literal: K&R C has no adjacent string concatenation.
	 *
	 *	The command file is written by the shell, with >> appends, so
	 *	each adb command is one line of its own -- a single echo with
	 *	embedded newlines is not portable through this sh.
	 */
	/*
	 *	THREE SESSIONS, and the first one is the decisive experiment.
	 *
	 *	Session A sets the breakpoint and runs, with NO `:c` after it.  If
	 *	the breakpoint stops the program, the program's own "AXPROG DONE"
	 *	must never appear -- because without `:c` nothing resumes it.  If
	 *	it does appear, the breakpoint did not stop the program, and no
	 *	other observation can be trusted over this one.
	 *
	 *	Session B is the same breakpoint with `:c`, which must both stop
	 *	(adb says so) and let the program finish.
	 *
	 *	ONE literal: K&R C has no adjacent string concatenation.
	 */
	execl("/bin/sh", "sh", "-c",
	    "cd /tmp && A=`/bin/axprog -a` && echo ADBEXEC MARK $A && echo \"0x$A:b\" > stop.cmd && echo :r >> stop.cmd && echo '$r' >> stop.cmd && echo \"0x$A:b\" > go.cmd && echo :r >> go.cmd && echo '$r' >> go.cmd && echo :c >> go.cmd && echo ADBEXEC-STOP && /bin/adb /bin/axprog /bin/axprog < stop.cmd; echo ADBEXEC-GO && /bin/adb /bin/axprog /bin/axprog < go.cmd; echo ADBEXEC-DONE",
	    (char *)0);
put("ADBEXEC BUG-EXEC\n");
	exit(1);
}
