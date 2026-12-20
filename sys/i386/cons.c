/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)cons.c	7.5 (Berkeley) 5/7/88
 */

/*
 * cons.c -- the console: COM1, polled, hung off the 4.3BSD tty layer.
 *
 * This header said "before there is a tty driver" long after that stopped
 * being true, and it misled a reader into reporting that rz and sz could not
 * work for want of a tty.  They could: cons_tty and the linesw[] dispatch are
 * below, `stty' reads this port's flags, and rz sets raw mode on it.  The
 * comment is corrected rather than deleted because the *polled* half is still
 * accurate and still the important caveat -- there is no interrupt on this
 * UART, so cnstart() writes the whole output queue and returns.
 */

#include "param.h"
#include "i386.h"
#include "autoconf.h"
#include "dir.h"
#include "user.h"
#include "ioctl.h"
#include "tty.h"
#include "ttydev.h"	/* B9600, and the t_flags bits */
#include "conf.h"
#include "file.h"
#include "uio.h"

/*
 * Where the console UART is.  Set by consprobe() from the port the config
 * file gives, so moving the console in the machine description moves the
 * console.  The firmware talks on COM1 and the kernel here is built for the
 * same line, but the number lives in one place and the description owns it.
 */
int	consport = COM1;

/*
 * The line the console raises, from the machine description.  Stored
 * because the interrupt dispatcher needs it and there is no other place
 * that knows it: the config says `cons0 at isa? port 0x3f8 irq 4', and
 * discarding it is how a console ends up polled for ever.
 */
int	consirq = 4;
static	int consarmed;

/*
 * The 16550's interrupt registers, as offsets and codes.  The console has
 * no receive interrupt until cnopen() arms one, so these were never needed
 * here; they are the ones com.c uses.  The IIR identity is bits 3:1 and not
 * 3:0 -- masking 0x0f gives 0x0c for the FIFO timeout code where the code
 * is 0x06, and a handler that switches on the wrong value loops for ever
 * with interrupts off.  That was measured on the serial driver first.
 */
#define	IER_RX		0x01
#define	IER_THRE	0x02
#define	IER_RLS		0x04
#define	IER_MS		0x08
#define	IIR_PEND	0x01
#define	IIR_IDENT	0x0e
#define	IIR_MS		0x00
#define	IIR_THRE	0x02
#define	IIR_RX		0x04
#define	IIR_RLS		0x06
#define	IIR_TMO		0x0c

/*
 * consprobe -- is there a UART at this address?
 *
 * The scratch register (offset 7) is the one piece of state a 16550 has
 * that nothing else uses, so writing it and reading it back is the standard
 * test.  An empty ISA port reads 0xff regardless, and two different values
 * written will not both come back.
 */
consprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int save;

	flags = flags;

	save = inb(port + 7) & 0xff;
	outb(port + 7, 0x5a);
	if ((inb(port + 7) & 0xff) != 0x5a) {
		outb(port + 7, save);
		return (PROBE_ABSENT);
	}
	outb(port + 7, 0xa5);
	if ((inb(port + 7) & 0xff) != 0xa5) {
		outb(port + 7, save);
		return (PROBE_ABSENT);
	}
	outb(port + 7, save);

	consport = port;
	consirq = irq;
	cons_init();		/* the console is now usable at this address */
	return (PROBE_OK);
}

/*
 * vgaprobe -- is there a text framebuffer?
 *
 * The miscellaneous output register (3CC) has a readable bit pattern that
 * a machine with no VGA does not answer for.  Reading it back is enough to
 * know the card is there; the mode is already set by the firmware, and this
 * does not change it.
 */
vgaprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int id;

	port = port;
	irq = irq;
	flags = flags;

	id = inb(0x3cc) & 0xff;
	if (id == 0xff)
		return (PROBE_ABSENT);
	return (PROBE_OK);
}

cons_init()
{
	outb(consport+1, 0x00);		/* no interrupts */
	outb(consport+3, 0x80);		/* DLAB on */
	outb(consport+0, 0x01);		/* divisor low: 115200 */
	outb(consport+1, 0x00);		/* divisor high */
	outb(consport+3, 0x03);		/* 8N1, DLAB off */
	outb(consport+2, 0xc7);		/* FIFO on, cleared */
	outb(consport+4, 0x0b);		/* DTR, RTS, OUT2 */
	vga_init();
}

