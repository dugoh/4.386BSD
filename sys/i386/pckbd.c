/*
 * pckbd.c -- the PC keyboard, as a console input device.
 *
 * WHY THIS EXISTS.  The console was a serial line: printf() went to COM1 and
 * a terminal was expected to answer on it.  The screen half of that was
 * already here -- cons.c mirrors every console character into the VGA text
 * framebuffer -- so a machine with a monitor showed the boot and then sat at
 * a login prompt nobody could answer, because there was no path from a
 * keyboard into the tty layer.  This is that path.
 *
 * WHAT IT IS NOT.  It is not a keyboard driver in the sense of the codrv
 * package in the 386BSD patchkits (patch00162): no virtual terminals, no
 * font loading, no key remapping, no scan-code sets other than the one the
 * 8042 is asked to deliver.  A console needs to accept typing; this accepts
 * typing.
 *
 * THE TWO CHIPS.  The 8042 keyboard controller has a status port at 0x64 and
 * a data port at 0x60.  Status bit 0 says a byte is waiting to be read; bit 1
 * says the controller's input buffer is full and a write must wait.  The
 * command byte (written by sending 0x60 to the command port and then a byte
 * to the data port) is what enables the keyboard interrupt and asks the
 * controller to TRANSLATE scan codes into set 1, which is the set the tables
 * below are written against.  A PC whose BIOS left translation on happens to
 * agree; one that did not would deliver set 2 and every key would be wrong,
 * so the command byte is written rather than assumed.
 *
 * SCAN CODE SET 1.  A key going down sends one byte; the same byte with bit 7
 * set means the key came up.  0xE0 precedes the grey keys (arrows, and the
 * right-hand Ctrl and Alt), so it is remembered for the next byte rather than
 * acted on.
 *
 * THE TABLES ARE BERKELEY'S, from 386bsd's stand/kbd.c, where they were used
 * by the boot loader.  They are reproduced rather than re-derived: a scan
 * code table typed out by hand is a table with a transposition in it.
 */

#include "param.h"
#include "i386.h"
#include "autoconf.h"
#include "dir.h"
#include "user.h"
#include "ioctl.h"
#include "tty.h"
#include "ttydev.h"
#include "conf.h"
#include "file.h"

/*
 * The console's tty, defined in cons.c.  Input goes here and nowhere else:
 * there is one console, and a keyboard that fed some other line would type
 * into a terminal nobody is looking at.
 */
extern	struct tty cons_tty;
extern	int	ttyinput();
extern	int	intr_establish();

#define	KBSTATP		0x64	/* status: bit 0 data ready, bit 1 busy */
#define	KBDATAP		0x60	/* data */
#define	KBS_OBF		0x01	/* output buffer full: a byte is waiting */
#define	KBS_IBF		0x02	/* input buffer full: do not write yet */

#define	KBC_CMDWRITE	0x60	/* command port: write the command byte */
#define	KBC_ENABLE	0xF4	/* data port: start scanning */

/*
 * The command byte to program: translate scan codes to set 1 (0x40), system
 * flag set (0x04, meaning POST passed), keyboard interrupt enabled (0x01).
 */
#define	KBC_TRANSLATE	0x40
#define	KBC_SYSFLAG	0x04
#define	KBC_INTEN	0x01
#define	KBC_DEFAULT	(KBC_TRANSLATE|KBC_SYSFLAG|KBC_INTEN)

#define	SC_BREAK	0x80	/* bit 7: this is a key going up */
#define	SC_EXTENDED	0xE0	/* the next code names a grey key */

/* Modifier make codes.  The break code is the same with SC_BREAK set. */
#define	SC_LSHIFT	0x2a
#define	SC_RSHIFT	0x36
#define	SC_CTRL		0x1d
#define	SC_CAPS		0x3a

/*
 * The translation tables, indexed by scan code with SC_BREAK cleared.  A zero
 * means "this key produces nothing here" -- a modifier, an unmapped key, or a
 * code the tables do not cover.
 */
