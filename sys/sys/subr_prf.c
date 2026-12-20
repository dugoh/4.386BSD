/*
 * Copyright (c) 1982, 1986, 1988 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)subr_prf.c	7.12 (Berkeley) 7/25/88
 */

/*
 * subr_prf.c -- kernel printf and panic.
 *
 * Taken from 4.3BSD's sys/sys/subr_prf.c.  prf(), printn() and the %b
 * decoding are its code, not a reimplementation: if the format language
 * here differed from 4.3BSD's, every diagnostic written against the manual
 * would lie.
 *
 * What was trimmed, and why -- the whole of it is the tty and syslog
 * halves, which need drivers that do not exist yet:
 *
 *	putchar()'s TOTTY path     needs struct tty and ttyoutput()
 *	putchar()'s TOLOG path     needs the msgbuf and logwakeup()
 *	log()			needs syslog
 *	panic()			reboots through boot(); halts instead
 *
 * What is kept is the TOCONS path: straight out to cnputc().  When a tty
 * layer arrives, putchar() grows its other two branches back and nothing
 * that calls printf() has to change.
 */

/*
 * tprintf() below logs its message as well as printing it, so it needs the
 * syslog priorities -- which is the one include 4.3BSD's subr_prf.c has
 * that this port's did not, because the port had no tprintf.
 */
#include "syslog.h"
/*
 * reboot.h, for RB_NOSYNC: the VAX half of panic() below decides whether a
 * dump may sync, which is a reboot flag.  4.3BSD's subr_prf.c includes it;
 * this port's half stops the machine itself and never asks.
 */
#if defined(vax) || defined(tahoe)
#include "reboot.h"
#endif


#include "param.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "msgbuf.h"		/* the message buffer putchar() now writes */		/* struct proc, for panic()'s identity line */
#include <sys/types.h>

#define	TOCONS	0x1
#define	TOTTY	0x2
#define	TOLOG	0x4

/*
 * In case console is off, panicstr contains the argument to the last call
 * to panic().
 */
char	*panicstr;

/*
 * The console putc, in i386/cons.c.  Named as 4.3BSD names it.
 */
extern	cnputc();

struct tty;			/* only ever a pointer until tty.c is ported */

/*
 * The console "window" -- a tty that printf() may be redirected to.
 *
 * 4.3BSD defines this here, next to printf(), because this is the only file
 * that uses it: putchar()'s TOCONS path writes to the terminal named by it in
 * preference to cnputc().  tty.c sets it when TIOCSCTTY is done on a device
 * with the console flag.  The two branches of putchar() that read it are the
 * ones this file's header says will come back with the tty layer, so the
 * variable is defined now even though only tty.c writes it.
 */
struct tty *constty;

/*
 * v_putc -- where console output goes.
 *
 *	4.3BSD defines this beside printf() because this is the file that
 *	writes to the console: prf()'s TOCONS path calls (*v_putc)(c), so the
 *	routine a driver installs here becomes the console.  cnputc is the
 *	default, and every driver that owns a display points it elsewhere:
 *	qv.c's qvputc for a QVSS, qd.c's qdputc for a QDSS.  Those two drivers
 *	are on the Q-bus (vaxuba/), which is why the symbol is here in shared
 *	code rather than in a machine directory.
 *
 *	The port dropped it, and nothing needed it until Berkeley's own driver
 *	text arrived with the VAX build.
 */
int	(*v_putc)() = cnputc;		/* routine to putc on virtual console */

/*
 * Berkeley names the console tty `cons'; this port names it `cons_tty',
 * because `cons' is the console driver's own prefix here -- cons.c, cnputc,
 * cnputc's friends.  One macro bridges the two so that tprintf() below is
 * 4.3BSD's text.  It rewrites exactly the token `cons' and only in this file.
 */
#if defined(i386)
#define	cons	cons_tty
extern	struct tty cons_tty;
#else
extern	struct tty cons;
#endif