/*
 * One character.  The bound on the wait is a loop count, not a clock:
 * the console's 8254 is not a wall clock under an emulator, so any delay
 * derived from it would be a lie.  A count is at least honest about being
 * a count.
 */
/*
 * VGA text, the other output device the console leaves initialised.
 *
 * The VGA cursor is CRTC registers 0x0E/0x0F, not part of text memory:
 * writing 0xB8000 alone leaves a stale cursor behind, which is the trap in
 * kernel-porting.md section 5.
 *
 * Written before the tty layer exists, so this is a framebuffer and a row
 * and column counter, nothing more.  When cons.c becomes a tty driver the
 * scrolling moves into the driver proper.
 */
#define	VGA_BASE	0xb8000
#define	VGA_COLS	80
#define	VGA_ROWS	25

/*
 * vgammap -- the frame buffer's page for mmap(2), which is 4.3BSD's vbmap().
 *
 *	`off' is a byte offset into the display memory and the answer is the
 *	PHYSICAL PAGE that holds it, which is what pmap_mapdev() wants -- the
 *	ptes of this machine hold a page number in their address field.
 *
 *	Upstream's vbmap is two lines and so is this:
 *
 *		#define	VB_BASE		0xb8000
 *		#define	VB_SIZE		0x8000
 *		vbmap(dev, off, prot)
 *		{
 *			if (off > VB_SIZE)
 *				return (-1);
 *			return (btoc(VB_BASE + off));
 *		}
 *
 *	The bound matters: an offset past the end of the display's memory
 *	would map whatever physical page follows it into the process, which
 *	is the kernel's own memory on this machine.  Refusing is the whole of
 *	the safety here, and the caller's length is checked page by page.
 *
 *	Text mode is 80x25 cells of two bytes, so 0xFA0 bytes are in use and
 *	the card decodes 0x8000 from the base.  The bound is the card's, not
 *	the mode's: a program that maps the whole 32KB and writes the tail is
 *	writing to memory the card owns.
 */
#define	VB_SIZE		0x8000

/*
 * The device has to be OPENABLE for mmap(2) to be called on it: the fd
 * comes from open(2), and a null d_open is ENXIO.  4.3BSD's vgaopen() is
 * `return (0)' and so is this -- opening the display changes nothing,
 * because the mode was set by the firmware and mmap is what the caller
 * actually wants.
 */
vgaopen(dev, flag)
	int dev, flag;
{

	dev = dev;
	flag = flag;
	return (0);
}

vgaclose(dev, flag)
	int dev, flag;
{

	dev = dev;
	flag = flag;
	return (0);
}

vgammap(dev, off, prot)
	int dev, off, prot;
{

	dev = dev;
	prot = prot;
	if (off < 0 || off > VB_SIZE)
		return (-1);
	return (btoc(VGA_BASE + off));
}

int	vga_row;
int	vga_col;
int	vga_up;		/* non-zero once the memory has proved writable */

vga_hw_cursor()
{
	unsigned pos;

	pos = vga_row * VGA_COLS + vga_col;
	outb(0x3d4, 0x0f);
	outb(0x3d5, pos & 0xff);
	outb(0x3d4, 0x0e);
	outb(0x3d5, (pos >> 8) & 0xff);
}

/*
 * Prove the framebuffer is there by writing and reading back two cells,
 * then restore them.  A machine with no VGA, or one where the memory is
 * not where it is expected, must not write into whatever is.
 */
vga_init()
{
	register unsigned short *p = (unsigned short *)VGA_BASE;
	unsigned short s0, s1;

	s0 = p[0];
	s1 = p[1];
	p[0] = 0x5aa5;
	p[1] = 0xa55a;
	vga_up = (p[0] == 0x5aa5 && p[1] == 0xa55a);
	p[0] = s0;
	p[1] = s1;

	vga_row = 0;
	vga_col = 0;
	if (vga_up)
		vga_hw_cursor();
	return (vga_up);
}

