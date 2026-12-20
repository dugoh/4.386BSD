/*
 * kdbk -- can adb -k read a live kernel?
 *
 *	The port has had /dev/mem and /dev/kmem since the beginning
 *	(i386/mem.c, major 7, minors 0 and 1) and the medium creates both
 *	nodes, so `adb -k /vmunix /dev/mem' was reading real kernel memory
 *	long before anyone checked.  This checks, and it is written to fail
 *	loudly rather than to say "it did not crash".
 *
 *	THREE CLAIMS, each of which can only be true if the machinery behind
 *	it is:
 *
 *	  _msgbuf must read MSG_MAGIC, 0x063061.
 *		That exercises the SYMBOL TABLE (the name has to resolve), the
 *		CORE MAP (the address has to be readable through /dev/mem) and
 *		the DEVICE (mem.c's read path).  It is not a value adb could
 *		invent: msgbuf.h defines it and the kernel wrote it at boot.
 *
 *	  _boottime must read a plausible time.
 *		Non-zero is the test.  A zero would mean the read reached the
 *		wrong place, since boottime is set by the clock early in boot
 *		and never cleared.
 *
 *	  _main?ia must DISASSEMBLE.
 *		This is the one the map fix was for.  adb's text map is built
 *		from the symbol file's base, and it was hardcoded to USRTEXT --
 *		so the map covered 0x2000000..0x2071980 while every kernel
 *		symbol sat at 0x1xxxxx, and this answered "text address not
 *		found".  Data reads worked the whole time, because the core
 *		map accepts any address; only the text map had to be right.
 *		A pass means kernel text can be read and decoded.
 *
 *	THE EVIDENCE IS THE TRANSCRIPT.  This program prints its own markers
 *	and lets adb's output go to the console, so the gate greps for the
 *	magic number and the mnemonic rather than trusting an exit status --
 *	which is what adbexec does and for the same reason.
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

	put("KDBK START\n");

	/*
	 *	ONE literal: K&R C has no adjacent string concatenation, and the
	 *	command file is built with >> so each adb command is one line.
	 *
	 *	`$q' ends the session; without it adb reads the terminal and the
	 *	boot harness waits for input that never comes.
	 */
	execl("/bin/sh", "sh", "-c",
	    "cd /tmp && echo _msgbuf/x > k.cmd && echo _boottime/x >> k.cmd && echo '_main?ia' >> k.cmd && echo '$q' >> k.cmd && echo KDBK-SESSION && /bin/adb -k /vmunix /dev/mem < k.cmd; echo KDBK-DONE",
	    (char *)0);
	put("KDBK BUG-EXEC\n");
	exit(1);
}
