/*
 * wd.c -- the ATA drive.  Named wd after 4.3BSD's ST506/ESDI driver,
 * because it is the same job at the same place in the tree, and the /dev
 * nodes will be /dev/wd0a and so on when there are device nodes.
 *
 * What exists here is a probe and an identify: enough to know that a drive
 * is on the cable, what model it says it is, and how many sectors it has.
 * The block device interface (open, close, strategy) follows once there is
 * a buffer cache to hand it to; the entries are in conf.c already so that
 * the major number is fixed now and not later.
 */
#include "param.h"
#include "systm.h"
#include "conf.h"	/* bdevsw[], for the dump entry */
#include "autoconf.h"
#include "buf.h"
#include "ioctl.h"
#include "disklabel.h"
#include "file.h"		/* FWRITE, for DIOCSBAD */
#include "dkbad.h"
#include "dkstat.h"		/* dk_busy, dk_xfer, dk_wds, dk_seek, dk_mspw */
#include "uio.h"		/* struct uio and struct iovec, for the raw path */
#include "errno.h"

/*
 * Two ATA channels.  The unit number selects the channel and the drive on
 * it: wd0/wd1 are the primary master/slave at 0x1f0 (irq 14) and wd2/wd3
 * the secondary master/slave at 0x170 (irq 15).  Each channel has its own
 * control register (base + 0x206) and interrupt line; the probe learns the
 * port from the machine description and the rest is derived from the unit.
 */
#define	WD_NCHAN	2
static int	wd_port[WD_NCHAN] = { 0x1f0, 0x170 };
static int	wd_ctl[WD_NCHAN]  = { 0x3f6, 0x376 };
static int	wd_irq[WD_NCHAN]  = { 14, 15 };

#define	WD_CHAN(unit)	(((unit) >> 1) & 1)
#define	WD_REG(unit, r)	(wd_port[WD_CHAN(unit)] + (r))
#define	WD_DATA(unit)	WD_REG(unit, 0)
#define	WD_ERROR(unit)	WD_REG(unit, 1)
#define	WD_SEC(unit)	WD_REG(unit, 2)
#define	WD_DRV(unit)	WD_REG(unit, 6)
#define	WD_CMD(unit)	WD_REG(unit, 7)
#define	WD_STAT(unit)	WD_REG(unit, 7)
#define	WD_CTL(unit)	(wd_ctl[WD_CHAN(unit)])

#define	WD_BSY	0x80
#define	WD_DRDY	0x40
#define	WD_DRQ	0x08
#define	WD_ERR	0x01
#define	WD_IDENTIFY	0xec

int	wd_present[NWD];
int	wd_sectors[NWD];
char	wd_model[NWD][41];

/*
 * The device number, decomposed the way 4.3BSD's disk drivers do it.
 *
 * A minor number is (unit << PARTITIONSHIFT) | partition, with
 * PARTITIONSHIFT 3 because d_partitions has 8 entries.  vaxuba/uda.c has
 * exactly this pair:
 *
 *	#define	UNITSHIFT	3
 *	#define	udaunit(dev)	(minor(dev) >> UNITSHIFT)
 *	#define	udapart(dev)	(minor(dev) & UNITMASK)
 *
 * This driver used to pass minor(dev) straight to wd_read() as the unit
 * number.  For /dev/wd0a that is 0 and everything worked, which is why it
 * went unnoticed: the low three bits of the minor were being read as drive
 * select bits, so wd0b would have been read from drive 1.  The ioctl path
 * and the strategy path also disagreed with each other about the encoding,
 * which is the kind of thing that only shows up as a wrong sector.
 *
 * The partition offset comes from the disklabel and is added to every block
 * number, as 4.3BSD's drivers do: bp->b_blkno is a block within the
 * partition, not within the disk.
 */
#define	WDUNITSHIFT	3
#define	wdunit(dev)	(minor(dev) >> WDUNITSHIFT)
#define	wdpart(dev)	(minor(dev) & 07)

struct	disklabel wdlabel[NWD];		/* read on first use, one per drive */
static	int	wdlabelread[NWD];
/*
 * Whether what was read is a label at all.
 *
 * Separate from wdlabelread, which only says the attempt was made.  A blank
 * disk has no label, and the difference matters at exactly one moment: newfs
 * opens a blank disk, asks for its label, is told there is none, and takes
 * the geometry from /etc/disktab instead.  Before this flag the two cases
 * were the same, so an unlabelled disk looked like a disk with zero
 * partitions and every open of it failed -- which is what made `newfs
 * /dev/wd1a rd54' on a fresh target say nothing at all.
 */
static	int	wdlabelok[NWD];
static	int	wdwlabel[NWD];		/* label writes enabled, see DIOCWLABEL */
/*
 *	The DEC STD 144 bad-sector table, one per drive.
 *
 *	bad144(8) writes it into the last track of the drive and mentions
 *	it to the driver with DIOCSBAD; wd_readbad() reads the copy on the
 *	drive at open.  wdbadok is the whole question "is a table in
 *	force": without it wd_badmap() returns every block unchanged, which
 *	is what a disk without the table -- and the boot path, which reads
 *	sector 0 before there is a label to place a table -- must see.
 */
static	struct	dkbad wdbad[NWD];
static	int	wdbadok[NWD];
extern int	wd_readlabel();		/* below, with the ioctl */

/*
 *	The channel queue.  Declared up here, not beside the routines that
 *	use them, because wdprobe() has to establish the interrupt line and
 *	that needs both wdintr() and the "already established" flag.
 *
 *	One queue for the whole channel, not one per drive: both drives hang
 *	off the same cable and the same IRQ line, so there is only ever one
 *	command on the wire.
 */
static	struct buf *wd_head;		/* queued requests */
static	struct buf *wd_tail;
static	struct buf *wd_act;		/* the one on the wire, 0 if idle */
static	int	wd_actunit;
static	int	wd_cur;			/* sector within wd_act */
static	int	wd_nblk;		/* sectors in wd_act */
static	int	wd_errcode;
static	int	wd_actwrite;
static	int	wd_irqset[WD_NCHAN];	/* the line is established once */
static	int	wd_chbusy;		/* the raw path has the channel */
static	int	wdstart(), wd_issue(), wd_pump(), wd_finish();
int	wdintr();			/* the IRQ 14 handler, defined below */
static	void	wd_readbad();
static	long	wd_badmap();
extern	int	wd_badtest();		/* the boot self-test, for main() */

/*
 * wd_wait -- wait for the drive to stop saying it is busy.
 *
 * There is no timeout worth writing here yet: the probe runs before
 * anything can time out, and a drive that is busy forever is a drive that
 * is not going to answer.  The loop bound is what keeps a dead bus from
 * hanging the boot, which is the only thing that has to be true.
 */
/*
 * wd_ready -- wait for the drive to be idle, with no transfer pending.
 *
 * Different from wd_wait(): this is what must be true *before* a command is
 * issued, and DRQ is not part of it.  Asking wd_wait() here made every read
 * fail, because DRQ is clear when a drive is idle and the wait loop ran to
 * its bound and reported an error.
 */
wd_ready(unit)
	int unit;
{
	register int i, st;

	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if ((st & WD_BSY) == 0)
			return (st);
	}
	return (0xff);
}

wd_wait(unit)
	int unit;
{
	register int i, st;

	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		/*
		 * Data is ready when the drive has stopped being busy and
		 * either wants to transfer or has given up.  Waiting only
		 * for BSY to clear returns while the drive is still
		 * thinking, and the identify block is then read out of a
		 * register that has nothing in it yet.
		 */
		if ((st & WD_BSY) == 0 && (st & (WD_DRQ|WD_ERR)))
			return (st);
	}
	return (0xff);
}

wdprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	register int st, i, j;
	register int w;
	register char *p;
	register int chan, unit;
	static int word[256];

	flags = flags;

	/*
	 * The row's port names the channel: 0x1f0 is primary (wd0/wd1),
	 * 0x170 secondary (wd2/wd3), and the row's UNIT names the drive on
	 * it.  Both rows of a channel probe separately -- the master and
	 * the slave -- and each records its own presence.  (This used to
	 * probe the master for both rows, which made an absent slave
	 * report attached and openable with the master's geometry.)
	 */
	if (port == wd_port[0])
		chan = 0;
	else if (port == wd_port[1])
		chan = 1;
	else
		return (PROBE_ABSENT);
	wd_port[chan] = port;
	wd_ctl[chan] = port + 0x206;
	wd_irq[chan] = irq;
	unit = isa_probe_unit;
	if (unit < 0 || unit >= NWD || WD_CHAN(unit) != chan)
		return (PROBE_ABSENT);

	/* Select this drive (drive/head bit 4 is DRV).  Selecting is what
	 * makes the drive answer, and the drive needs 400ns to admit it:
	 * four reads of the status register is the traditional way to
	 * spend it. */
	outb(WD_DRV(unit), 0xa0 | ((unit & 1) << 4));
	inb(WD_STAT(unit)); inb(WD_STAT(unit));
	inb(WD_STAT(unit)); inb(WD_STAT(unit));
	(void)wd_ready(unit);

	outb(WD_SEC(unit), 0);
	outb(WD_REG(unit, 3), 0);
	outb(WD_REG(unit, 4), 0);
	outb(WD_REG(unit, 5), 0);
	outb(WD_CMD(unit), WD_IDENTIFY);

	st = inb(WD_STAT(unit)) & 0xff;
	if (st == 0 || st == 0xff)
		return (PROBE_ABSENT);		/* nothing on the cable */

	st = wd_wait(unit);
	/*
	 * "Nothing in this drive position" answers in one of three ways:
	 * 0xff (a floating bus: the channel has no controller), 0xff from
	 * wd_wait's timeout (DRQ never arrives), or ERR with DRDY set --
	 * the ATA aborted-command status (0x41) an emulated or real channel
	 * gives when IDENTIFY is addressed to a slot with no drive.  All
	 * three are ABSENT, not "answered but not an ATA drive": the boot
	 * check counts a NODRIVER as a defect, and an unpopulated secondary
	 * channel (wd2/wd3 with nothing on -hdc) is not one.
	 */
	if (st == 0xff || (st & WD_ERR))
		return (PROBE_ABSENT);

	/*
	 * 256 words of identify data, taken two at a time.
	 *
	 * The data register is 16 bits wide, and reading the byte beside it
	 * does not read the high half -- 0x1f1 is the error register -- but
	 * it also does not consume the device's word.  So the old byte-pair
	 * loop left every word sitting in the drive's buffer, the model
	 * string came out blank, and the leftovers were still there to be
	 * read by the first sector transfer.
	 */
	for (i = 0; i < 256; i++)
		word[i] = inw(WD_DATA(unit));

	/*
	 * Words 27..46 are the model, ten bytes backwards in pairs: "ST3" is
	 * stored " 3TS".  Copy out what there is and stop at the first pair
	 * that is all blanks.
	 */
	p = wd_model[unit];
	for (i = 27; i < 47; i++) {
		w = word[i];
		*p++ = w >> 8;
		*p++ = w & 0xff;
	}
	*p = '\0';
	for (i = 39; i >= 0 && (wd_model[unit][i] == ' ' ||
	    wd_model[unit][i] == '\0'); i--)
		wd_model[unit][i] = '\0';

	/* Words 60/61 are the sector count, low word first. */
	wd_sectors[unit] = word[60] | (word[61] << 16);
	wd_present[unit] = 1;
	/*
	 *	iostat(1) and vmstat(1) read the dk_* arrays out of /dev/kmem;
	 *	the unit number is the dk slot (wd0 is slot 0).  dk_mspw is
	 *	seconds per 16-bit word, 4.3BSD's unit (see vaxuba/up.c);
	 *	a PIO transfer of about 5 MB/s is a round figure for a drive
	 *	whose speed the controller does not report.  Only the msps
	 *	column depends on it, and only to subtract transfer time
	 *	from busy time.
	 */
	dk_mspw[unit] = .0000003815;
	j = 0;
	for (i = 0; wd_model[unit][i]; i++)
		if (wd_model[unit][i] >= ' ' && wd_model[unit][i] < 0177)
			wd_model[unit][j++] = wd_model[unit][i];
	wd_model[unit][j] = '\0';

	/*
	 *	LET THE DRIVE INTERRUPT.
	 *
	 *	Device control register 0x3f6, bit 1 is nIEN -- "disable
	 *	interrupts".  A power-on reset leaves it clear, but a BIOS is
	 *	free to set it, and if it is set the drive will never assert
	 *	IRQ 14: every transfer would then wait for a completion that
	 *	cannot arrive, and the only symptom would be a machine that
	 *	stopped after the disk printed its model.  Write 0: nIEN
	 *	clear, no software reset (bit 2), interrupts on.
	 */
	outb(WD_CTL(unit), 0);
	if (!wd_irqset[chan]) {
		extern int intr_establish();

		/*
		 *	Established once, per channel.  Both units of a
		 *	channel probe and both pass the same line, so the
		 *	second call would be a second handler on one line;
		 *	intr_establish() refuses that with EBUSY, and the flag
		 *	keeps us from asking.  The secondary channel is a line
		 *	of its own, so the flag is per channel.
		 */
		if (intr_establish(irq, wdintr, "wd", INTR_BIO) == 0)
			wd_irqset[chan] = 1;
		else
			printf("\nwd: cannot establish irq %d", irq);
	}

	printf(" %s, %d sectors", wd_model[unit], wd_sectors[unit]);
	return (PROBE_OK);
}

/*
 * wd_read -- one sector, polled PIO, 28-bit LBA.
 *
 * No DMA and no buffer cache yet, so this is the plainest thing that can
 * work: select, give the drive a block number, ask it to read, wait for the
 * first word, and take 256 of them.  insl would be quicker; inb twice per
 * word is honest and needs nothing new in locore.s.
 *
 * Returns 0 on success, or an errno.
 */
wd_read(unit, blkno, buf)
	int unit;
	long blkno;
	char *buf;
{
	register int i, st, w;

	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (19);			/* ENODEV */
	blkno = wd_badmap(unit, blkno);

	/*
	 *	Select the drive from the minor number.  This used to say
	 *	"unit = unit;" and always pass 0xe0, which hard-wires drive
	 *	0 -- so /dev/wd0a and a device number one higher both read
	 *	the same physical disk, and the buffer cache happily kept
	 *	two separate copies of the same sector under different
	 *	keys.  Bit 4 of the drive/head register is DRV.
	 */
	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4) | ((blkno >> 24) & 0x0f));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	/*
	 *	WAIT FOR THE DRIVE TO BE IDLE, BUT DO NOT FAIL ON A STALE ERR.
	 *
	 *	The error bit in the status register describes the LAST command.
	 *	Writing a command register clears it on real hardware, so a
	 *	previous command's error is not this command's business -- but
	 *	this read used to fail on it, which turned one bad transfer
	 *	into a drive that could never be read again.
	 *
	 *	Measured: a read-ahead one block past the end of the swap disk
	 *	failed and left ERR set; every later read of that drive then
	 *	failed at this check without ever reaching the disk -- which is
	 *	why savecore could write a 64MB core and then not read four
	 *	bytes to clear the dump magic.
	 *
	 *	`st == 0xff' is the timeout: the drive never went not-busy.
	 */
	st = wd_ready(unit);
	if (st == 0xff || (inb(WD_STAT(unit)) & WD_BSY)) {
		printf("wd%d: read never went ready blk %d\n", unit,
		    (int)blkno);
		return (5);			/* EIO */
	}

	outb(WD_SEC(unit), 1);
	outb(WD_REG(unit, 3), blkno & 0xff);
	outb(WD_REG(unit, 4), (blkno >> 8) & 0xff);
	outb(WD_REG(unit, 5), (blkno >> 16) & 0xff);
	/*
	 * The drive/head register is written once, before the command: it
	 * carries the top four bits of the block number as well as the
	 * select bits, and writing it again after the command would be
	 * changing an address the drive is already acting on.
	 */
	outb(WD_CMD(unit), 0x20);			/* READ SECTORS */

	/*
	 * The drive raises DRQ when the first word is ready; the transfer
	 * then has to be taken at the drive's pace, so the loop below reads
	 * whether or not DRQ is still asserted, and trusts the word count
	 * rather than the status.  A status check per word would be slower
	 * than the transfer.
	 */
	st = 0;
	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if (st & WD_ERR)
			return (5);
		if ((st & WD_BSY) == 0 && (st & WD_DRQ))
			break;
	}
	if ((st & WD_DRQ) == 0)
		return (5);

	/*
	 * ONE 16-BIT READ PER WORD, which is what the data register is.
	 *
	 *	This used to be 128 dword reads, on the premise that "an ISA
	 *	chipset answers a 32-bit read of a 16-bit device with two
	 *	16-bit cycles, low word first".  That is true of a chipset
	 *	that collapses the whole access into the device FIFO -- QEMU
	 *	and Bochs both do, which is why the driver has always worked
	 *	there -- and FALSE of a real 16-bit ISA IDE card.  On such a
	 *	card the second cycle goes to addr+2, and for the data port
	 *	addr+2 is 0x1F2, the SECTOR COUNT register, so every second
	 *	word of a sector came back as the sector count.
	 *
	 *	The premise had a stated cause: the assembler's table has
	 *	inb/inl/outb/outl and no 16-bit form, so the driver could not
	 *	say what it meant.  _inw() and _outw() exist now
	 *	(locore.s, emitted as 0x66 0xED / 0x66 0xEF), and this is
	 *	the read that means what it says.
	 *
	 *	Byte reads are still not a substitute, and for a different
	 *	reason worth keeping: the address beside the data port is the
	 *	ERROR register, so inb(0x1f0) | inb(0x1f1) << 8 returns the
	 *	low byte twice and every sector comes back alternating ff
	 *	and 00.
	 */
	for (i = 0; i < 256; i++) {
		w = inw(WD_DATA(unit));
		buf[i * 2] = w & 0xff;
		buf[i * 2 + 1] = (w >> 8) & 0xff;
	}
	return (0);
}

/*
 * wd_readwords / wd_readdwords -- one sector into 256 words, 16-bit or 32.
 *
 *	The two transfer widths side by side, for wd_widthtest.  Everything
 *	else about the command sequence is wd_read()'s, repeated here rather
 *	than parameterised: a width parameter through the read path would be
 *	one more thing for every caller to get right, and this is diagnostic
 *	code that runs once.
 */
static int
wd_readwords(unit, blkno, out)
	int unit;
	long blkno;
	unsigned short *out;
{
	register int i, st;

	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (19);
	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4) | ((blkno >> 24) & 0x0f));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	st = wd_ready(unit);
	if (st == 0xff || (inb(WD_STAT(unit)) & WD_BSY))
		return (5);
	outb(WD_SEC(unit), 1);
	outb(WD_REG(unit, 3), blkno & 0xff);
	outb(WD_REG(unit, 4), (blkno >> 8) & 0xff);
	outb(WD_REG(unit, 5), (blkno >> 16) & 0xff);
	outb(WD_CMD(unit), 0x20);
	st = 0;
	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if (st & WD_ERR)
			return (5);
		if ((st & WD_BSY) == 0 && (st & WD_DRQ))
			break;
	}
	if ((st & WD_DRQ) == 0)
		return (5);
	for (i = 0; i < 256; i++)
		out[i] = inw(WD_DATA(unit));
	(void) st;
	return (0);
}

static int
wd_readdwords(unit, blkno, out)
	int unit;
	long blkno;
	unsigned short *out;
{
	extern int inl();
	register int i, st;
	register long l;

	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (19);
	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4) | ((blkno >> 24) & 0x0f));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	st = wd_ready(unit);
	if (st == 0xff || (inb(WD_STAT(unit)) & WD_BSY))
		return (5);
	outb(WD_SEC(unit), 1);
	outb(WD_REG(unit, 3), blkno & 0xff);
	outb(WD_REG(unit, 4), (blkno >> 8) & 0xff);
	outb(WD_REG(unit, 5), (blkno >> 16) & 0xff);
	outb(WD_CMD(unit), 0x20);
	st = 0;
	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if (st & WD_ERR)
			return (5);
		if ((st & WD_BSY) == 0 && (st & WD_DRQ))
			break;
	}
	if ((st & WD_DRQ) == 0)
		return (5);
	for (i = 0; i < 128; i++) {
		l = inl(WD_DATA(unit));
		out[i * 2] = l & 0xffff;
		out[i * 2 + 1] = (l >> 16) & 0xffff;
	}
	(void) st;
	return (0);
}