vga_putc(c)
	char c;
{
	register unsigned short *p = (unsigned short *)VGA_BASE;

	if (!vga_up)
		return;
	if (c == '\n') {
		vga_col = 0;
		vga_row++;
	} else if (c == '\r') {
		vga_col = 0;
	} else {
		p[vga_row * VGA_COLS + vga_col] = 0x0700 | (c & 0xff);
		if (++vga_col >= VGA_COLS) {
			vga_col = 0;
			vga_row++;
		}
	}
	if (vga_row >= VGA_ROWS) {
		register int i;

		for (i = 0; i < VGA_COLS * (VGA_ROWS - 1); i++)
			p[i] = p[i + VGA_COLS];
		for (; i < VGA_COLS * VGA_ROWS; i++)
			p[i] = 0x0720;
		vga_row = VGA_ROWS - 1;
	}
	vga_hw_cursor();
}

/*
 * cnmirrortest -- does the TTY output path reach the screen?
 *
 *	There are two ways a console character gets out, and they are
 *	disjoint.  printf() calls cnputc(), which writes the UART and then
 *	vga_putc().  Everything written to /dev/console through write(2) --
 *	init, /etc/rc, login, every shell -- goes through the tty layer into
 *	cnstart(), which drains cons_tty's output queue.
 *
 *	cnstart() used to write the UART and nothing else.  Measured on a
 *	real 386: the monitor showed the whole boot and went quiet at the
 *	first write(2), with the login prompt on the serial line only.  The
 *	cut point was exactly the last printf.
 *
 *	The existing screen checks all go through putchar() and therefore
 *	exercise cnputc alone, which is how a mirrored-nowhere cnstart()
 *	passed them for as long as it existed.  This checks the other path:
 *	put a character in the queue by hand, drain it, and require the cell
 *	to hold it.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when there is no screen
 *	to test.
 */
int
cnmirrortest()
{
	extern struct tty cons_tty;
	extern int putc();
	extern int cnstart();
	register unsigned short *p = (unsigned short *)VGA_BASE;
	unsigned short save;
	int srow, scol, i, ok;

	if (!vga_up)
		return (-1);

	/*
	 *	A row near the bottom, and the cell's old contents restored
	 *	afterwards, so the transcript above is not disturbed by a test
	 *	that happens to be looking at the screen the transcript is on.
	 */
	save = p[23 * VGA_COLS];
	srow = vga_row;
	scol = vga_col;
	vga_row = 23;
	vga_col = 0;
	p[23 * VGA_COLS] = 0;

	ok = (putc('Z', &cons_tty.t_outq) == 0);
	/*
	 *	cnstart() drains the whole queue when the transmitter is
	 *	ready, and arms a THRE interrupt when it is not.  Retry a
	 *	bounded number of times rather than assume idle, so a busy
	 *	UART makes this slow and not flaky.
	 */
	for (i = 0; ok && i < 100000 && cons_tty.t_outq.c_cc != 0; i++)
		(void) cnstart(&cons_tty);

	if (p[23 * VGA_COLS] != (0x0700 | 'Z'))
		ok = 0;
	p[23 * VGA_COLS] = save;
	vga_row = srow;
	vga_col = scol;
	return (ok);
}

/*
 * The console putc, under the name 4.3BSD uses for it.  subr_prf.c's
 * printf() calls exactly this, so adopting the name keeps that file
 * unchanged where it matters.
 */
cnputc(c)
	char c;
{
	int n;

	for (n = 0; n < 100000; n++)
		if (inb(consport+5) & LSR_TXRDY)
			break;
	outb(consport, c & 0xff);
	vga_putc(c);
}

/*
 * congetc -- one byte from the console, or -1 if there is none.
 *
 * The console owns its UART in this file: consport, set by consprobe() from
 * the machine description.  Reading it through the com driver instead means
 * depending on that driver's unit numbering and presence flags agreeing with
 * the console's port, which they need not -- the two are configured
 * separately and "cons0 at 0x3f8" and "com0" are different lines in the
 * config file.
 */
int
congetc()
{
	if ((inb(consport+5) & LSR_DR) == 0)
		return (-1);
	return (inb(consport) & 0xff);
}

/*
 * Newline as the console expects it.  Done here rather than pushing the
 * decision onto every caller.
 */