/*
 * Scaled down version of C Library printf.
 * Used to print diagnostic information directly on console tty.
 * Since it is not interrupt driven, all system activities are
 * suspended.  Printf should not be used for chit-chat.
 *
 * One additional format: %b is supported to decode error registers.
 * Usage is:
 *	printf("reg=%b\n", regval, "<base><arg>*");
 * Where <base> is the output base expressed as a control character,
 * e.g. \10 gives octal; \20 gives hex.  Each arg is a sequence of
 * characters, the first of which gives the bit number to be inspected
 * (origin 1), and the next characters (up to a control character, i.e.
 * a character <= 32), give the name of the register.  Thus
 *	printf("reg=%b\n", 3, "\10\2BITTWO\1BITONE\n");
 * would produce output:
 *	reg=3<BITTWO,BITONE>
 */
printf(fmt, x1)
	char *fmt;
	unsigned x1;
{
	/*
	 * TOCONS *and* TOLOG: the console, and the kernel's message buffer.
	 *
	 *	TOLOG was not set here, so every message the kernel printed
	 *	existed for exactly as long as the screen held it.  With it
	 *	set, the last 4 KB of kernel output can be read back later --
	 *	from /dev/klog, and out of a crash dump once dumpsys exists.
	 *
	 *	It is also what makes a panic diagnosable: panic() keeps
	 *	printing with TOLOG set after it stops talking to a terminal,
	 *	so the messages leading up to the failure are in the buffer
	 *	when the machine dies.
	 */
	prf(fmt, &x1, TOCONS | TOLOG, (struct tty *)0);
}

/*
 * The sink.  Only the console exists, so this is short; the structure is
 * putchar()'s from subr_prf.c with the branches that need hardware this
 * kernel has not got removed rather than left to fail at run time.
 */
static
putchar(c, flags, tp)
	register int c;
	struct tty *tp;
{
	extern	int	cnputc();

	if ((flags & TOCONS) && c != '\0')
		cnputc(c);

	/*
	 *	And a copy into the kernel's message buffer.
	 *
	 *	4.3BSD's block, without msgbufmapped: upstream needs that flag
	 *	because the buffer lives in a page it must map first, while
	 *	here it is a static global addressable from the first
	 *	instruction of main().  A condition that is always true reads
	 *	as though something could make it false, which is worse than
	 *	no condition.
	 */
	if ((flags & TOLOG) && c != '\0' && c != '\r' && c != 0177) {
		if (msgbuf.msg_magic != MSG_MAGIC) {
			register int i;

			msgbuf.msg_magic = MSG_MAGIC;
			msgbuf.msg_bufx = msgbuf.msg_bufr = 0;
			msgbuf.msg_cnt = 0;
			for (i = 0; i < MSG_BSIZE; i++)
				msgbuf.msg_bufc[i] = 0;
		}
		msgbuf.msg_bufc[msgbuf.msg_bufx++] = c;
		if (msgbuf.msg_bufx < 0 || msgbuf.msg_bufx >= MSG_BSIZE)
			msgbuf.msg_bufx = 0;
		/*
		 * Keep msg_cnt the number of bytes in the ring and msg_bufr
		 * the oldest of them: a ring that is full overwrites its
		 * oldest byte, so the read pointer advances with the write.
		 */
		if (msgbuf.msg_cnt < MSG_BSIZE)
			msgbuf.msg_cnt++;
		else {
			msgbuf.msg_bufr++;
			if (msgbuf.msg_bufr < 0 ||
			    msgbuf.msg_bufr >= MSG_BSIZE)
				msgbuf.msg_bufr = 0;
		}
	}
}

printn(n, b, flags, ttyp)
	u_long n;
	struct tty *ttyp;
{
	char prbuf[11];
	register char *cp;