/*
 * wd_widthtest -- does a 32-bit read of the data port return two data words?
 *
 *	Reads one sector twice: once with inw(), which is what the port is,
 *	and once with inl(), which is what this driver used to do.  Compares
 *	them word by word and returns the number of words that disagree.
 *
 *	WHY THIS EXISTS.  A dword access to a 16-bit device is two bus
 *	cycles at addr and addr+2.  On a chipset that folds the access into
 *	the device FIFO both cycles read the data port, so the dword is two
 *	data words and everything works.  On a real 16-bit ISA IDE card the
 *	second cycle goes to 0x1F2 -- the SECTOR COUNT register -- so the
 *	even-numbered words come back as data and the odd ones as the count.
 *
 *	Without this test that difference is invisible: the IDENTIFY block's
 *	model string comes out blank and the geometry words are wrong, which
 *	reads as a bad disk rather than as a mis-sized port access.  With it,
 *	a controller that splits is one number in the boot log.
 *
 *	Returns the number of the 256 words that differ, or -1 if the sector
 *	could not be read at all.
 */
int
wd_widthtest(unit, blkno)
	int unit;
	long blkno;
{
	static unsigned short wa[256], wb[256];
	static int lock;
	register int i, n;

	if (unit < 0 || unit >= NWD || !wd_present[unit] || lock)
		return (-1);
	/*
	 *	NO RE-ENTRY: this issues raw commands without the queue, so a
	 *	transfer already in progress must not be disturbed.  The flag
	 *	is set across both reads and cleared on every exit.
	 */
	lock = 1;
	n = -1;
	if (wd_readwords(unit, blkno, wa) == 0 &&
	    wd_readdwords(unit, blkno, wb) == 0) {
		n = 0;
		for (i = 0; i < 256; i++)
			if (wa[i] != wb[i])
				n++;
	}
	/*
	 *	PUT THE DRIVE BACK IN A KNOWN STATE, and this is not tidiness.
	 *
	 *	On a controller that folds dwords into the FIFO, both reads
	 *	consumed exactly one sector and the drive is idle.  On one that
	 *	SPLITS -- the case this test exists to detect -- the dword read
	 *	issued only 128 data cycles, so half the sector is still in the
	 *	drive's buffer and the next command is issued mid-transfer.
	 *	A diagnostic that leaves the disk wedged on precisely the
	 *	machine it was meant to diagnose is worse than no diagnostic.
	 *
	 *	Bit 2 of the device control register is SRST: set, hold briefly,
	 *	clear.  That aborts whatever the drive is doing and returns it
	 *	to idle without losing the medium.
	 */
	outb(WD_CTL(unit), 4);			/* SRST */
	(void) wd_ready(unit);
	outb(WD_CTL(unit), 0);			/* clear SRST, nIEN clear */
	(void) wd_ready(unit);
	lock = 0;
	return (n);
}

/*
 * wd_write -- one sector, polled PIO, 28-bit LBA.
 *
 * wd_read() with the command changed to WRITE SECTORS and the data port
 * driven instead of read.  It exists because wdstrategy() used to call
 * wd_read() for every buffer, whatever its direction -- so every block
 * write in the system was silently performed as a read, the modified data
 * was thrown away, and the old contents were read back over it.  Nothing
 * the port did ever reached the disk.
 *
 * The drive needs a settling delay after the command before the first data
 * word, and DRQ means "ready for a word" in both directions, so the wait is
 * the same.
 *
 * Returns 0 on success, or an errno.
 */
wd_write(unit, blkno, buf)
	int unit;
	long blkno;
	char *buf;
{
	register int i, st;

	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (19);			/* ENODEV */
	blkno = wd_badmap(unit, blkno);

	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4) | ((blkno >> 24) & 0x0f));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	/*
	 *	Same rule as wd_read: wait for the drive to be idle, and do not
	 *	fail on an ERR left by the previous command.  A write is the
	 *	command that would otherwise be lost to a stale error, and a
	 *	lost write is worse than a failed read -- the buffer cache
	 *	would report success for data that never reached the disk.
	 */
	st = wd_ready(unit);
	if (st == 0xff || (inb(WD_STAT(unit)) & WD_BSY))
		return (5);			/* EIO */

	outb(WD_SEC(unit), 1);
	outb(WD_REG(unit, 3), blkno & 0xff);
	outb(WD_REG(unit, 4), (blkno >> 8) & 0xff);
	outb(WD_REG(unit, 5), (blkno >> 16) & 0xff);
	outb(WD_CMD(unit), 0x30);			/* WRITE SECTORS */

	st = 0;
	for (i = 0; i < 100000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if (st & WD_ERR)
			return (5);
		if ((st & WD_BSY) == 0 && (st & WD_DRQ))
			break;
	}
	if ((st & WD_DRQ) == 0)
		return (5);

	/*
	 * One 16-bit write per word.  The byte order within each word is
	 * little-endian, which is how the sector was read in.
	 *
	 * This used to be 128 dword writes, splitting one word into the low
	 * half and the next into the high half.  That relies on the chipset
	 * folding a dword into the device FIFO; a real 16-bit ISA card sends
	 * the second cycle to the next register instead, and for the ATA
	 * data port that register is the sector count.  outw() says what
	 * the port is.
	 */
	for (i = 0; i < 256; i++)
		outw(WD_DATA(unit), ((unsigned char)buf[i * 2] |
		    ((unsigned char)buf[i * 2 + 1] << 8)));
	/*
	 * The write is not finished when the last word goes out: the drive
	 * has to flush it before the next command is issued, and a following
	 * read of the same sector would otherwise get the old contents back.
	 */
	return (wd_ready(unit) & WD_ERR ? 5 : 0);
}

/*
 *	wd_grab / wd_drop -- one user of the controller at a time.
 *
 *	wd_read() and wd_write() command the drive and poll for the result;
 *	the interrupt path commands it from wd_issue() and answers in
 *	wdintr().  There is one command register and one status register, so
 *	two of these interleaved corrupt both.  Before the interrupt path
 *	existed the kernel was non-preemptive and nothing slept in the middle
 *	of a transfer, so this could not happen; now a process sleeps in
 *	biowait() with a command on the wire, and a second one can reach the
 *	port.  These two routines are the exclusion.
 *
 *	wd_chbusy is tested by wdstart(), which therefore will not begin a
 *	queued transfer while a raw one holds the channel.  Setting it before
 *	waiting for wd_act to drain is what makes the wait terminate: with the
 *	flag set, the interrupt that retires the in-flight command cannot start
 *	another, so wd_act stays zero once it falls.  wd_finish() wakes the
 *	waiter.  A second raw user waits on the same address until the first
 *	clears the flag; the loop re-tests, so a spurious wakeup only costs a
 *	reschedule.
 */
static int
wd_grab()
{
	int s;

	/*
	 *	A COLD START POLLS, so there is nothing to exclude: the boot
	 *	path runs one transfer at a time as process 0 and never
	 *	sleeps (see sleep()), so a wait here would spin for ever
	 *	rather than yield.  4.3BSD's uda.c polls while cold for the
	 *	same reason.
	 */
	if (cold)
		return (0);
	s = splbio();
	while (wd_chbusy || wd_act != 0) {
		/*
		 *	Process 0 is the scheduler and cannot sleep -- see the
		 *	synchronous branch in wdstrategy() for why.  Interrupts
		 *	go back on so the transfer being waited for can finish,
		 *	and the loop re-tests.  Everyone else sleeps, and
		 *	wd_finish() wakes it.
		 */
		if (proc0_running()) {
			(void) spl0();
			s = splbio();
			continue;
		}
		sleep((caddr_t)&wd_act, PRIBIO);
	}
	wd_chbusy = 1;
	splx(s);
	return (0);
}

static int
wd_drop()
{
	int s;

	if (cold)
		return (0);
	s = splbio();
	wd_chbusy = 0;
	wakeup((caddr_t)&wd_act);
	wdstart();
	splx(s);
	return (0);
}

/*
 * wd_rwsector -- one sector, holding the channel for exactly that long.
 *
 *	The primitive the label reader, the raw interface and the label write
 *	all use.  It holds the channel across the command-and-poll and no
 *	longer, so it never sleeps while holding it (the caller's uiomove()
 *	happens outside this call).  A dump does not use it: see wddump().
 */
static int
wd_rwsector(unit, blk, buf, rw)
	int unit;
	long blk;
	char *buf;
	int rw;
{
	register int r;

	(void)wd_grab();
	/*
	 *	The polled path (raw devices, and the cold/process-0 strategy
	 *	path) keeps the same counters as the interrupt path: the drive
	 *	is busy for the sector, one transfer and one seek are counted,
	 *	and dk_wds is in 64-byte units (512 bytes is 8 of them, or
	 *	256 words, which iostat multiplies by 32 again).
	 */
	if (unit >= 0 && unit < DK_NDRIVE) {
		dk_busy |= 1 << unit;
		dk_xfer[unit]++;
		dk_seek[unit]++;
		dk_wds[unit] += 512 >> 6;
	}
	if (rw == B_READ)
		r = wd_read(unit, blk, buf);
	else
		r = wd_write(unit, blk, buf);
	if (unit >= 0 && unit < DK_NDRIVE)
		dk_busy &= ~(1 << unit);
	(void)wd_drop();
	return (r);
}