putchar(c)
	char c;
{
	if (c == '\n')
		cnputc('\r');
	cnputc(c);
}

puts(s)
	char *s;
{
	while (*s)
		putchar(*s++);
}

/*
 * An unsigned number in the given base.  Written out rather than using
 * printf() because there is no printf() yet and the kernel needs one
 * number at a time, not a format language.
 */
putn(v, base)
	unsigned v;
	int base;
{
	char t[12];
	int n;

	n = 0;
	if (v == 0)
		t[n++] = '0';
	while (v) {
		t[n++] = "0123456789abcdef"[v % base];
		v /= base;
	}
	while (n)
		putchar(t[--n]);
}

puthex(v)
	unsigned v;
{
	int i;

	putchar('0');
	putchar('x');
	for (i = 28; i >= 0; i -= 4)
		putchar("0123456789abcdef"[(v >> i) & 0xf]);
}

/*
 * The console as a tty.
 *
 * 4.3BSD hangs the console off the tty layer in vax/cons.c: a static
 * struct tty, six entry points that forward to the line discipline in
 * sys/tty.c, and a start routine that drains the output queue to the UART.
 * This is that arrangement, with one difference that matters and is
 * explained at cnstart below: this console is polled, not interrupt-driven.
 *
 * The alternative, which this file used to be, is a hand-written line
 * discipline in conf.c -- gather a line, echo it, honour backspace.  That
 * worked for a shell and could never give `more` a window size or `stty` a
 * mode, because those are ioctls on a tty and there was no tty.
 */
struct	tty cons_tty;

int	cnstart();
int	cnintr();
extern	int	intr_establish();

/*
 * cnopen -- open the console device.
 *
 * ttychars() installs the default special characters (^C, ^D, erase, kill),
 * and the flags are 4.3BSD's for a console: even parity, echo, expand tabs,
 * CR to NL on input.  t_line is 0 -- the old tty discipline -- which is the
 * default and what a bare console wants; tty_conf.c's linesw[0] row is the
 * real ttread/ttwrite pair.
 */
/*ARGSUSED*/
cnopen(dev, flag)
	dev_t dev;
{
	register struct tty *tp = &cons_tty;

	tp->t_oproc = cnstart;
	/*
	 *	ARM THE LINE, ONCE, and NOT inside the TS_ISOPEN block.
	 *
	 *	The first version armed it there, on the reasoning that a line
	 *	belongs unmasked beside the handler that answers it.  But the
	 *	console is opened during boot -- fd 0, 1 and 2 are on it long
	 *	before /etc/rc runs -- so by the time the first program that
	 *	READS the console opens it, TS_ISOPEN is already set and the
	 *	arming never happened.  With cnpoll() deleted there was then no
	 *	path at all for console input, and every stage that types
	 *	anything failed with the machine sitting at a prompt.
	 */
	if (!consarmed) {
		consarmed = 1;
		(void)intr_establish(consirq, cnintr, "con", INTR_TTY);
		outb(consport + 1, IER_RX|IER_RLS|IER_MS);
	}
	if ((tp->t_state & TS_ISOPEN) == 0) {
		ttychars(tp);
		tp->t_state = TS_ISOPEN | TS_CARR_ON;
		tp->t_flags = EVENP | ECHO | XTABS | CRMOD;

		/*
		 * The speed is a fixed property of this console, not
		 * something it negotiates: the UART is programmed by the
		 * firmware and nothing in this kernel changes it.  It has to
		 * be *set* all the same, because TTHIWAT()/TTLOWAT() index
		 * tthiwat[]/ttlowat[] by t_ospeed -- with a zero there, the
		 * output queue's high-water mark is the entry for "0 baud"
		 * and ttwrite() would treat every character as over the
		 * limit.  It survives only because cnstart() drains the
		 * queue synchronously; that is not a reason to leave it 0.
		 *
		 * B9600 is what this console's predecessor claimed and what
		 * the terminal it is emulating runs at.
		 */
		tp->t_ispeed = tp->t_ospeed = B9600;

		/*
		 * An 80x24 text console, so TIOCGWINSZ has something to
		 * answer.  `more` asks, and a zero there is a pager with no
		 * idea how many lines it has.  A real terminal would tell us
		 * through NAWS; this one cannot, so the driver states the
		 * size the console is.
		 */
		if (tp->t_winsize.ws_row == 0)
			tp->t_winsize.ws_row = 24;
		if (tp->t_winsize.ws_col == 0)
			tp->t_winsize.ws_col = 80;
	}
	return ((*linesw[tp->t_line].l_open)(dev, tp));
}