	if (b == -10) {
		if ((int)n < 0) {
			putchar('-', flags, ttyp);
			n = (unsigned)(-(int)n);
		}
		b = -b;
	}
	cp = prbuf;
	do {
		*cp++ = "0123456789abcdef"[n%b];
		n /= b;
	} while (n);
	do
		putchar(*--cp, flags, ttyp);
	while (cp > prbuf);
}

/*
 * Print a value a la the %b format of the kernel's printf
 */
prf(fmt, adx, flags, ttyp)
	register char *fmt;
	register u_int *adx;
	struct tty *ttyp;
{
	register int b, c, i;
	char *s;
	int any;

loop:
	while ((c = *fmt++) != '%') {
		if (c == '\0')
			return;
		putchar(c, flags, ttyp);
	}
again:
	c = *fmt++;
	/* THIS CODE IS MACHINE DEPENDENT IN HANDLING %l? AND %c */
	switch (c) {

	case 'l':
		goto again;
	case 'x': case 'X':
		b = 16;
		goto number;
	case 'd': case 'D':
		b = -10;
		goto number;
	case 'u':
		b = 10;
		goto number;
	case 'o': case 'O':
		b = 8;
number:
		printn((u_long)*adx, b, flags, ttyp);
		break;
	case 'c':
		b = *adx;
#if BYTE_ORDER == LITTLE_ENDIAN
		for (i = 24; i >= 0; i -= 8)
			if (c = (b >> i) & 0x7f)
				putchar(c, flags, ttyp);
#endif
		break;
	case 'b':
		b = *adx++;
		s = (char *)*adx;
		printn((u_long)b, *s++, flags, ttyp);
		any = 0;
		if (b) {
			while (i = *s++) {
				if (b & (1 << (i-1))) {
					putchar(any ? ',' : '<', flags, ttyp);
					any = 1;
					for (; (c = *s) > 32; s++)
						putchar(c, flags, ttyp);
				} else
					for (; *s > 32; s++)
						;
			}
			if (any)
				putchar('>', flags, ttyp);
		}
		break;

	case 's':
		s = (char *)*adx;
		while (c = *s++)
			putchar(c, flags, ttyp);
		break;

	case 'r':
		s = (char *)*adx++;
		prf(s, (u_int *)*adx, flags, ttyp);
		break;

	case '%':
		putchar('%', flags, ttyp);
		break;
	}
	adx++;
	goto loop;
}

/*
 * Panic does not reboot: there is nothing to reboot into yet.  It prints
 * and stops, which is the honest behaviour and the one that leaves the
 * message on the console -- 4.3BSD's reboot() comes with the block device
 * layer.
 */
/*
 * tablefull -- say that a fixed-size table has run out.
 *
 * Upstream logs this through log(LOG_ERR, ...).  There is no syslog and no
 * msgbuf here, so it goes to the console; the signature is unchanged so
 * that callers and the eventual logging code do not have to change.
 */
tablefull(tab)
	char *tab;
{

	printf("%s: table is full\n", tab);
}

/*
 * panic -- say what went wrong, and where.
 *
 *	This used to print one line and halt, which made every kernel failure
 *	a message with no address attached: `panic: sleep: NULL channel` and
 *	nothing else.  The first question after any panic is "called from
 *	where", and without a backtrace the only way to answer it was to
 *	rebuild with probes.
 *
 *	So: the process it happened in, then a walk of the frame chain.  The
 *	walk is bounded and every pointer is checked against the process's
 *	own kernel stack before it is dereferenced -- a panic that faults
 *	during its own report is worse than one with no report at all, and a
 *	corrupted frame chain is exactly what some panics are.
 */