/*
 *	THE INTERRUPT-DRIVEN PATH.
 *
 *	wd_read() and wd_write() above stay exactly as they are, and stay in
 *	use: wddump() writes memory through them during a panic, and 4.3BSD
 *	keeps d_dump separate from strategy for the same reason -- a dead
 *	machine cannot be relied on to take an interrupt, and a dump that
 *	waits for one is a dump that does not happen.  wd_readlabel() also
 *	uses wd_read(), because a label has to be readable before anything
 *	can be queued.
 *
 *	Everything else goes through wdstrategy(), which now queues the
 *	buffer and returns.  The request completes in wdintr(), on IRQ 14,
 *	and iodone() there is what wakes biowait().
 *
 *	That is the shape 4.3BSD's disk drivers have -- strategy queues and
 *	starts, the interrupt finishes and restarts -- and it is what makes
 *	the wait for a seek and a rotation cost nothing instead of costing
 *	a spin.  The buffer cache already expects it: getblk() sleeps on
 *	B_WANTED when a buffer is busy, which is only correct if "busy"
 *	means "someone else is transferring it", and that is now true.
 *
 *	ONE TRANSFER AT A TIME, across both units, because both drives are on
 *	the same ATA channel: a second request cannot be on the wire while
 *	the first is, so a queue deeper than one would only hide that.
 *
 *	bp->b_blkno IS NOT MODIFIED to hold the partition offset, although
 *	4.3BSD's strategy routines do that.  A buffer is hashed by b_blkno
 *	when it is inserted into the cache, and changing the key it was
 *	inserted under is how a brelse() removes the wrong entry; the offset
 *	is computed at issue time instead.
 */
/*
 * wd_pump -- move one sector between the drive and the buffer.
 *
 *	The loop is wd_read()/wd_write()'s, verbatim and for the same
 *	reason: the data register is a 16-bit port and is read with inw(),
 *	one word per iteration.  The 32-bit split this used to do depends on
 *	the chipset folding a dword into the FIFO, which a real 16-bit ISA
 *	card does not do -- see the note in wd_read().
 */
static int
wd_pump()
{
	register struct buf *bp = wd_act;
	register char *buf;
	register int i;
	register int w;
	register int unit;

	unit = wd_actunit;
	buf = (char *)bp->b_un.b_addr + wd_cur * 512;
	if (wd_actwrite) {
		for (i = 0; i < 256; i++)
			outw(WD_DATA(unit), ((unsigned char)buf[i * 2] |
			    ((unsigned char)buf[i * 2 + 1] << 8)));
		return (0);
	}
	for (i = 0; i < 256; i++) {
		w = inw(WD_DATA(unit));
		buf[i * 2] = w & 0xff;
		buf[i * 2 + 1] = (w >> 8) & 0xff;
	}
	return (0);
}

/*
 * wd_issue -- put one sector on the wire.
 *
 *	Count 1, always: one command per sector, so an interrupt completes a
 *	known amount of work and an error costs one sector rather than a
 *	whole buffer.  A multi-sector command would be fewer interrupts and
 *	is the obvious improvement when throughput matters; correctness does
 *	not depend on it.
 */
static int
wd_issue()
{
	register struct buf *bp = wd_act;
	register int unit = wd_actunit;
	register int part;
	register long blk;

	part = wdpart(bp->b_dev);
	blk = bp->b_blkno + (long)wdlabel[unit].d_partitions[part].p_offset
	    + (long)wd_cur;
	blk = wd_badmap(unit, blk);
	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4) | ((blk >> 24) & 0x0f));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	/*
	 *	Wait for the drive to finish acknowledging the select, and
	 *	clear nIEN again before every command.  Probe clears it once,
	 *	but the control register also carries SRST, and an emulator
	 *	that leaves nIEN set -- or a reset that restores it -- would
	 *	silently suppress every interrupt from then on.  One port
	 *	write per command is cheaper than that failure.
	 */
	(void) wd_ready(unit);
	outb(WD_CTL(unit), 0);
	outb(WD_SEC(unit), 1);
	outb(WD_REG(unit, 3), blk & 0xff);
	outb(WD_REG(unit, 4), (blk >> 8) & 0xff);
	outb(WD_REG(unit, 5), (blk >> 16) & 0xff);
	outb(WD_CMD(unit), wd_actwrite ? 0x30 : 0x20);
	/*
	 *	PUSH THE WRITE DATA HERE, not from the interrupt.
	 *
	 *	This is the difference that made every write hang.  A drive
	 *	asks for write data by setting DRQ, and QEMU 0.11's IDE model
	 *	-- like the real hardware -- does NOT raise an interrupt to
	 *	say so: it sets DRQ and waits.  A handler that expected a DRQ
	 *	interrupt never got one, so the buffer sat on the wire for
	 *	ever while the 8259 showed nothing pending.  Measured exactly
	 *	that: status 0x58 (DRQ, not busy), slave IRR 0.
	 *
	 *	386BSD's driver, which ran on QEMU and Bochs, does the same:
	 *	wdstart() returns immediately for a read and falls through to
	 *	poll DRQ and `outsw' the sector for a write.  The interrupt
	 *	then means only "done", for both directions.
	 */
	if (wd_actwrite) {
		register char *buf;
		register int i, want;

		want = 0;
		for (i = 0; i < 1000000; i++) {
			want = inb(WD_STAT(unit)) & 0xff;
			if ((want & WD_BSY) == 0 && (want & WD_DRQ))
				break;
			if (want & WD_ERR)
				break;
		}
		if ((want & WD_DRQ) == 0 || (want & WD_ERR)) {
			wd_errcode = EIO;
			return (1);
		}
		buf = (char *)bp->b_un.b_addr + wd_cur * 512;
		for (i = 0; i < 256; i++)
			outw(WD_DATA(unit), ((unsigned char)buf[i * 2] |
			    ((unsigned char)buf[i * 2 + 1] << 8)));
	}
	return (0);
}

/*
 * wd_finish -- retire the buffer and start the next.
 */
static int
wd_finish()
{
	register struct buf *bp = wd_act;

	if (wd_actunit >= 0 && wd_actunit < DK_NDRIVE)
		dk_busy &= ~(1 << wd_actunit);
	wd_act = 0;
	if (wd_errcode != 0) {
		bp->b_flags |= B_ERROR;
		bp->b_error = wd_errcode;
		bp->b_resid = bp->b_bcount - wd_cur * 512;
	} else
		bp->b_resid = 0;
	iodone(bp);
	wdstart();
	/*
	 *	A raw writer waiting for the channel to go idle sleeps on this
	 *	address; the transfer it is waiting for has just retired.
	 */
	wakeup((caddr_t)&wd_act);
	return (0);
}

/*
 * wdstart -- take the next queued request and put its first sector out.
 */
static int
wdstart()
{
	register struct buf *bp;

	/*
	 *	Defer while the raw path has the channel.  wd_physio() sets
	 *	wd_chbusy and then waits for wd_act to drain, so a transfer
	 *	already on the wire finishes and no new one starts underneath
	 *	it; when wd_physio() is done it clears the flag and calls back
	 *	here to resume the queue.  Strategy therefore never sleeps --
	 *	it queues and returns -- which it must not do, because swap
	 *	and paging reach it with interrupts disabled.
	 */
	if (wd_act != 0 || wd_chbusy)
		return (0);
	bp = wd_head;
	if (bp == 0)
		return (0);
	wd_head = bp->b_actf;
	if (wd_head == 0)
		wd_tail = 0;
	bp->b_actf = 0;
	wd_act = bp;
	wd_actunit = wdunit(bp->b_dev);
	wd_cur = 0;
	wd_errcode = 0;
	wd_actwrite = (bp->b_flags & B_READ) == 0;
	wd_nblk = bp->b_bcount / 512;
	if (wd_nblk < 1)
		wd_nblk = 1;
	/*
	 *	iostat's counters, as the 4.3BSD VAX drivers keep them: one
	 *	transfer and one seek per request, the word count in 64-byte
	 *	units (dk_wds * 32 is 16-bit words), and the bus-busy bit set
	 *	for the whole request and cleared in wd_finish().
	 */
	if (wd_actunit >= 0 && wd_actunit < DK_NDRIVE) {
		dk_busy |= 1 << wd_actunit;
		dk_xfer[wd_actunit]++;
		dk_seek[wd_actunit]++;
		dk_wds[wd_actunit] += bp->b_bcount >> 6;
	}
	if (wd_issue() != 0) {
		wd_errcode = EIO;
		wd_finish();
	}
	return (0);
}

/*
 * wd_busywait -- wait, bounded, for the drive to drop BSY.
 *
 *	Returns the status with BSY clear, or 0xff if the drive never let go
 *	(the timeout).  Bounded because a dead bus must not hang a machine;
 *	the bound is generous enough for a sector on a real drive.
 */
static int
wd_busywait(unit)
	int unit;
{
	register int i, st;

	for (i = 0; i < 1000000; i++) {
		st = inb(WD_STAT(unit)) & 0xff;
		if ((st & WD_BSY) == 0)
			return (st);
	}
	return (0xff);
}

/*
 * wdintr -- the channel's interrupt.
 *
 *	One interrupt can mean three things, and the status register is the
 *	only way to tell them apart:
 *
 *	  BSY still set     the drive is still working; another interrupt
 *			    follows, so there is nothing to do yet.
 *	  ERR set           the command failed; retire the buffer with EIO.
 *	  DRQ set           a sector is ready to move -- pump it, then look
 *			    again, because the command may also be finished.
 *	  neither           the sector is done: start the next one, or
 *			    retire the buffer.
 *
 *	The "pump then look again" order is required.  A drive may raise one
 *	interrupt per sector, or one when the data is ready and another when
 *	the command completes; checking for completion only AFTER moving the
 *	data makes the handler correct for both, instead of waiting for an
 *	interrupt that a one-interrupt drive will never send.
 */