/*ARGSUSED*/
cnclose(dev)
	dev_t dev;
{
	register struct tty *tp = &cons_tty;

	(*linesw[tp->t_line].l_close)(tp);
	ttyclose(tp);
	return (0);
}

/*ARGSUSED*/
cnread(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	register struct tty *tp = &cons_tty;

	return ((*linesw[tp->t_line].l_read)(tp, uio));
}

/*ARGSUSED*/
cnwrite(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	register struct tty *tp = &cons_tty;

	return ((*linesw[tp->t_line].l_write)(tp, uio));
}

/*
 * cnioctl -- the console's ioctls.
 *
 * The discipline gets first refusal; then ttioctl(), which is where
 * TIOCGETP, TIOCSETP, TIOCLGET, TIOCSETN, TIOCGPGRP, TIOCGWINSZ and the
 * rest live.  A command neither of them knows is ENOTTY -- which is what
 * `more` was getting for everything, because there was no tty to ask.
 */
/*ARGSUSED*/
cnioctl(dev, com, data, flag)
	dev_t dev;
	int com;
	caddr_t data;
{
	register struct tty *tp = &cons_tty;
	int error;

	error = (*linesw[tp->t_line].l_ioctl)(tp, com, data, flag);
	if (error >= 0)
		return (error);
	error = ttioctl(tp, com, data, flag);
	if (error < 0)
		error = ENOTTY;
	return (error);
}

/*
 * cnstart -- move bytes from the output queue to the UART and the screen.
 *
 * On the VAX this writes *one* character, sets TS_BUSY, and is called again
 * from the transmit interrupt (cnxint) when the typewriter is ready.  This
 * console has no transmit interrupt wired to the kernel -- the UART's IRQ is
 * not in the machine description's interrupt table -- so there is nothing to
 * call it again.  So it writes the whole queue and clears TS_BUSY before
 * returning: a polled console, which is what this kernel can honestly
 * support until com.c owns the interrupt.
 *
 * That is a real difference and not a shortcut: it makes ttwrite()'s
 * over-high-water sleep unreachable, because the queue is always empty by
 * the time ttstart() returns.  It also means output cannot be interrupted
 * mid-burst by another process -- output is already serialised by the
 * kernel being non-preemptive.
 */