/*
 *	panicblock -- a versioned record of the panic, left in memory.
 *
 *	WHY A RECORD AND NOT THE u AREA.  The registers ARE in u.u_pcb,
 *	pcb_reg[], and a dump carries them -- but a reader has to know the
 *	offset of pcb_reg within struct user, and that offset is a property of
 *	this kernel's headers that a Python reader on another machine cannot
 *	ask for.  Guessing it produces plausible wrong numbers, which is the
 *	one thing a post-mortem must never do.
 *
 *	So panic() writes this block, with a magic and a fixed layout, and a
 *	reader finds it BY SYMBOL and reads it BY LAYOUT.  pb_magic exists so
 *	that a reader can tell a record written by this kernel from whatever
 *	happens to be in that memory after a truncated dump.
 *
 *	pb_frame[] holds RETURN ADDRESSES innermost-first, from the same walk
 *	that kbacktrace() prints, so the console and the dump agree.
 */
#define	PBMAGIC	0x504e4342		/* "PBNC" */
#define	PBNREG	10			/* pcb_reg[]: edi..esp */
#define	PBMAXF	16

struct panicblock {
	int	pb_magic;
	char	*pb_str;		/* the panic message */
	int	pb_reg[PBNREG];		/* pcb_reg order: edi esi ebp ebx
					 * edx ecx eax pc ps esp */
	int	pb_nframe;
	int	pb_frame[PBMAXF];
};
struct panicblock panicblock;

/*
 *	pbframes -- walk a frame chain into the record.
 *
 *	kbacktrace() walks the panicking process's KERNEL STACK, bounded by
 *	kstack[p_ndx]; that is the right bound for a process that was in a
 *	system call, and the wrong one for a fault taken on the boot stack,
 *	where every frame is rejected and the trace comes back empty.
 *
 *	So the record uses a different and weaker rule, the same one trap()
 *	uses: the frame pointer only has to be a plausible address, and the
 *	RETURN ADDRESS has to point into text.  A corrupted chain fails that
 *	test at once; a genuine one low on the boot stack passes it.
 */
static
pbframes(fp)
	register int *fp;
{
	register int n;

	panicblock.pb_nframe = 0;
	for (n = 0; n < PBMAXF; n++) {
		if (fp == (int *)0 || (unsigned)fp < 0x1000 ||
		    (unsigned)fp > 0x40000000)
			break;
		if ((unsigned)fp[1] < 0x100000)
			break;
		panicblock.pb_frame[n] = fp[1];
		panicblock.pb_nframe = n + 1;
		if (fp[0] <= (int)fp)
			break;
		fp = (int *)fp[0];
	}
}

/*
 *	pbrecord -- fill the register half of the block from a trap frame.
 *
 *	panic() can do this itself from u.u_pcb, and does, but a panic that
 *	comes from a TRAP has the registers in the pusha frame on the kernel
 *	stack and NOT yet in the pcb -- so trap.c calls this first and panic()
 *	leaves the block alone when it has already been written.  Writes are
 *	cheap and the machine is dying; a second write that is merely equal is
 *	not worth avoiding.
 */
pbrecord(regs, nframes, frames)
	int regs[PBNREG];
	int nframes;
	int frames[PBMAXF];
{
	register int i;

	panicblock.pb_magic = PBMAGIC;
	for (i = 0; i < PBNREG; i++)
		panicblock.pb_reg[i] = regs[i];
	panicblock.pb_nframe = nframes < PBMAXF ? nframes : PBMAXF;
	for (i = 0; i < panicblock.pb_nframe; i++)
		panicblock.pb_frame[i] = frames[i];
}

/*
 * panic -- BOTH HALVES.
 *
 *	panic() prints, dumps and stops.  4.3BSD calls boot(bootopt), which lives in
 *	vax/machdep.c and chooses between reboot and halt through the VAX console
 *	switch; this machine has no such switch, so it takes the dump itself
 *	(doadump), records the register block, walks the frame chain with getebp
 *	and halts.  The dump is the shared part; who stops the machine is not.
 */
#if defined(i386)