static	unsigned char	unshift[] = {
0,     033  , '1'  , '2'  , '3'  , '4'  , '5'  , '6'  ,	/* scan  0- 7 */
'7'  , '8'  , '9'  , '0'  , '-'  , '='  , 0177 ,'\t'  ,	/* scan  8-15 */

'q'  , 'w'  , 'e'  , 'r'  , 't'  , 'y'  , 'u'  , 'i'  ,	/* scan 16-23 */
'o'  , 'p'  , '['  , ']'  , '\r' ,   0  , 'a'  , 's'  ,	/* scan 24-31 */

'd'  , 'f'  , 'g'  , 'h'  , 'j'  , 'k'  , 'l'  , ';'  ,	/* scan 32-39 */
'\'' , '`'  ,   0  , '\\' , 'z'  , 'x'  , 'c'  , 'v'  ,	/* scan 40-47 */

'b'  , 'n'  , 'm'  , ','  , '.'  , '/'  ,   0  , '*'  ,	/* scan 48-55 */
    0  , ' '  ,   0  ,   0  ,   0  , ' '  ,   0  ,   0  ,	/* scan 56-63 */

    0  ,   0  ,   0  ,   0  ,   0  ,   0  ,   0  , '7'  ,	/* scan 64-71 */
'8'  , '9'  , '-'  , '4'  , '5'  , '6'  , '+'  , '1'  ,	/* scan 72-79 */

'2'  , '3'  , '0'  , '.'  ,   0  ,   0  ,   0  ,   0  ,	/* scan 80-87 */
};

static	unsigned char	shift[] = {
0,     033  , '!'  , '@'  , '#'  , '$'  , '%'  , '^'  ,	/* scan  0- 7 */
'&'  , '*'  , '('  , ')'  , '_'  , '+'  , 0177 ,'\t'  ,	/* scan  8-15 */

'Q'  , 'W'  , 'E'  , 'R'  , 'T'  , 'Y'  , 'U'  , 'I'  ,	/* scan 16-23 */
'O'  , 'P'  , '['  , ']'  , '\r' ,   0  , 'A'  , 'S'  ,	/* scan 24-31 */

'D'  , 'F'  , 'G'  , 'H'  , 'J'  , 'K'  , 'L'  , ':'  ,	/* scan 32-39 */
'"'  , '~'  ,   0  , '|'  , 'Z'  , 'X'  , 'C'  , 'V'  ,	/* scan 40-47 */

'B'  , 'N'  , 'M'  , '<'  , '>'  , '?'  ,   0  , '*'  ,	/* scan 48-55 */
    0  , ' '  ,   0  ,   0  ,   0  , ' '  ,   0  ,   0  ,	/* scan 56-63 */

    0  ,   0  ,   0  ,   0  ,   0  ,   0  ,   0  , '7'  ,	/* scan 64-71 */
'8'  , '9'  , '-'  , '4'  , '5'  , '6'  , '+'  , '1'  ,	/* scan 72-79 */

'2'  , '3'  , '0'  , '.'  ,   0  ,   0  ,   0  ,   0  ,	/* scan 80-87 */
};

/*
 * Control characters.  The five that matter every day -- ^C, ^D, ^Z, ^U, ^W --
 * are not a convention this file invented: the tty's default special
 * characters are CINTR, CEOT, CSUSP, CKILL and CWERASE, and the table has to
 * produce those exact values for the tty to interrupt, end input, suspend,
 * kill the line and erase a word.  The rest are the ASCII control functions
 * in their conventional places (^G, ^H, ^J, ^L, ^M).
 */
static	unsigned char	ctl[] = {
0,     033  , '!'  , 000  , '#'  , '$'  , '%'  , 036  ,	/* scan  0- 7 */
'&'  , '*'  , '('  , ')'  , 037  , '+'  , 034  ,'\177',	/* scan  8-15 */

021  , 027  , 005  , 022  , 024  , 031  , 025  , 011  ,	/* scan 16-23 */
017  , 020  , 033  , 035  , '\r' ,   0  , 001  , 023  ,	/* scan 24-31 */

004  , 006  , 007  , 010  , 012  , 013  , 014  , ';'  ,	/* scan 32-39 */
'\'' , '`'  ,   0  , 034  , 032  , 030  , 003  , 026  ,	/* scan 40-47 */

002  , 016  , 015  , '<'  , '>'  , '?'  ,   0  , '*'  ,	/* scan 48-55 */
    0  , ' '  ,   0  ,   0  ,   0  , ' '  ,   0  ,   0  ,	/* scan 56-63 */

    0  ,   0  ,   0  ,   0  ,   0  ,   0  ,   0  , '7'  ,	/* scan 64-71 */
'8'  , '9'  , '-'  , '4'  , '5'  , '6'  , '+'  , '1'  ,	/* scan 72-79 */

'2'  , '3'  , '0'  , '.'  ,   0  ,   0  ,   0  ,   0  ,	/* scan 80-87 */
};