cnstart(tp)
	register struct tty *tp;
{
	register int c, s;

	s = spltty();
	/*
	 *	TS_BUSY is no longer in this test.  Output is now drained by
	 *	the transmitter interrupt, which has to be able to re-enter
	 *	here while TS_BUSY is set -- that is what TS_BUSY means.
	 */
	if (tp->t_state & (TS_TIMEOUT | TS_TTSTOP)) {
		/*
		 *	Output stopped: the transmitter interrupt MUST go
		 *	off, or THRE on an idle line re-interrupts as fast as
		 *	the CPU answers it with a full queue behind it.
		 */
		tp->t_state &= ~TS_BUSY;
		outb(consport + 1, IER_RX|IER_RLS|IER_MS);
		goto out;
	}
	if (tp->t_outq.c_cc <= TTLOWAT(tp)) {
		if (tp->t_state & TS_ASLEEP) {
			tp->t_state &= ~TS_ASLEEP;
			wakeup((caddr_t)&tp->t_outq);
		}
		if (tp->t_wsel) {
			selwakeup(tp->t_wsel, tp->t_state & TS_WCOLL);
			tp->t_wsel = 0;
			tp->t_state &= ~TS_WCOLL;
		}
	}
	/*
	 * **No parity step here, and that is the machine's difference.**
	 *
	 * 4.3BSD's vax/cons.c cnstart ORs `partab[c] & 0200` into every
	 * character when EVENP or ODDP is set.  Bit 0200 is what gives the
	 * byte even parity, so 'h' leaves as 0xe8 and 'e' as 0x65.
	 *
	 * This console's UART is programmed 8N1 -- eight data bits, no
	 * parity, one stop -- because that is what the terminal emulator on
	 * the other end of COM1 expects.  Adding the parity bit there does
	 * not protect the byte, it *corrupts* it: every character with bit 7
	 * set arrives as something else.  Doing it broke the console
	 * completely -- the kernel printed nothing, the shell never started,
	 * and the gate said "init started but /etc/rc did not run".
	 *
	 * So the step stays out, and the reason is recorded rather than
	 * rediscovered: the flag can say EVENP while the line is 8N1, and
	 * when they disagree the wire wins.
	 */
	while (tp->t_outq.c_cc != 0 &&
	       (inb(consport + 5) & LSR_TXRDY)) {
		c = getc(&tp->t_outq) & 0xff;
		outb(consport, c);
		/*
		 *	AND THE SCREEN.  cnputc() -- what printf() calls --
		 *	has always mirrored into the text framebuffer, and this
		 *	path never did: it wrote the UART and nothing else.
		 *
		 *	The two paths are disjoint, which is why the bug was
		 *	invisible in the transcript and obvious on a monitor.
		 *	Kernel printf() goes through cnputc() and appeared on
		 *	both screens.  Everything that writes to /dev/console
		 *	through write(2) -- init, /etc/rc, login, every shell
		 *	-- goes through this function, and appeared on the
		 *	serial line only.  So the machine showed its whole
		 *	boot on the screen, went quiet at the first write(2),
		 *	and sat at a login prompt nobody could see.
		 *
		 *	Measured cut: the last thing on the screen is the
		 *	kernel's last printf(); the next line of the
		 *	transcript is the exec'd program's write(2).  A real
		 *	386 showed exactly that boundary.
		 */
		vga_putc(c);
	}
	if (tp->t_outq.c_cc != 0) {
		tp->t_state |= TS_BUSY;
		outb(consport + 1, IER_RX|IER_RLS|IER_MS|IER_THRE);
	} else {
		tp->t_state &= ~TS_BUSY;
		outb(consport + 1, IER_RX|IER_RLS|IER_MS);
	}
out:
	splx(s);
}

/*
 * cnintr -- the console's interrupt service routine.
 *
 *	The counterpart of 4.3BSD's cnrint(), and the replacement for the
 *	cnpoll() that used to do this from the clock once a tick.  Input is
 *	now taken when the UART raises its line, so a typed character is
 *	delivered in microseconds rather than at the next 10ms tick, and the
 *	clock no longer has any part in the console.
 *
 *	IIR is a code in bits 3:1, and the loop is required: the UART
 *	re-raises the line until IIR reads "nothing pending", so a handler
 *	that serviced one cause and returned would be re-entered at once.
 */
int
cnintr(irq)
	int irq;
{
	register int c, iir, n;

	irq = irq;
	for (;;) {
		iir = inb(consport + 2) & 0xff;
		if (iir & IIR_PEND)
			break;
		switch (iir & IIR_IDENT) {

		case IIR_RLS:
			(void)inb(consport + 5);	/* clears it */
			break;

		case IIR_TMO:
		case IIR_RX:
			for (n = 0; n < 64; n++) {
				c = congetc();
				if (c < 0)
					break;
				if (cons_tty.t_state & TS_ISOPEN)
					(void)ttyinput(c, &cons_tty);
			}
			break;

		case IIR_THRE:
			cnstart(&cons_tty);
			break;

		case IIR_MS:
			(void)inb(consport + 6);	/* clears it */
			break;

		default:
			break;
		}
	}
	return (0);
}

/*
 * cnpoll -- GONE.
 *
 *	This was the console's poll: called from clkintr() once a tick to
 *	drain whatever the UART had collected.  It existed because the UART's
 *	interrupt was not wired; cnopen() establishes it now and cnintr()
 *	answers it.
 *
 *	Deleted rather than kept as a fallback, for the reason the serial
 *	driver's poll was deleted: a poll beside an interrupt hides a dead
 *	interrupt.  The console would still echo, a tenth as fast, and
 *	nothing would say so.
 */