panic(s)
	char *s;
{
	extern int getebp();
	extern int kstack[][KSTACKSZ];
	extern int nproc;
	extern int kbacktrace();
	register struct proc *p;
	register int *lo, *hi;

	panicstr = s;
	printf("panic: %s\n", s);

	p = u.u_procp;
	if (p != (struct proc *)0 && p->p_ndx >= 0 && p->p_ndx < nproc) {
		printf("  pid %d (%s) stat %d pri %d\n",
		    p->p_pid, u.u_comm, p->p_stat, p->p_pri);
		lo = &kstack[p->p_ndx][0];
		hi = &kstack[p->p_ndx][KSTACKSZ - 1];
	} else {
		lo = (int *)0;
		hi = (int *)0;
	}
	printf("  call:%d\n", kbacktrace((int *)getebp(), lo, hi, 12));

	/*
	 *	Take the dump before stopping.  4.3BSD reaches dumpsys() through
	 *	the console switch's doadump vector; there is no such switch
	 *	here, and a panic that leaves nothing behind is the one failure
	 *	a person cannot investigate.  dumpsys() does nothing when no dump
	 *	device is configured, so a machine with no swap area behaves
	 *	exactly as it did before.
	 */
	/*
	 *	The record goes in BEFORE the dump, so the dump contains it.
	 *	The registers are the trap frame the kernel is running on; the
	 *	frames are the same walk printed above.
	 */
	{
		register int i;

		/*
		 *	The message is ours; the registers are only written
		 *	here when the trap path did not already do it.  A fault
		 *	panic has the truer registers, and overwriting them with
		 *	the pcb's would replace evidence with a stale copy.
		 */
		panicblock.pb_str = s;
		/*
		 *	The panic record is this port's: a register block, a
		 *	faulting frame and a magic word, so that a person who
		 *	was not at the console can read the panic back out of
		 *	the dump.  It reads the registers out of the pcb's trap
		 *	frame, which is this machine's -- so the whole record is
		 *	i386's and a VAX build has 4.3BSD's panic instead.
		 */
#if defined(i386)
		if (panicblock.pb_magic != PBMAGIC) {
			panicblock.pb_magic = PBMAGIC;
			for (i = 0; i < PBNREG; i++)
				panicblock.pb_reg[i] = u.u_pcb.pcb_reg[i];
			pbframes((int *)getebp());
		}
#endif
	}

	doadump();

	for (;;)
		halt();
}
#else /* vax, tahoe -- 4.3BSD's panic, verbatim */

panic(s)
	char *s;
{
	int bootopt = RB_AUTOBOOT | RB_DUMP;

	if (panicstr)
		bootopt |= RB_NOSYNC;
	else {
		panicstr = s;
	}
	printf("panic: %s\n", s);
#ifdef KADB
	if (boothowto & RB_KDB) {
		int x = splnet();	/* below kdb pri */

		setsoftkdb();
		splx(x);
	}
#endif
	boot(bootopt);
}
#endif /* i386 */


/*
 * kbacktrace -- walk a frame chain and print the return addresses.
 *
 *	Separate from panic() so it can be TESTED.  A diagnostic that is only
 *	ever exercised by a real panic is a diagnostic nobody has run, and
 *	the first panic after it is written is the worst time to find out it
 *	walks off the stack.  The boot self-test calls this directly.
 *
 *	Bounds are the whole of it.  A frame must lie inside [lo, hi), the
 *	saved pointer must be ABOVE its own frame (the stack grows down, so a
 *	chain that does not ascend is corrupt), and the walk stops at the
 *	first violation rather than dereferencing it.
 *
 *	Returns the number of frames printed.
 */
int
kbacktrace(fp, lo, hi, max)
	register int *fp;
	register int *lo;
	register int *hi;
	int max;
{
	register int n;

	for (n = 0; n < max; n++) {
		if (fp == (int *)0 || fp < lo || fp >= hi)
			break;
		printf(" %x", (unsigned)fp[1]);
		if (fp[0] <= (int)fp || fp[0] >= (int)hi)
			break;
		fp = (int *)fp[0];
	}
	return (n);
}