static	int	kbdshift;	/* a shift key is held */
static	int	kbdctrl;	/* either control key is held */
static	int	kbdcaps;	/* caps lock is lit */
static	int	kbdext;		/* the last byte was the 0xE0 prefix */
static	int	kbdok;		/* the controller answered at probe time */

int	kbdintr();		/* the IRQ 1 handler, below */

/*
 * kbd_wait_i -- wait for the controller's input buffer to empty.
 *
 *	Bounded, because a machine with no keyboard controller must not hang
 *	the boot: 0x64 reads 0xff when nothing is there, and 0xff has both
 *	bits set, so an unbounded loop would spin for ever on a dead port.
 */
static int
kbd_wait_i()
{
	register int i, st;

	for (i = 0; i < 100000; i++) {
		st = inb(KBSTATP) & 0xff;
		if (st == 0xff)
			return (-1);		/* nothing at that port */
		if ((st & KBS_IBF) == 0)
			return (0);
	}
	return (-1);
}

/*
 * kbd_flush -- discard whatever the controller is holding.
 *
 *	A BIOS that read the keyboard leaves its own bytes in the buffer, and
 *	the first one read here would otherwise arrive as a keystroke nobody
 *	typed.
 */
static int
kbd_flush()
{
	register int i, st;

	for (i = 0; i < 64; i++) {
		st = inb(KBSTATP) & 0xff;
		if (st == 0xff || (st & KBS_OBF) == 0)
			break;
		(void) inb(KBDATAP);
	}
	return (0);
}

/*
 * kbdprobe -- is there an 8042, and can it be asked for set 1 and interrupts?
 *
 *	The command byte is READ first.  A port that answers 0xff to that read
 *	is a port with no controller, and every write below would go nowhere;
 *	testing it here means a machine without a keyboard reports "not
 *	present" instead of claiming one and then silently never typing.
 */
kbdprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{

	port = port;
	flags = flags;

	if (kbd_wait_i() != 0)
		return (PROBE_ABSENT);
	outb(KBSTATP, 0x20);			/* read the command byte */
	if (kbd_wait_i() != 0)
		return (PROBE_ABSENT);
	(void) inb(KBDATAP);			/* the byte itself */

	kbd_flush();

	/*
	 * Write it back with translation on and the interrupt enabled, then
	 * tell the keyboard to start scanning.  Some controllers, and some
	 * emulators, only begin delivering after the 0xF4.
	 */
	if (kbd_wait_i() != 0)
		return (PROBE_ABSENT);
	outb(KBSTATP, KBC_CMDWRITE);
	if (kbd_wait_i() != 0)
		return (PROBE_ABSENT);
	outb(KBDATAP, KBC_DEFAULT);

	kbd_flush();
	if (kbd_wait_i() != 0)
		return (PROBE_ABSENT);
	outb(KBDATAP, KBC_ENABLE);

	kbdshift = 0;
	kbdctrl = 0;
	kbdcaps = 0;
	kbdext = 0;
	kbdok = 1;

	/*
	 * The line is established last, so no interrupt can arrive before
	 * there is a handler for it -- the same order intr_establish()
	 * documents for every other driver.
	 */
	(void) intr_establish(irq, kbdintr, "kbd", INTR_TTY);
	return (PROBE_OK);
}

/*
 * kbd_put -- one character to the console, if it is open.
 *
 *	ttyinput() alone is not enough: it queues the character and the tty
 *	discipline echoes it through tp->t_oproc, which for this console is
 *	cnstart() -- and that is only set when the console has been opened.
 *	Before then there is no reader and nowhere for the echo to go, so the
 *	character is dropped rather than queued for a line nobody has.
 */