wdintr(irq)
	int irq;
{
	register struct buf *bp;
	register int st, unit, chan;

	/*
	 *	Which channel rang is the interrupt line: IRQ 14 is the
	 *	primary, 15 the secondary.  Reading the status has to use
	 *	that channel's register even before there is a buffer, so
	 *	the channel is known from irq here and from the active
	 *	request afterwards.
	 */
	chan = (irq == wd_irq[1]) ? 1 : 0;
	unit = chan << 1;
	/*
	 *	READ THE STATUS FIRST, even before deciding the interrupt is
	 *	ours.  The drive holds INTRQ asserted until the status register
	 *	is read, so returning without reading it on a phantom interrupt
	 *	(the drive finishing a command nobody queued) would leave the
	 *	line asserted and the handler running for ever.  One status
	 *	read retires the assertion whether or not there is a buffer to
	 *	finish.
	 */
	st = inb(WD_STAT(unit)) & 0xff;
	bp = wd_act;
	if (bp == 0)
		return (0);		/* nothing queued: a phantom */
	/*
	 *	AND THE LINE HAS TO BE THE ACTIVE REQUEST'S CHANNEL.
	 *
	 *	The two channels have separate lines but share one wd_act: a
	 *	request on wd2 (secondary, IRQ 15) can be on the wire when
	 *	IRQ 14 rings, and this handler used to take the primary's
	 *	status, find no DRQ in it, and go on to pass that status to
	 *	the wd2 buffer -- failing the transfer with EIO, or resuming
	 *	it on the strength of another drive's status.  The request it
	 *	retired is then issued again with no interrupt left to
	 *	complete it, and the process sits in biowait for ever.
	 *	Measured with the gdbstub on `dump 0fs /mnt/rel/rootdump` and
	 *	on `dd if=/dev/wd1a of=/mnt/x': wd_act a wd2 read at cur 0,
	 *	nothing pending on the slave PIC, and the machine idle.
	 *
	 *	The stray edge has a real source and is not a phantom.  The
	 *	raw path (wd_read/wd_write) polls a command on ONE channel and
	 *	never lets an interrupt take it, but the drive still raises
	 *	the line, and the pending edge stays latched in the 8259
	 *	even after the polled status reads have lowered the line --
	 *	the IRR bit is cleared by the CPU's acknowledge, not by a
	 *	status read.  So a raw read of wd1a (the dump path) leaves
	 *	IRQ 14 pending, it is delivered while a buffered request on
	 *	wd2 is in flight, and the two must not be confused.  The
	 *	status read above has already acknowledged this line; a
	 *	request on the other channel is none of its business.
	 */
	if (WD_CHAN(wd_actunit) != chan)
		return (0);
	unit = wd_actunit;
	/*
	 *	ONE COMMAND, ONE INTERRUPT -- so never return hoping for
	 *	another unless the drive has actually asked for something.
	 *
	 *	A single-sector READ SECTORS or WRITE SECTORS asserts INTRQ
	 *	once, when it is done with (or ready for) the sector.  The
	 *	first version of this handler returned whenever BSY was still
	 *	set, on the theory that another interrupt would follow; it
	 *	does not, so the buffer was never completed, biowait() spun
	 *	for ever, and the machine stopped between the swap self-check
	 *	and pmap_releasetest with no panic to say why.  Wait the
	 *	command out instead, bounded.
	 */
	if (st & WD_BSY)
		st = wd_busywait(unit);
	if (st == 0xff || (st & WD_ERR)) {
		wd_errcode = EIO;
		(void)inb(WD_ERROR(unit));	/* read the error register; clears it */
		wd_finish();
		return (0);
	}
	if (!wd_actwrite && (st & WD_DRQ))
		wd_pump();
	/*
	 *	After the data moves the drive spends a moment writing or
	 *	committing the sector.  Wait that out too; DRQ still set
	 *	afterwards would mean the drive wants a second sector, which
	 *	count 1 never promised, so it is an error rather than
	 *	something to keep feeding.
	 */
	st = wd_busywait(unit);
	if (st == 0xff || (st & (WD_ERR|WD_DRQ))) {
		wd_errcode = EIO;
		(void)inb(WD_ERROR(unit));
		wd_finish();
		return (0);
	}
	wd_cur++;
	if (wd_cur >= wd_nblk)
		wd_finish();
	else if (wd_issue() != 0) {
		wd_errcode = EIO;
		wd_finish();
	}
	return (0);
}

/*
 * The block device entry points.  There is no buffer cache for them to use
 * yet, so every one of these says so rather than pretending: an open that
 * succeeds and a read that returns nothing is how a filesystem bug gets
 * blamed on the filesystem.
 */