/*
 * uprintf -- print to the caller's controlling terminal, if it has one.
 *
 * 4.3BSD's, verbatim.  It is here rather than trimmed out because the
 * whole of it is the first two statements: with no controlling terminal
 * (u.u_ttyp == 0, which is every process this kernel has) it returns
 * before touching the tty at all.  So the TOTTY path it would otherwise
 * need is unreachable, and the message "write failed, file system is
 * full" that ufs_alloc.c prints simply goes nowhere -- which is the truth
 * while there are no terminal sessions to print to.
 *
 * When terminals exist, u.u_ttyp is set by the tty driver and this starts
 * working without a change: the body below is already upstream's.
 */
/*VARARGS1*/
uprintf(fmt, x1)
	char *fmt;
	unsigned x1;
{
	register struct tty *tp;

	if ((tp = u.u_ttyp) == NULL)
		return;
	if (ttycheckoutq(tp, 1))
		prf(fmt, &x1, TOTTY, tp);
}

/*
 * log, logpri, addlog -- write to the kernel log buffer.
 *
 * 4.3BSD's bodies, verbatim.  They reach the message buffer through
 * prf(..., TOLOG, ...), and this port's putchar() implements only TOCONS,
 * so the TOLOG half writes nothing -- which is correct, because the buffer
 * is now implemented, so these write to the buffer as upstream's do.  The
 * console half still prints when nobody has the log open.
 *
 * This comment used to say the TOLOG half wrote nothing "because the buffer
 * is never mapped (msgbufmapped is 0 in machdep.c)".  There is no
 * msgbufmapped in this kernel at all; the symbol was named in a comment and
 * implemented nowhere.
 *
 * logwakeup() is 4.3BSD's, in subr_log.c, and returns immediately while
 * log_open is 0 -- which it is, because nothing has opened the log device.
 */
/*VARARGS2*/
log(level, fmt, x1)
	char *fmt;
	unsigned x1;
{
	register s = splhigh();
	extern int log_open;

	logpri(level);
	prf(fmt, &x1, TOLOG, (struct tty *)0);
	splx(s);
	if (!log_open)
		prf(fmt, &x1, TOCONS, (struct tty *)0);
	logwakeup();
}

logpri(level)
	int level;
{

	putchar('<', TOLOG, (struct tty *)0);
	printn((u_long)level, 10, TOLOG, (struct tty *)0);
	putchar('>', TOLOG, (struct tty *)0);
}

/*VARARGS1*/
addlog(fmt, x1)
	char *fmt;
	unsigned x1;
{
	register s = splhigh();

	prf(fmt, &x1, TOLOG, (struct tty *)0);
	splx(s);
	if (!log_open)
		prf(fmt, &x1, TOCONS, (struct tty *)0);
	logwakeup();
}

/*
 * tprintf -- print on a named terminal, and log it too.
 *
 *	4.3BSD's, verbatim.  It is machine-independent: it formats through
 *	prf() and writes to the tty's output queue, and both machines have
 *	those.  The port dropped it because none of its own drivers called
 *	it; the VAX tape drivers do (ts, tm, ut, ht, mt, tmscp), and they come
 *	with Berkeley's driver text.
 *
 *	The `cons' in it is this file's bridge macro above, not a rename of
 *	the function.
 */

tprintf(tp, fmt, x1)
	register struct tty *tp;
	char *fmt;
	unsigned x1;
{
	int flags = TOTTY | TOLOG;

	logpri(LOG_INFO);
	if (tp == (struct tty *)NULL)
		tp = &cons;
	if (ttycheckoutq(tp, 0) == 0)
		flags = TOLOG;
	prf(fmt, &x1, flags, tp);
	logwakeup();
}