static int
kbd_put(c)
	int c;
{

	if ((cons_tty.t_state & TS_ISOPEN) == 0)
		return (0);
	(void) ttyinput(c, &cons_tty);
	return (0);
}

/*
 * kbd_escape -- the grey keys, as the sequences a full-screen program reads.
 *
 *	The arrow keys send ESC [ A..D, which is what termcap's "vt100"/"ansi"
 *	entries expect and what ed(1) and more(1) are looking for.  The keypad
 *	Enter sends '\r' like the main one.
 */
static int
kbd_escape(sc)
	int sc;
{

	switch (sc) {
	case 0x48:			/* up */
		(void) kbd_put(033);
		(void) kbd_put('[');
		(void) kbd_put('A');
		break;
	case 0x50:			/* down */
		(void) kbd_put(033);
		(void) kbd_put('[');
		(void) kbd_put('B');
		break;
	case 0x4d:			/* right */
		(void) kbd_put(033);
		(void) kbd_put('[');
		(void) kbd_put('C');
		break;
	case 0x4b:			/* left */
		(void) kbd_put(033);
		(void) kbd_put('[');
		(void) kbd_put('D');
		break;
	case 0x1c:			/* keypad Enter */
		(void) kbd_put('\r');
		break;
	case 0x1d:			/* right control */
		kbdctrl = 1;
		break;
	default:
		break;
	}
	return (0);
}

/*
 * kbd_scan -- one scan code in, one character out (or -1).
 *
 *	The whole translation, separated from the hardware so that it can be
 *	checked without a keyboard: the boot self-test feeds it scan codes
 *	and reads the characters back, which is the only way to test shift,
 *	control and caps lock on a machine that is not being typed at
 *	during the gate.
 *
 *	Returns the character, or -1 when this code produces none (a
 *	modifier, a key-up, an unmapped key, or an extended prefix).
 */
int
kbd_scan(sc)
	int sc;
{
	register int brk, c;

	if (sc == SC_EXTENDED) {
		kbdext = 1;
		return (-1);
	}
	if (kbdext) {
		kbdext = 0;
		if ((sc & SC_BREAK) == 0)
			(void) kbd_escape(sc);
		else if ((sc & ~SC_BREAK) == 0x1d)
			kbdctrl = 0;	/* right control released */
		return (-1);
	}

	brk = sc & SC_BREAK;
	sc &= ~SC_BREAK;

	switch (sc) {
	case SC_LSHIFT:
	case SC_RSHIFT:
		kbdshift = brk ? 0 : 1;
		return (-1);
	case SC_CTRL:
		kbdctrl = brk ? 0 : 1;
		return (-1);
	case SC_CAPS:
		/*
		 *	A lock toggles on the WAY DOWN only.  Toggling on the
		 *	break as well would undo itself, which is the classic
		 *	caps-lock bug.
		 */
		if (brk == 0)
			kbdcaps = !kbdcaps;
		return (-1);
	default:
		break;
	}

	if (brk)
		return (-1);		/* every other key-up is silent */

	if (sc >= sizeof (unshift))
		return (-1);

	if (kbdctrl)
		c = ctl[sc];
	else if (kbdshift)
		c = shift[sc];
	else
		c = unshift[sc];

	if (c == 0)
		return (-1);

	/*
	 *	Caps applies to letters and only to letters.  Doing it by range
	 *	rather than by a table of which keys are letters keeps it from
	 *	uppercasing '1' into '!' on a layout nobody here has seen.
	 */
	if (kbdcaps && !kbdctrl && !kbdshift && c >= 'a' && c <= 'z')
		c -= 'a' - 'A';

	return (c);
}

/*
 * kbdintr -- the keyboard's interrupt.
 *
 *	Reads until the controller has nothing more, for the reason cnintr()
 *	does: typing fast leaves several codes in the buffer and one
 *	interrupt can cover them all.
 */
int
kbdintr(irq)
	int irq;
{
	register int sc, c;

	irq = irq;
	if (!kbdok)
		return (0);

	for (;;) {
		if ((inb(KBSTATP) & KBS_OBF) == 0)
			break;
		sc = inb(KBDATAP) & 0xff;
		c = kbd_scan(sc);
		if (c >= 0)
			(void) kbd_put(c);
	}
	return (0);
}