wdopen(dev, flag)
	int dev, flag;
{
	register int unit;

	flag = flag;
	unit = wdunit(dev);
	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (19);			/* ENODEV */
	/*
	 * 4.3BSD's drivers read the label at open (udaopen calls
	 * readdisklabel through uda_rainit).  Doing it here as well as in
	 * wdstrategy() costs one test and means an open either succeeds
	 * with a usable label or fails, rather than succeeding and then
	 * failing every read.
	 */
	if (!wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	/*
	 *	The bad-sector table is read at open, the way 4.3BSD's disk
	 *	drivers do: bad144(8) can rewrite it while the machine runs
	 *	and a reopen is then what makes the driver see the new one --
	 *	DIOCSBAD is the faster path, this is the one that works after
	 *	an unrelated write to the raw device.
	 */
	wd_readbad(unit);
	/*
	 * An unlabelled disk still opens.
	 *
	 * 4.3BSD's disk drivers do not validate the label at open -- they
	 * read it if they can and carry on -- and newfs depends on that: its
	 * first act is to open a disk that has no label yet.  Only a
	 * partition beyond what a *valid* label declares is refused.
	 */
	if (wdlabelok[unit] && wdpart(dev) >= wdlabel[unit].d_npartitions)
		return (19);
	return (0);
}

wdclose(dev, flag)
	int dev, flag;
{
	dev = dev;
	flag = flag;
	return (0);
}

/*
 * wdstrategy -- queue one buffer and start it.
 *
 * 4.3BSD's shape: strategy validates, queues, and calls the start routine;
 * the interrupt finishes the transfer and calls iodone().  It used to do the
 * whole transfer here, spinning on the status register, with a note saying
 * getblk() would have to learn to sleep on B_WANTED when this became
 * interrupt-driven.  It already could -- getblk() sleeps on B_WANTED for a
 * busy buffer, which is exactly right once "busy" means "on the wire".
 */
wdstrategy(bp)
	register struct buf *bp;
{
	register int unit, part, s;
	register daddr_t base;

	unit = wdunit(bp->b_dev);
	part = wdpart(bp->b_dev);
	/*
	 * The label has to be read before a block number can be translated.
	 * 4.3BSD reads it at open time; this reads it on first use instead,
	 * because the kernel's own boot checks read sector 0 through the
	 * buffer cache before anything opens the device.  wd_readlabel()
	 * calls wd_read() directly, so there is no recursion through here.
	 */
	if (unit >= 0 && unit < NWD && !wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	/*
	 * The block number in a buffer is relative to the partition, so the
	 * partition's starting sector is added before the controller sees
	 * the number.  4.3BSD's drivers do this in the strategy routine
	 * (vaxuba/uda.c: "bp->b_blkno + pp->p_offset"), not in the callers,
	 * because every caller -- the buffer cache, mountfs, the label
	 * reader -- addresses its partition from zero.
	 */
	if (unit < 0 || unit >= NWD || part >= wdlabel[unit].d_npartitions) {
		bp->b_flags |= B_ERROR;
		bp->b_error = ENXIO;
		bp->b_resid = bp->b_bcount;
		iodone(bp);
		return;
	}
	base = bp->b_blkno + wdlabel[unit].d_partitions[part].p_offset;

		/*
	 * The label sector is read-only unless DIOCWLABEL said otherwise.
	 *
	 * 4.3BSD's uda.c has exactly this test and this error --
	 *
	 *	if (bp->b_blkno == 0 && (bp->b_flags & B_READ) == 0 &&
	 *	    ra->ra_wlabel == 0) {
	 *		bp->b_error = EROFS;
	 *
	 * -- and disklabel(8) turns the flag on around its own write of the
	 * label.  Without the test the flag would be decoration, and a
	 * program writing at block 0 would quietly destroy the label that
	 * every later open depends on.
	 */
	if (base == 0 && (bp->b_flags & B_READ) == 0 && wdwlabel[unit] == 0) {
		bp->b_flags |= B_ERROR;
		bp->b_error = EROFS;
		bp->b_resid = bp->b_bcount;
		iodone(bp);
		return;
	}
	/*
	 *	POLL IN THE TWO CONTEXTS THAT CANNOT SLEEP: a cold start, and
	 *	process 0.
	 *
	 *	Both are the same fact.  An interrupt-driven wait ends in
	 *	biowait() -> sleep(), and sleep() works by switching to the
	 *	scheduler and being switched back when wakeup() makes the
	 *	process runnable again.  Process 0 is the scheduler, and this
	 *	port never puts it back on a run queue: sched() runs it in a
	 *	loop and swtchto(&proc[0]) is how it is re-entered, so a sleep
	 *	it takes cannot be undone -- nothing will ever set it runnable
	 *	again.  4.3BSD can let its swapper sleep because wakeup() ->
	 *	setrun() puts process 0 on a queue and it is resumed from the
	 *	saved PCB; this port has no such path.
	 *
	 *	So process 0's transfers are done synchronously, through the
	 *	same polled wd_read()/wd_write() the dump path uses.  That is
	 *	not a shortcut around the interrupt path -- it is what the
	 *	port already assumed: its own comment in vm_sched.c says
	 *	process 0 "is the only context here that may sleep in
	 *	biowait()", which was true only because I/O completed before
	 *	biowait() looked.  Making the disk interrupt-driven is what
	 *	changed that, so the assumption is now made explicit.
	 *
	 *	Measured otherwise: mempress got as far as filling the swap
	 *	area and then stopped dead after four pmap censuses, with
	 *	interrupts effectively off and nothing else able to run.
	 */
	if (cold || proc0_running()) {
		register int nblk, i, r;

		nblk = bp->b_bcount / 512;
		if (nblk < 1)
			nblk = 1;
		for (i = 0; i < nblk; i++) {
			r = wd_rwsector(unit, base + i,
			    (char *)bp->b_un.b_addr + i * 512,
			    (bp->b_flags & B_READ) ? B_READ : B_WRITE);
			if (r != 0) {
				bp->b_flags |= B_ERROR;
				bp->b_error = r;
				bp->b_resid = bp->b_bcount - i * 512;
				iodone(bp);
				return;
			}
		}
		bp->b_resid = 0;
		iodone(bp);
		return;
	}
	/*
	 *	Queue it and return.  The transfer happens in wdintr(); this
	 *	function no longer touches the drive at all, which is the whole
	 *	point -- the caller sleeps in biowait() instead of spinning on
	 *	the status register for a seek and a rotation.
	 *
	 *	splbio around the queue, because the interrupt can arrive the
	 *	moment the command goes out and wdstart() must not be re-entered
	 *	between reading the head and linking a new tail.
	 */
	s = splbio();
	bp->b_actf = 0;
	if (wd_tail != 0)
		wd_tail->b_actf = bp;
	else
		wd_head = bp;
	wd_tail = bp;
	wdstart();
	splx(s);
}

/*
 * wdpsize -- the size of the partition, in sectors.
 *
 * 4.3BSD's d_psize returns the size of the partition the device number
 * names, not the size of the drive: that is what the file system is sized
 * against.  Returning wd_sectors -- the whole drive -- tells the buffer
 * cache that /dev/wd0a is as large as the disk, which is wrong the moment
 * there are two partitions.
 */
wdpsize(dev)
	int dev;
{
	register int unit, part;

	unit = wdunit(dev);
	part = wdpart(dev);
	if (unit < 0 || unit >= NWD)
		return (0);
	if (!wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	if (part >= wdlabel[unit].d_npartitions ||
	    wdlabel[unit].d_partitions[part].p_size == 0)
		return (wd_sectors[unit]);	/* no label: whole drive */
	return ((int)wdlabel[unit].d_partitions[part].p_size);
}

/*
 * wddump -- write memory to the dump area, for dumpsys().
 *
 *	4.3BSD hands the whole job to the device: dumpsys() works out dumplo
 *	and calls bdevsw[].d_dump, and the driver does the rest, because the
 *	driver is the only thing that knows the geometry.  vaxuba/uda.c has to
 *	be bribed into existence from inside a panic -- its Unibus map rebuilt
 *	by hand, a command and response descriptor written into a page the
 *	controller can reach.  wdstrategy() is queued and interrupt driven now,
 *	but a dump cannot rely on that, so this calls the synchronous wd_write()
 *	directly: the same sectors, one call per page, on a machine whose
 *	interrupt system may be exactly what just failed.
 *
 *	`dumpsize' is how many pages to write.  It is a global rather than a
 *	parameter for the reason 4.3BSD keeps one in machdep.c -- dumpsys()
 *	has no room for extra state inside a panic -- and it gives the boot
 *	self-test a way to exercise this whole path without writing sixteen
 *	megabytes on every boot.  Zero means "as many as the area holds".
 *
 *	The error set is 4.3BSD's d_dump set: ENXIO for no such device or one
 *	that never probed, EINVAL when the area cannot hold a page, EIO on a
 *	transfer error, 0 on success.
 */
wddump(dev)
	dev_t dev;
{
	register int unit, err, npages, i, part;
	register long nblk, off;

	unit = wdunit(dev);
	if (unit < 0 || unit >= NWD)
		return (ENXIO);
	/*
	 *	TAKE THE CHANNEL, absolutely.  Everything below runs in a
	 *	panic: nothing that was queued is going to be finished, and
	 *	wd_grab() -- which wd_readlabel() and the raw helpers use --
	 *	would otherwise sleep waiting for a transfer whose interrupt
	 *	may never come.  Clearing the queue makes those waits no-ops.
	 *	The drive itself is left as it is; wd_write()/wd_read() wait
	 *	for it to be ready before each command.
	 */
	wd_act = 0;
	wd_head = 0;
	wd_tail = 0;
	wd_chbusy = 0;
	if (!wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	/*
	 *	THE PARTITION OFFSET, which wdstrategy() used to add.
	 *
	 *	dumplo is a block number inside the dump partition, and the
	 *	driver addresses the drive: the gap between them is p_offset.
	 *	These writes go straight to wd_write() now, so the addition
	 *	has to happen here or the dump lands at the wrong sector --
	 *	and the readback, which still goes through wdstrategy() and
	 *	still adds it, then reads somewhere else.  Measured as
	 *	"the dumped pages read back as memory" failing on a dump that
	 *	had written fine.
	 */
	part = wdpart(dev);
	off = 0;
	if (wdlabelok[unit] && part < wdlabel[unit].d_npartitions)
		off = (long)wdlabel[unit].d_partitions[part].p_offset;
	npages = dumppages(dev);
	if (npages <= 0)
		return (EINVAL);
	if (dumpsize > 0 && dumpsize < npages)
		npages = dumpsize;
	nblk = NBPG / 512;
	for (i = 0; i < npages; i++) {
		/*
		 *	SYNCHRONOUSLY, through wd_write() and not through
		 *	wdstrategy().  Strategy now queues the buffer and
		 *	returns, and the transfer completes on IRQ 14 -- which a
		 *	machine in the middle of a panic cannot be relied on to
		 *	take.  That is why 4.3BSD keeps d_dump separate from the
		 *	strategy routine instead of calling it, and this is that
		 *	separation: the same sectors, moved by the code that
		 *	polls, on a machine whose interrupt system may be exactly
		 *	what just failed.
		 */
		{
			register int k, r;
			register long blk;

			blk = off + dumplo + (long)i * nblk;
			for (k = 0; k < (int)nblk; k++) {
				r = wd_write(wdunit(dev), blk + k,
				    (char *)ctob((long)i) + k * 512);
				if (r != 0) {
					dumpsize = i;
					return (r);
				}
			}
		}
	}
	dumpsize = npages;

	/*
	 *	AND THE PAGE THAT HOLDS `dumpsize' HAS TO BE WRITTEN AGAIN.
	 *
	 *	dumpsize lives in the kernel's BSS at about 1.5MB, so the page
	 *	containing it was copied out EARLY in the loop above -- while
	 *	the variable still held 0, because this line is what sets it.
	 *	The dump on disk therefore said "0 pages" for ever, and every
	 *	reader had to infer the extent from the partition's geometry
	 *	instead of being told.
	 *
	 *	savecore(8) does not infer: it reads `_dumpsize' out of the
	 *	dump and copies that many pages.  With a stale 0 it would save
	 *	nothing at all and report success.  So the page is rewritten
	 *	now that the value is final.
	 *
	 *	One extra page write, at panic time, on a machine that is
	 *	already dying -- and if it fails there is nothing useful to do
	 *	about it, because the dump it would have fixed is the one that
	 *	just failed.
	 */
	{
		register int fix;

		/*
		 *	FLOOR, not the btoc() ceiling.  btoc() rounds an
		 *	address UP to the next page boundary, which is right
		 *	for "how many pages does this span" and wrong for
		 *	"which page holds this address": for a variable at
		 *	0x17d260 it answers 382 while the address is in page
		 *	381, so the first version of this wrote the page
		 *	AFTER the one it meant and fixed nothing.
		 */
		fix = (unsigned)&dumpsize / NBPG;
		if (fix >= 0 && fix < npages) {
			register int k;
			register long blk;

			blk = off + dumplo + (long)fix * nblk;
			for (k = 0; k < (int)nblk; k++)
				(void)wd_write(wdunit(dev), blk + k,
				    (char *)ctob((long)fix) + k * 512);
		}
	}
	return (0);
}

/*
 * The disklabel, and the ioctl that hands it out.
 *
 * 4.3BSD's disk drivers read the label at open time and keep it, because
 * mountfs() needs three things from it before it can read a superblock:
 * the sector size, the fragment and block sizes of the partition, and
 * whether the partition is even a 4.3BSD file system.  It asks through
 * bdevsw[].d_ioctl with DIOCGPART, which is why every 4.3BSD disk driver
 * has an ioctl entry point and why the slot cannot be left null.
 *
 * This port had none of that: the boot check read sector 0 through the
 * buffer cache and looked for the magic number, which proves the disk
 * works but tells mountfs() nothing.  With the real ufs_mount.c in the
 * kernel, that distinction stopped being academic -- mountfs() calls
 * d_ioctl unconditionally.
 *
 * The label is read once, lazily, on first open.  A drive with no label is
 * left with a zeroed one and DIOCGPART still succeeds (p_fstype 0), which
 * makes mountfs() fail cleanly with EINVAL instead of faulting.
 */
wd_readlabel(unit)
	int unit;
{
	static char secbuf[DEV_BSIZE];
	register struct disklabel *lp;
	register int i;

	if (unit < 0 || unit >= NWD)
		return (EINVAL);
	lp = &wdlabel[unit];
	for (i = 0; i < DEV_BSIZE; i++)
		secbuf[i] = 0;
	if (wd_rwsector(unit, 0L, secbuf, B_READ) != 0)
		return (EIO);
	/*
	 * Find the label rather than assume where it is.
	 *
	 *	4.3BSD's readdisklabel() searches the sector for a
	 *	word-aligned struct disklabel whose two magic numbers are
	 *	right and whose checksum is zero, and so does this.  The
	 *	label lives at LABELOFFSET (64) inside the sector, after the
	 *	boot block, but a label written by any earlier version of a
	 *	driver -- or by a tool with a different idea of the offset --
	 *	should still be found, and a search is the only answer that
	 *	cannot be off by one.
	 *
	 *	This used to copy from byte 0 and compare the magic there,
	 *	which is why the *medium* (whose label really is at 64) read
	 *	as unlabelled, and why the disk this port installed read as
	 *	labelled: disklabel -w had written the struct at byte 0 to
	 *	match the reader.  Both were wrong in the same way, so they
	 *	agreed -- the boot self-check comparing the real format
	 *	against the driver's idea of it is what caught it.
	 */
	{
		register struct disklabel *dlp;

		for (dlp = (struct disklabel *)secbuf;
		    dlp <= (struct disklabel *)(secbuf + DEV_BSIZE -
			sizeof (struct disklabel));
		    dlp = (struct disklabel *)((char *)dlp + sizeof (long))) {
			if (dlp->d_magic == DISKMAGIC &&
			    dlp->d_magic2 == DISKMAGIC &&
			    wd_ckcksum(dlp) == 0) {
				*lp = *dlp;
				wdlabelok[unit] = 1;
				return (0);
			}
		}
	}
	/*
	 * Nothing found.  Two statements used to follow the return here --
	 * `wdlabelok[unit] = 1; return (0);' -- left behind when this stopped
	 * copying from byte 0 and started searching.  Unreachable, and worse
	 * than untidy: read on its own it says a disk with no label is
	 * labelled, which is the opposite of what this function promises.
	 */
	wdlabelok[unit] = 0;
	return (EINVAL);
}

/*
 * wd_badtableok -- is this sector a well-formed DEC STD 144 bad-sector
 * table?
 *
 *	The table is 512 bytes: a cartridge serial number, two words that
 *	must be zero, and 126 {cylinder, track/sector} pairs in ascending
 *	order, terminated by 0xffff/0xffff.  bad144(8) writes that shape;
 *	a disk whose last track is all zeros (this emulator's, and any
 *	unformatted track) is NOT one, because it has no terminator.  That
 *	distinction is load-bearing: an all-zero entry names cylinder 0
 *	track 0 sector 0, and taking it as valid would map sector 0 -- the
 *	label -- to a replacement sector and make the disk unreadable.
 *
 *	Returns 1 if the table may be used.
 */
int
wd_badtableok(db, lp)
	struct dkbad *db;
	struct disklabel *lp;
{
	register int i;
	register unsigned cyl, ts;
	register long prev, sn;

	if (db->bt_mbz != 0 || db->bt_flag != 0)
		return (0);
	if (lp->d_nsectors == 0 || lp->d_ntracks == 0)
		return (0);
	prev = 0;
	for (i = 0; i < 126; i++) {
		cyl = db->bt_bad[i].bt_cyl;
		ts = db->bt_bad[i].bt_trksec;
		if (cyl == 0xffff && ts == 0xffff)
			return (1);
		if (cyl >= lp->d_ncylinders ||
		    (ts >> 8) >= lp->d_ntracks ||
		    (ts & 0xff) >= lp->d_nsectors)
			return (0);
		sn = ((long)cyl * lp->d_ntracks + (ts >> 8)) *
		    lp->d_nsectors + (ts & 0xff);
		if (i > 0 && sn <= prev)
			return (0);
		prev = sn;
	}
	return (0);		/* no terminator: the entries ran off the end */
}

/*
 * wd_badaddr -- the block that actually holds `blk', given a label and a
 * bad-sector table.
 *
 *	The replacement for the i'th bad sector is the i'th sector working
 *	backwards from the one before the last track --
 *
 *		size - d_nsectors - 1 - i,   size = d_ncylinders*d_secpercyl
 *
 *	which is bad144(8)'s own `size - d_nsectors - 1' and the VAX
 *	hp driver's arithmetic.  A block not in the table is its own
 *	address.  Exported so the boot self-test can check both in one
 *	place with a synthetic label and table.
 */
long
wd_badaddr(lp, db, blk)
	struct disklabel *lp;
	struct dkbad *db;
	long blk;
{
	register int cyl, trk, sec, i;

	if (lp->d_secpercyl == 0 || lp->d_nsectors == 0)
		return (blk);
	cyl = blk / lp->d_secpercyl;
	trk = (blk % lp->d_secpercyl) / lp->d_nsectors;
	sec = blk % lp->d_nsectors;
	i = isbad(db, cyl, trk, sec);
	if (i < 0)
		return (blk);
	return ((long)lp->d_ncylinders * lp->d_secpercyl -
	    lp->d_nsectors - 1 - i);
}

/*
 * wd_badmap -- where a block lives once the drive's bad-sector table is
 * taken into account.
 *
 *	Called with the ABSOLUTE block number (partition offset already
 *	added), from wd_read(), wd_write() and wd_issue().  With no table
 *	in force it is the identity, which is the common case.
 */
static long
wd_badmap(unit, blk)
	int unit;
	long blk;
{
	if (unit < 0 || unit >= NWD)
		return (blk);
	if (!wdbadok[unit] || !wdlabelok[unit])
		return (blk);
	return (wd_badaddr(&wdlabel[unit], &wdbad[unit], blk));
}

/*
 * wd_readbad -- read the bad-sector table from the drive, if it has one.
 *
 *	Five identical copies live in the first five even sectors of the
 *	drive's last track (dkbad.h); the first well-formed one is used.
 *	The track is found from the GEOMETRY (d_ncylinders*d_secpercyl),
 *	not from d_secperunit: the latter is the usable extent and on a
 *	real RD54 stops before the last track, which is where bad144(8)
 *	writes -- the same reason HISTORY's "bad144 was reading past the
 *	end of a truncated drive" grew the images to the full geometry.
 *
 *	An absent or malformed table leaves wdbadok clear: the drive is
 *	then treated as having no bad sectors, exactly as before.
 */
static void
wd_readbad(unit)
	int unit;
{
	static char secbuf[DEV_BSIZE];
	register struct disklabel *lp;
	register struct dkbad *db;
	register long size;
	register int i;

	if (unit < 0 || unit >= NWD)
		return;
	wdbadok[unit] = 0;
	if (!wdlabelok[unit])
		return;
	lp = &wdlabel[unit];
	if (lp->d_nsectors == 0 || lp->d_secpercyl == 0 ||
	    lp->d_ncylinders == 0)
		return;
	size = (long)lp->d_ncylinders * lp->d_secpercyl;
	for (i = 0; i < 10 && i < lp->d_nsectors; i += 2) {
		if (wd_rwsector(unit, size - lp->d_nsectors + i,
		    secbuf, B_READ) != 0)
			continue;
		db = (struct dkbad *)secbuf;
		if (wd_badtableok(db, lp)) {
			wdbad[unit] = *db;
			wdbadok[unit] = 1;
			return;
		}
	}
}

/*
 * wd_badtest -- the boot self-test for the bad-sector machinery.
 *
 *	A synthetic label (the shape of the emulated RD54) and a synthetic
 *	table, so the arithmetic and the lookup are checked without
 *	writing anything to the boot disk.  Returns 1 if all is right.
 *	Called from main()'s self-test; the real disk path is exercised by
 *	dkbadtest on a scratch region of the medium.
 */
int
wd_badtest()
{
	extern int isbad();
	struct disklabel lp;
	struct dkbad db;
	register struct bt_bad *bt;
	register int i;

	/* a label with the RD54 shape: 1225 x 15 x 17 */
	for (i = 0; i < (int)sizeof(lp); i++)
		((char *)&lp)[i] = 0;
	for (i = 0; i < (int)sizeof(db); i++)
		((char *)&db)[i] = 0;
	lp.d_nsectors = 17;
	lp.d_ntracks = 15;
	lp.d_ncylinders = 1225;
	lp.d_secpercyl = 255;
	lp.d_secperunit = 312375;

	/* an all-zero sector is not a table: it has no terminator */
	if (wd_badtableok(&db, &lp) != 0)
		return (0);

	db.bt_csn = 1;
	db.bt_mbz = 0;
	db.bt_flag = 0;
	bt = db.bt_bad;
	for (i = 0; i < 126; i++) {
		bt[i].bt_cyl = 0xffff;
		bt[i].bt_trksec = 0xffff;
	}
	/* bad sector at cylinder 10, track 2, sector 5 = block 2589 */
	bt[0].bt_cyl = 10;
	bt[0].bt_trksec = (2 << 8) + 5;
	if (wd_badtableok(&db, &lp) != 1)
		return (0);
	if (isbad(&db, 10, 2, 5) != 0)
		return (0);
	if (isbad(&db, 10, 2, 6) != -1)
		return (0);
	if (wd_badaddr(&lp, &db, 10L * 255 + 2 * 17 + 5) !=
	    (long)1225 * 255 - 17 - 1 - 0)
		return (0);
	if (wd_badaddr(&lp, &db, 0L) != 0L)
		return (0);
	return (1);
}

/*
 * The raw (character) interface.
 *
 * newfs, fsck and bad144 all work on the raw device: they write sectors
 * directly rather than through the buffer cache, because they are creating
 * or repairing the file system that the cache would be caching.  So there has
 * to be a character device for the disk, and these are its read and write.
 *
 * 4.3BSD funnels these through physio(), which locks the user's pages and
 * drives strategy() one buffer at a time.  That needs a VM this kernel does
 * not have -- there are no pages to lock.  The substitute is the honest one:
 * stage each sector through a kernel buffer with uiomove(), which already
 * knows how to walk an iovec, and hand it to the same wd_read/wd_write the
 * buffer cache uses.  The user sees a raw device; the code path below it is
 * the tested one.
 *
 * Partial sectors are read-modify-write.  A raw write of 100 bytes has to
 * leave the other 412 alone, and getting that wrong is how a disklabel's
 * neighbours get destroyed.
 */
static char wdrawbuf[DEV_BSIZE];

int
wdread(dev, uio)
	dev_t dev;
	register struct uio *uio;
{

	return (wd_physio(dev, uio, B_READ));
}

int
wdwrite(dev, uio)
	dev_t dev;
	register struct uio *uio;
{

	return (wd_physio(dev, uio, B_WRITE));
}

wd_physio(dev, uio, rw)
	dev_t dev;
	register struct uio *uio;
	int rw;
{
	register int unit, part, n, off, error;
	register long blk;
	register char *buf = wdrawbuf;

	unit = wdunit(dev);
	part = wdpart(dev);
	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (ENXIO);
	if (!wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	if (wdlabelok[unit] && part >= wdlabel[unit].d_npartitions)
		return (ENXIO);
	/*
	 * Sector numbers are relative to the partition, as they are for the
	 * block device: the offset is added here so every caller addresses
	 * its partition from zero.
	 *
	 *	Each sector is moved by wd_rwsector(), which holds the channel
	 *	for that one command and gives it back.  The channel is NOT held
	 *	across the loop: uiomove() below can fault and sleep, and
	 *	sleeping with the controller locked would stop every cached
	 *	transfer in the system for as long as the fault took to fix.
	 */
	while (uio->uio_resid > 0) {
		blk = uio->uio_offset / DEV_BSIZE;
		off = (int)(uio->uio_offset % DEV_BSIZE);
		if (wdlabelok[unit])
			blk += wdlabel[unit].d_partitions[part].p_offset;
		n = DEV_BSIZE - off;
		if (n > uio->uio_resid)
			n = uio->uio_resid;
		/*
		 * A whole sector being written needs no read; anything less
		 * has to keep the bytes outside the transfer.
		 */
		if (rw == B_READ || n != DEV_BSIZE) {
			if (wd_rwsector(unit, blk, buf, B_READ) != 0)
				return (EIO);
		}
		/*
		 * uiomove()'s direction is the uio's, not the device's: a
		 * read from the device hands data to the user, which is
		 * UIO_READ, and a write takes it from the user, UIO_WRITE.
		 */
		error = uiomove(buf + off, n,
		    rw == B_READ ? UIO_READ : UIO_WRITE, uio);
		if (error)
			return (error);
		if (rw == B_WRITE &&
		    wd_rwsector(unit, blk, buf, B_WRITE) != 0)
			return (EIO);
	}
	return (0);
}

/*
 * devnameof -- the /dev name of a disk device, or 0 if it has none.
 *
 *	A device number is (major << 8) | minor, and wd's minor is
 *	(unit << 3) | partition, which is what the driver's drive-select
 *	reads.  The partition letter follows 4.3BSD's convention: a for 0.
 *
 *	The name is built into a static buffer rather than a caller's, and
 *	that is safe for the one caller there is -- the boot's device check
 *	uses the result before asking again.  A second caller must copy it.
 *
 *	Returns 0 for anything this cannot name, so the caller can skip
 *	rather than look up a made-up path and report a failure that is the
 *	question's fault.
 */
char *
devnameof(dev)
	dev_t dev;
{
	static char nb[16];
	register char *p;
	register int unit, part, maj;

	maj = (dev >> 8) & 0377;
	unit = (dev & 0377) >> 3;
	part = dev & 07;
	if (part > 7)
		return (0);
	switch (maj) {
	case 0:				/* wd */
		p = nb;
		*p++ = '/';
		*p++ = 'd';
		*p++ = 'e';
		*p++ = 'v';
		*p++ = '/';
		*p++ = 'w';
		*p++ = 'd';
		break;
	case 1:				/* fd */
		p = nb;
		*p++ = '/';
		*p++ = 'd';
		*p++ = 'e';
		*p++ = 'v';
		*p++ = '/';
		*p++ = 'f';
		*p++ = 'd';
		break;
	default:
		return (0);
	}
	*p++ = '0' + unit;
	*p++ = 'a' + part;
	*p = 0;
	return (nb);
}

/*
 * wd_ckcksum -- the label's checksum, as 4.3BSD's dkcksum computes it.
 *
 * An XOR over the label treated as shorts, up to the end of the partition
 * table.  libc has this as dkcksum() for userland; the kernel has no copy,
 * and reading a label whose checksum is wrong is how a disk becomes
 * unopenable, so the value has to be right rather than assumed.
 */
wd_ckcksum(lp)
	register struct disklabel *lp;
{
	register u_short *start, *end;
	register u_short sum = 0;

	start = (u_short *)lp;
	end = (u_short *)&lp->d_partitions[lp->d_npartitions];
	while (start < end)
		sum ^= *start++;
	return (sum);
}

/*
 * wd_geom -- the drive's geometry from ATA IDENTIFY, for DIOCGGEOM.
 *
 *	The IDENTIFY block is where a PC BIOS gets C/H/S: words 1, 3 and 6
 *	are the default cylinders, heads and sectors per track, and words
 *	54..56 the current translation when word 53 bit 0 says those are
 *	valid.  They describe the drive's logical shape, which is not the
 *	same as its LBA capacity: QEMU's 312,375-sector image reports 309
 *	cylinders x 16 heads x 63 sectors (311,472 sectors).  That is the
 *	point -- `disklabel -w ... pc-bios' builds the label a BIOS-era
 *	installer would, from the numbers the drive reports.
 *
 *	wdprobe() reads only the master (there is no unit argument to a
 *	probe), so this selects the unit named by the minor number and asks
 *	again: wd1 answers for itself.
 */
static int
wd_geom(unit, dg)
	int unit;
	register struct diskgeom *dg;
{
	register int i, st, w, r;
	static int word[256];
	register char *p;

	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (ENODEV);
	(void)wd_grab();
	outb(WD_DRV(unit), 0xe0 | ((unit & 1) << 4));
	inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit)); inb(WD_STAT(unit));
	(void)wd_ready(unit);
	outb(WD_SEC(unit), 0);
	outb(WD_REG(unit, 3), 0);
	outb(WD_REG(unit, 4), 0);
	outb(WD_REG(unit, 5), 0);
	outb(WD_CMD(unit), WD_IDENTIFY);
	st = inb(WD_STAT(unit)) & 0xff;
	if (st == 0 || st == 0xff) {
		r = ENXIO;
		goto done;
	}
	st = wd_wait(unit);
	if (st & WD_ERR) {
		r = EIO;
		goto done;
	}
	for (i = 0; i < 256; i++)
		word[i] = inw(WD_DATA(unit));
	r = 0;
done:
	(void)wd_drop();
	if (r != 0)
		return (r);

	dg->dg_secsize = 512;
	dg->dg_nsectors = word[6];
	dg->dg_ntracks = word[3];
	dg->dg_ncylinders = word[1];
	if ((word[53] & 1) && word[54] != 0 && word[55] != 0 &&
	    word[56] != 0) {
		dg->dg_ncylinders = word[54];
		dg->dg_ntracks = word[55];
		dg->dg_nsectors = word[56];
	}
	dg->dg_secperunit = (u_long)word[60] | ((u_long)word[61] << 16);

	p = dg->dg_model;
	for (i = 27; i < 47; i++) {
		w = word[i];
		*p++ = w >> 8;
		*p++ = w & 0xff;
	}
	*p = '\0';
	for (i = 40; i > 0 && (dg->dg_model[i - 1] == ' ' ||
	    dg->dg_model[i - 1] == '\0'); i--)
		dg->dg_model[i - 1] = '\0';
	return (0);
}

wdioctl(dev, cmd, data, flag)
	int dev, cmd;
	caddr_t data;
	int flag;
{
	register struct disklabel *lp;
	register int unit;

	unit = wdunit(dev);
	if (unit < 0 || unit >= NWD || !wd_present[unit])
		return (ENXIO);
	lp = &wdlabel[unit];
	if (!wdlabelread[unit]) {
		(void) wd_readlabel(unit);
		wdlabelread[unit] = 1;
	}
	switch (cmd) {

	case DIOCGGEOM:
		return (wd_geom(unit, (struct diskgeom *)data));

	case DIOCSBAD:
		/*
		 * bad144(8)'s "the table on the disk has changed" call.
		 * 4.3BSD's hp driver takes the same struct and validates the
		 * same two words; the file must be open for writing.  The
		 * table is in force at once, so the next I/O through this
		 * drive is mapped -- no reboot needed.
		 */
		{
			register struct dkbad *db = (struct dkbad *)data;

			if ((flag & FWRITE) == 0)
				return (EBADF);
			if (!wdlabelok[unit] || !wd_badtableok(db, lp))
				return (EINVAL);
			wdbad[unit] = *db;
			wdbadok[unit] = 1;
			return (0);
		}

	case DIOCGDINFO:
		/*
		 * No label means no answer, and EINVAL is the answer that
		 * makes newfs fall back to /etc/disktab -- which is how an
		 * unlabelled disk gets one.
		 */
		if (!wdlabelok[unit])
			return (EINVAL);
		*(struct disklabel *)data = *lp;
		return (0);

	case DIOCWLABEL:
		/*
		 * "Enable or disable writing the label sector."
		 *
		 * 4.3BSD's dk driver keeps this as a flag it consults before
		 * letting anything write sector 0, and disklabel(8) turns it
		 * on, writes the label, and turns it off again.  This driver
		 * has never refused a write to sector 0, so there is nothing
		 * yet for the flag to guard; it is recorded here so that the
		 * check has somewhere to live when there is.
		 *
		 * The reason to answer at all is the installation transcript:
		 * unhandled, this fell through to EINVAL and disklabel -w
		 * printed
		 *
		 *	ioctl DIOCWLABEL: Invalid argument
		 *
		 * as the first line of installing a system -- an error about
		 * a safety check that does not exist here, in front of a
		 * user, with nothing wrong.
		 */
		wdwlabel[unit] = *(int *)data;
		return (0);

	case DIOCGPART:
		((struct partinfo *)data)->disklab = lp;
		((struct partinfo *)data)->part =
		    &lp->d_partitions[wdpart(dev)];
		return (0);

	case DIOCSDINFO:
	case DIOCWDINFO:
		/*
		 * Write the label: sector 0, whole.  This is what newfs does
		 * after working out a geometry, and what bad144 edits later.
		 *
		 * The checksum is computed here rather than trusted from the
		 * caller, because a wrong one makes the disk unopenable --
		 * 4.3BSD's dkcksum() over the label with d_checksum zeroed.
		 */
		/*
		 * Read the sector, put the label where the format says it
		 * goes, and write the whole sector back.
		 *
		 *	The label belongs at LABELOFFSET inside sector
		 *	LABELSECTOR, after the 64-byte boot block, and the
		 *	write used to put the struct at byte 0 -- over the boot
		 *	block, and somewhere no other tool would look.  Reading
		 *	first is not politeness: bytes 0..63 are the primary
		 *	bootstrap and must survive a relabel.
		 */
		*lp = *(struct disklabel *)data;
		lp->d_checksum = 0;
		lp->d_checksum = wd_ckcksum(lp);
		{
			static char secbuf[DEV_BSIZE];
			register int i, r;

			for (i = 0; i < DEV_BSIZE; i++)
				secbuf[i] = 0;
			/*
			 *	Read, patch and write hold the channel without a
			 *	gap: the sector's boot block and the rest of its
			 *	contents are carried through from what was read,
			 *	and a cached transfer slipping in between would
			 *	let it write over the patched copy.
			 */
			/*
			 * A relabel can change the geometry, and with it
			 * where the bad-sector table lives; the label
			 * sector itself is read and written without the old
			 * table in the way.
			 */
			wdbadok[unit] = 0;
			(void)wd_grab();
			(void) wd_read(unit, (long)LABELSECTOR, secbuf);
			bcopy((caddr_t)lp, secbuf + LABELOFFSET,
			    sizeof (struct disklabel));
			r = wd_write(unit, (long)LABELSECTOR, secbuf);
			(void)wd_drop();
			if (r != 0)
				return (EIO);
		}
		wdlabelok[unit] = 1;
		wd_readbad(unit);
		return (0);
	}
	return (EINVAL);
}
