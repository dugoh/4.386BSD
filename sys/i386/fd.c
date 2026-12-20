/*
 * fd.c -- the 8272 floppy controller, interrupt driven, on DMA channel 2.
 *
 * WHY THIS WAS REWRITTEN.  It used to be a probe and three stubs, and
 * fdstrategy() was the smallest:
 *
 *	fdstrategy(bp)
 *		struct buf *bp;
 *	{
 *		bp = bp;
 *		return (5);			/ * EIO: not yet * /
 *	}
 *
 * EIO without completing the buffer -- no B_ERROR, no biodone -- so
 * bread() slept on a buffer nothing would ever wake.  A machine booted
 * from a floppy changed its root to fd0a, read the first block and
 * stopped.  The medium was fine; there was no driver under it.
 *
 * WHAT THE REFERENCE DOES.  386BSD's fd.c, and the rewritten one in its
 * patchkit (patch00153, Julian Elischer), are both interrupt driven on
 * IRQ 6 with DMA on channel 2 -- their config lines read
 *
 *	controller fd0 at isa? port "IO_FD1" bio irq 6 drq 2 vector fdintr
 *
 * 386BSD's standalone boot loader uses the same DMA channel and polls the
 * interrupt CONTROLLER for completion, because a standalone loader has no
 * interrupt framework -- but it still uses DMA, because there is no other
 * path for the data.  So "poll instead of interrupt" is not the cheaper
 * option here: the 8272 has no register the CPU can read a sector out of.
 * What could be chosen is polling the PIC rather than taking an interrupt,
 * and on a machine that has interrupts that buys nothing.
 *
 * The machine was always described: conf/KX386 already says
 *
 *	disk	fd0	at isa? port 0x3f0 irq 6 drq 2 flags 1
 *
 * so only the body was missing.
 *
 * THE CHANNEL IS A CONSTANT, and deliberately.  The devspec carries
 * dv_drq, but the probe interface passes (port, irq, flags) and nothing
 * else; changing every driver's probe signature to carry a number that is
 * a property of the motherboard is worse than naming it once here.  On an
 * ISA machine the floppy is channel 2 and there is no other answer.
 *
 * WHAT IS HERE.  Specify, recalibrate, seek, read and write with
 * multi-track, sense interrupt status, the result phase, retries, and the
 * 64K-safe bounce buffer the DMA controller requires.  Formatting and
 * density detection are not here; this medium is 1.44MB by construction.
 */
#include "param.h"
#include "systm.h"
#include "conf.h"
#include "autoconf.h"
#include "buf.h"
/*
 * ioctl.h BEFORE disklabel.h: DIOCGDINFO and friends are _IOR/_IOW
 * expressions, and ioctl.h is where those macros live.  Without it the case
 * labels in fdioctl() stay as bare undefined identifiers and ccom reports
 * "syntax error" at the first of them.
 */
#include "ioctl.h"
#include "disklabel.h"
#include "uio.h"
#include "errno.h"
#include "i386.h"		/* outb(), inb() */

/*
 * The controller's registers, at the base port from the machine
 * description -- 0x3f0 on every PC.
 */
#define	FD_DOR		2	/* + base: digital output register */
#define	FD_MSR		4	/* + base: main status register */
#define	FD_FIFO		5	/* + base: data register */
#define	FD_DIR		7	/* + base: read DIR, write CCR */

/*
 * DOR.  Bits 0-1 select the drive, bit 2 is nRESET (1 = running), bit 3
 * enables DMA, bits 4-7 are the motor lines.
 *
 * A driver that forgets bit 3 has a controller that takes its command
 * bytes and then waits for a DMA channel nobody enabled: the transfer
 * never starts and the only symptom is a timeout.
 */
#define	FDO_NRESET	0x04
#define	FDO_DMAEN	0x08
#define	FDO_MOTOR	0xf0

/*
 * MSR.  RQM: ready for a byte, in the direction DIO names.  DIO = 0 means
 * the controller wants a command or parameter byte; DIO = 1 means the
 * result phase and the CPU reads.
 */
#define	FD_RQM		0x80
#define	FD_DIO		0x40

/*
 * Commands.  The opcode is bits 4-0, so READ DATA is 0x06 and WRITE DATA
 * is 0x05; MFM is 0x40, multi-track 0x80, SK 0x20.
 *
 *	NO MULTI-TRACK, and the first version of this was simply wrong about
 *	the encoding rather than choosing not to use it: it wrote 0x56 for
 *	"read, MFM, multi-track", which puts a 1 in bit 4 and corrupts the
 *	opcode to 0x16.  QEMU rejected it outright --
 *
 *	    FLOPPY ERROR: fdctrl_unimplemented: unimplemented command 0x56
 *
 *	-- and it was right to.  The multi-track bit is 0x80 (386BSD's own
 *	boot loader sends 0xE6 for read and 0xC5 for write, which is how the
 *	encoding was confirmed), and having found that, MT is dropped anyway:
 *	QEMU 0.11 masks the command byte with 0x1f, so MT would be silently
 *	ignored and a command that believed it crossed the head boundary
 *	would come back with the status of one that did not.  A chunk per
 *	track is the same work with none of that assumption.
 *
 *	SK -- skip deleted -- stays clear: a deleted address mark means the
 *	sector is not the one the finder is looking for, and skipping it
 *	silently is how a read returns somebody else's data.
 */
#define	FD_READ		0x46		/* 0x40 MFM | 0x06 read data */
#define	FD_WRITE	0x45		/* 0x40 MFM | 0x05 write data */
#define	FD_SPECIFY	0x03
#define	FD_RECAL	0x07
#define	FD_SENSEI	0x08
#define	FD_SEEK		0x0f
#define	FD_FORMAT	0x4d		/* 0x40 MFM | 0x0d format track */

/*
 * Result bytes.  ST0's top two bits are the interrupt code: 00 normal,
 * 01 abnormal (ST1 says why), 10 invalid command, 11 ready changed.  Only
 * abnormal is an error; "ready changed" reports clean status and is not.
 */
#define	FD_ST0_IC	0xc0
#define	FD_ST0_NR	0x00
#define	FD_ST0_ICM	0x80

#define	FD_RETRIES	4

/*
 * The medium: 3.5in, 1.44MB, 512-byte sectors.
 *
 *	A geometry table would be the general answer and the ports that have
 *	one read the CMOS type byte to pick from it.  This one does not: the
 *	boot medium is 1.44MB by construction, and a driver that pretended to
 *	handle eight types would have seven paths nothing had ever run.  The
 *	disklabel on the medium names the real geometry and fdpsize() reports
 *	from it.
 */
#define	FD_NSECT	18
#define	FD_NHEAD	2
#define	FD_NCYL		80
#define	FD_NBLK		(FD_NSECT * FD_NHEAD * FD_NCYL)	/* 2880 */
#define	FD_SECSIZE	512

int	fd_present;
int	fd_ndrive;
static	int	fd_base = 0x3f0;
static	int	fd_cyl[2];		/* the cylinder each drive is on */
static	int	fd_selected = -1;

/*
 * The queue and the operation in flight.  One buffer at a time: there is
 * one controller, which is the same reason wd has one channel.
 */
static	struct	buf fd_head;
static	struct	buf *fd_cur;
static	int	fd_retry;
static	int	fd_left;		/* bytes still to move for fd_cur */
static	int	fd_done;		/* bytes already moved for fd_cur */
static	int	fd_blk;			/* the block fd_done corresponds to */
static	int	fd_xfer_n;		/* bytes in the command in flight */
static	int	fd_bounced;		/* this chunk goes through fdbounce */
static	int	fd_state;

/*
 * FDFORMAT state.  One track is formatted per ioctl: the seek is the same
 * SEEK command a read uses, and the format itself moves 4 bytes per
 * sector through the DMA channel (the ID field descriptors).
 */
static	int	fd_fmt_unit;
static	int	fd_fmt_cyl;
static	int	fd_fmt_head;
static	int	fd_fmt_nsect;
static	int	fd_fmt_gap;
static	int	fd_fmt_fill;
static	int	fd_fmt_done;
static	int	fd_fmt_err;

/*
 * States.  A seek and a data transfer both complete by interrupt and are
 * answered by different result phases -- two bytes for SENSE INTERRUPT
 * STATUS, seven for a read or write -- so the handler has to know which it
 * is waiting for.  Reading the wrong number leaves the controller
 * mid-result-phase and every later command is rejected, which is why this
 * is a state and not a flag.
 */
#define	FD_IDLE		0
#define	FD_SEEKING	1
#define	FD_XFER		2
#define	FD_FMTSEEK	3
#define	FD_FMTXFER	4

/*
 * The DMA bounce buffer.
 *
 *	The 8237 cannot cross a 64K boundary, and nothing about the buffer
 *	cache's arena guarantees it will not.  Bouncing is therefore the rule
 *	and not the exception for writes and for reads whose target does not
 *	fit -- and the bounce buffer itself has to satisfy the same rule, so
 *	it is aligned to its own size at first use.  An 8192-aligned 8192-byte
 *	window ends exactly on a 64K boundary at worst, never past it.
 *
 *	No __attribute__: this is a K&R pcc build.  The alignment is done with
 *	arithmetic, once, in fd_setup().
 */
#define	FD_BNC	8192
static	char	fdbounce_raw[FD_BNC + 8192];
static	char	*fdbounce;

/*
 * forwards
 */
static	int	fd_wait(), fd_send(), fd_recv();
static	int	fd_fmt_start(), fd_fmt_go(), fd_fmt_finish();
extern	bflush(), binval();
int	fdstart();
int	fdioctl();
int	fdintr();
int	fd_error();
extern	bcopy();		/* bcopy(src, dst, len) */
extern	brelse();
extern	splbio(), splx();

/*
 * fd_align -- point fdbounce at the first 8192-aligned address in its
 * storage, once.
 */
static
fd_align()
{
	if (fdbounce != 0)
		return;
	fdbounce = (char *)(((unsigned)fdbounce_raw + 8191) & ~(unsigned)8191);
}

/*
 * fd_wait -- spin, bounded, for the controller to be ready in direction
 * `dio'.
 *
 *	Every wait in this file is bounded.  A dead controller must produce
 *	an error, not a machine that stops with no output -- which is what a
 *	bare `while (!(inb(msr) & RQM));' gives, and what the old stub's
 *	silence was hiding.
 *
 *	The count is a loop count and not a clock, for the reason cons.c
 *	gives about its own: the 8254 under an emulator is not a wall clock,
 *	so a delay derived from it would be a lie.
 */
static
fd_wait(dio, limit)
	int dio, limit;
{
	register int i, msr;

	for (i = 0; i < limit; i++) {
		msr = inb(fd_base + FD_MSR) & 0xff;
		if ((msr & FD_RQM) && ((msr & FD_DIO) == dio))
			return (0);
	}
	return (-1);
}

/*
 * fd_send -- one byte of a command or parameter phase.
 */
static
fd_send(c)
	int c;
{
	if (fd_wait(0, 100000) < 0)
		return (-1);
	outb(fd_base + FD_FIFO, c & 0xff);
	return (0);
}

/*
 * fd_recv -- one byte of a result phase.
 */
static
fd_recv()
{
	if (fd_wait(FD_DIO, 100000) < 0)
		return (-1);
	return (inb(fd_base + FD_FIFO) & 0xff);
}

/*
 * fd_select -- put `unit' on the bus, motor running, DMA enabled, and set
 * the data rate.
 *
 *	The CCR at base+7 is the data rate: 0 is 500 kbit/s, which is what a
 *	1.44MB medium runs at.  A controller left at the BIOS's 250 kbit/s
 *	reads nothing but CRC errors from a high-density disk, and the error
 *	looks like a bad medium.
 *
 *	A real drive needs time to spin up after the motor line goes high.
 *	The delay is the honest minimum and is not a claim that it is enough
 *	on the hardware of the day; what it buys is that the first command is
 *	not issued into a motor that has not started.
 */
static
fd_select(unit)
	int unit;
{
	register int i;

	if (fd_selected == unit)
		return (0);
	outb(fd_base + FD_DOR,
	    FDO_NRESET | FDO_DMAEN | (FDO_MOTOR & (0x10 << unit)) | unit);
	fd_selected = unit;
	outb(fd_base + FD_DIR, 0x00);		/* 500 kbit/s */
	for (i = 0; i < 200000; i++)
		;
	return (0);
}

/*
 * fd_specify -- the controller's timing parameters.
 *
 *	STEPRATE is the head step time; HUT/SRT are unload and settle.  The
 *	values are the conventional ones for a 3.5in drive at 1MHz.  They
 *	must be sent before the first seek, or the controller uses whatever
 *	the BIOS left -- which on a machine that booted from this very drive
 *	may be right by luck.
 *
 *	The second byte is 0x02: bit 1 set disables the FIFO, bit 0 clear
 *	selects DMA mode.  DMA is bit 0 being ZERO, which is the opposite of
 *	the way it reads.
 */
static
fd_specify()
{
	if (fd_send(FD_SPECIFY) < 0)
		return (-1);
	if (fd_send(0xdf) < 0)			/* SRT 3ms, HUT 240ms, HLT 16ms */
		return (-1);
	if (fd_send(0x02) < 0)			/* DMA mode, FIFO off */
		return (-1);
	return (0);
}

/*
 * fdprobe -- is there a controller, and how many drives?
 *
 *	The probe from every driver of this era: the main status register
 *	reads 0xff on a machine with no controller, because nothing drives the
 *	bus.  Then a reset, and the CMOS equipment byte, which is where an ISA
 *	machine records how many floppies the BIOS found -- two bits, and the
 *	encoding is 0 for one drive and 3 for four.
 */
fdprobe(port, irq, flags)
	int port;
	int irq;
	int flags;
{
	extern int intr_establish();
	register int msr, n;

	flags = flags;
	if (port)
		fd_base = port;
	msr = inb(fd_base + FD_MSR) & 0xff;
	if (msr == 0xff)
		return (PROBE_ABSENT);

	/*
	 *	Reset the controller: nRESET low, pause, then high with DMA
	 *	enabled.  The pause is what lets the 8272 finish its own
	 *	power-on reset before it is asked anything.
	 */
	outb(fd_base + FD_DOR, 0x00);
	{
		register int i;

		for (i = 0; i < 100000; i++)
			;
	}
	outb(fd_base + FD_DOR, FDO_NRESET | FDO_DMAEN);
	(void) fd_wait(0, 100000);

	n = (inb(0x410) >> 6) & 3;	/* equipment byte: floppy count */
	if (n == 0)
		n = 1;
	if (n > 2)
		n = 2;
	fd_ndrive = n;
	fd_present = 1;
	fd_cyl[0] = -1;
	fd_cyl[1] = -1;
	printf(" %d drive%s", n, n == 1 ? "" : "s");

	/*
	 *	The interrupt line, then the controller's own setup.
	 *
	 *	Establishing it here rather than in a later pass is what wd
	 *	does and what autoconf supports: the probe is the only hook
	 *	the port gives a driver, and a line named in the machine
	 *	description with no handler fires into trapdefault.
	 *
	 *	fd_setup() does not wait on that interrupt.  It recalibrates
	 *	with a delay and reads the result phase directly -- a setup
	 *	routine that slept for an interrupt would be at the mercy of
	 *	whatever spl the probe happens to run at.
	 */
	/*
	 *	Setup FIRST, handler second.  fd_setup() polls, and installing
	 *	the handler before it runs would let the recalibrate's own
	 *	interrupt be taken mid-setup and its result phase consumed by
	 *	fdintr -- which then finds no current buffer and drops it,
	 *	leaving fd_setup waiting for a status it has already lost.
	 */
	(void) fd_setup(irq);
	(void) intr_establish(irq, fdintr, "fd", INTR_BIO);
	return (PROBE_OK);
}

/*
 * fd_setup -- after the interrupt line is established.
 *
 *	Separate from the probe because the probe runs before interrupts are
 *	unmasked, and the recalibrate below completes by interrupt.  autoconf
 *	calls this once the line is usable, the same split wd uses.
 */
int
fd_setup(irq)
	int irq;
{
	register int i, unit;

	irq = irq;
	if (!fd_present)
		return (-1);
	fd_align();
	if (fd_specify() < 0)
		return (-1);

	/*
	 *	Recalibrate every drive.  Each produces an interrupt, so each
	 *	leaves one pending; a driver that does not clear them all has
	 *	its first read answered by a stale "seek complete" carrying a
	 *	status that says nothing about the read.
	 *
	 *	They are read here rather than in fdintr() because the state
	 *	machine is not running yet: fdintr would have no current buffer
	 *	to complete and nothing to do with them.
	 */
	for (unit = 0; unit < fd_ndrive; unit++) {
		fd_selected = -1;
		fd_select(unit);
		if (fd_send(FD_RECAL) < 0 || fd_send(unit) < 0)
			continue;
		for (i = 0; i < 2000000; i++)
			;
		if (fd_send(FD_SENSEI) < 0)
			continue;
		(void) fd_recv();		/* ST0 */
		fd_cyl[unit] = fd_recv();	/* the cylinder it settled on */
		if (fd_cyl[unit] < 0)
			fd_cyl[unit] = 0;
	}
	return (0);
}

static	int	fd_labelread;
static	int	fd_labelvalid;
static	struct	disklabel fd_label;
static	dev_t	fd_lbldev;

/*
 * fd_advance -- account for `n' bytes moved and move the block pointer on.
 */
static
fd_advance(bp, n)
	struct buf *bp;
	int n;
{
	/*
	 *	THE CURSOR IS OURS, NOT THE BUFFER'S.
	 *
	 *	bp->b_blkno is the buffer's IDENTITY in the buffer cache --
	 *	getblk hashes on it, binshash files it under it, and bwrite
	 *	computes the disk address from it.  This routine used to do
	 *	`bp->b_blkno += n / FD_SECSIZE', which advanced the cache's
	 *	idea of where the buffer lives after every chunk:
	 *
	 *	  - a 1024-byte read of block 2878 finished with b_blkno
	 *	    2880, so the dirty directory buffer was later written to
	 *	    the wrong block -- one past the end of a 1440KB medium;
	 *	  - worse, a buffer filed in the hash bucket for 2878 but
	 *	    claiming 2880 is a buffer the cache can never find again,
	 *	    so the next getblk() of either block allocates a fresh
	 *	    one and the dirty contents are lost.
	 *
	 *	That second effect is what "the inode bitmap write never
	 *	reached the driver" looked like from above.
	 *
	 *	Progress lives in fd_done, which is this driver's alone.  wd
	 *	never touches b_blkno either.
	 */
	fd_blk += n / FD_SECSIZE;
	fd_done += n;
	fd_left -= n;
}

/*
 * fd_xfer -- start the DMA and issue the read or write for this chunk.
 *
 *	Returns 0, or -1 after marking the buffer failed.  The buffer is
 *	failed here rather than in every caller so the error path exists
 *	once.
 */
static
fd_xfer(bp, unit, cyl, head, sec, n)
	struct buf *bp;
	int unit, cyl, head, sec, n;
{
	register char *addr;
	register int i, mis;

	/*
	 *	Where this chunk's data goes: the caller's buffer plus what
	 *	has already moved.  Writes always bounce, because the DMA
	 *	must read the data from a span it can address; reads bounce
	 *	only when the target does not fit.
	 */
	addr = bp->b_un.b_addr + fd_done;
	fd_bounced = 0;
	if ((bp->b_flags & B_READ) == 0) {
		bcopy(addr, fdbounce, n);
		fd_bounced = 1;
		addr = fdbounce;
	} else if (!dma_fits((unsigned)addr, n)) {
		fd_bounced = 1;
		addr = fdbounce;
	}

	if (dmastart((unsigned)addr, n,
	    (bp->b_flags & B_READ) != 0) != 0) {
		bp->b_flags |= B_ERROR;
		fd_left = 0;
		return (-1);
	}

	/*
	 *	The command and its eight parameters.  The size code 2 is
	 *	512 bytes; EOT is the last sector of this command; GPL 0x1b is
	 *	the gap for a 3.5in MFM medium; DTL is only used when the size
	 *	code is 0 and 0xff is the conventional filler.
	 */
	mis = 0;
	mis |= fd_send((bp->b_flags & B_READ) ? FD_READ : FD_WRITE);
	mis |= fd_send(unit | (head << 2));
	mis |= fd_send(cyl);
	mis |= fd_send(head);
	mis |= fd_send(sec);
	mis |= fd_send(2);
	mis |= fd_send(sec + (n / FD_SECSIZE) - 1);
	mis |= fd_send(0x1b);
	mis |= fd_send(0xff);
	if (mis != 0) {
		dmadone();
		bp->b_flags |= B_ERROR;
		fd_left = 0;
		return (-1);
	}
	fd_xfer_n = n;
	return (0);
}

/*
 * fdstart -- put a track's worth of work on the controller.
 *
 *	The split between seek and transfer is the controller's: a read
 *	command names a cylinder and head, and the controller does not seek
 *	for you.  So an operation on a different cylinder is a seek first,
 *	and its completion interrupt is a different result phase.
 *
 *	Loops until either the controller is busy or there is nothing left to
 *	do.  It is called from fdstrategy(), from the interrupt handler and
 *	from the error path, so it must be safe to re-enter after any of them
 *	has changed fd_cur or fd_state.
 */
fdstart()
{
	register struct buf *bp;
	register int unit, blk, cyl, head, sec, n;

	for (;;) {
		if (fd_cur == NULL) {
			bp = fd_head.b_actf;
			if (bp == NULL) {
				fd_state = FD_IDLE;
				return (0);
			}
			fd_head.b_actf = bp->av_forw;
			if (fd_head.b_actf == NULL)
				fd_head.b_actl = NULL;
			fd_cur = bp;
			fd_left = bp->b_bcount;
			fd_done = 0;
			fd_blk = bp->b_blkno;
			fd_retry = 0;
			fd_state = FD_XFER;
		}
		bp = fd_cur;

		/*
		 *	The device number, decomposed the way wd does it:
		 *	unit in the high bits, partition in the low three.
		 */
		unit = (bp->b_dev >> 3) & 0x1f;
		if (unit >= fd_ndrive)
			unit = 0;
		fd_select(unit);

		if (fd_left <= 0) {
			/*
			 *	Complete.  B_ERROR was set by whatever gave
			 *	up; b_error names the reason.
			 */
			if (bp->b_flags & B_ERROR)
				bp->b_error = EIO;
			bp->b_resid = 0;
			/*
			 *	NO B_DONE HERE.  biodone() sets it, and sets it
			 *	with a panic when it is already set --
			 *
			 *	    panic: dup biodone
			 *
			 *	which is what the first boot with a working
			 *	read command produced.  B_DONE means "this
			 *	buffer has been completed", and completion is
			 *	biodone()'s word to use, not the driver's.
			 */
			fd_cur = NULL;
			fd_state = FD_IDLE;
			biodone(bp);
			continue;
		}

		blk = fd_blk;
		cyl = blk / (FD_NSECT * FD_NHEAD);
		head = (blk / FD_NSECT) % FD_NHEAD;
		sec = blk % FD_NSECT + 1;

		if (cyl >= FD_NCYL) {
			bp->b_flags |= B_ERROR;
			fd_left = 0;
			continue;
		}

		if (fd_cyl[unit] != cyl) {
			if (fd_send(FD_SEEK) < 0 ||
			    fd_send(unit | (head << 2)) < 0 ||
			    fd_send(cyl) < 0) {
				bp->b_flags |= B_ERROR;
				fd_left = 0;
				continue;
			}
			fd_state = FD_SEEKING;
			return (0);
		}

		/*
		 *	How much in one command: to the end of the TRACK, since
		 *	multi-track is not used.  The next call recomputes head
		 *	from the advanced block number and issues the next track,
		 *	and because the cylinder has not changed there is no seek
		 *	between them.
		 *
		 *	The DMA count must be exactly that many sectors -- the
		 *	controller stops at the count or at EOT, whichever comes
		 *	first, so a count that does not match leaves the transfer
		 *	short or overruns the buffer.
		 */
		n = FD_NSECT - (sec - 1);
		if (n * FD_SECSIZE > fd_left)
			n = (fd_left + FD_SECSIZE - 1) / FD_SECSIZE;
		if (fd_xfer(bp, unit, cyl, head, sec, n * FD_SECSIZE) < 0)
			continue;
		fd_state = FD_XFER;
		return (0);
	}
}

/*
 * fd_error -- retry the current operation, or fail it.
 *
 *	A retry recalibrates and re-seeks before trying the same block
 *	again, which is what every driver of this era does and what actually
 *	recovers a drive that has lost its position.  After FD_RETRIES the
 *	buffer is failed with B_ERROR and biodone called, so the caller wakes
 *	up with EIO instead of sleeping for ever -- the whole point of
 *	replacing the stub.
 */
fd_error()
{
	register struct buf *bp;
	register int unit;

	if (fd_cur == NULL)
		return;
	bp = fd_cur;
	if (++fd_retry > FD_RETRIES) {
		dmadone();
		bp->b_flags |= B_ERROR;
		bp->b_error = EIO;
		fd_left = 0;
		fd_state = FD_IDLE;
		fd_cur = NULL;
		printf("\nfd: giving up on block %d after %d tries\n",
		    fd_blk, fd_retry - 1);
		biodone(bp);
		(void) fdstart();
		return;
	}
	dmadone();
	unit = (bp->b_dev >> 3) & 0x1f;
	if (unit >= fd_ndrive)
		unit = 0;
	fd_cyl[unit] = -1;		/* force a seek before the retry */
	fd_state = FD_XFER;
	(void) fdstart();
}

/*
 * fdintr -- IRQ 6.
 *
 *	Two result phases to answer and the state says which: two bytes for
 *	SENSE INTERRUPT STATUS, seven for a read or write.  Reading the wrong
 *	number leaves the controller mid-result-phase and every later command
 *	is rejected, so the count comes from the state and is never guessed.
 */
fdintr(irq)
	int irq;
{
	register struct buf *bp;
	register int st0, st1, st2, c, h, r, n;

	irq = irq;

	if (fd_state == FD_FMTSEEK) {
		if (fd_send(FD_SENSEI) != 0) {
			fd_fmt_finish(EIO);
			return;
		}
		st0 = fd_recv();
		c = fd_recv();
		if (st0 < 0 || c < 0 || (st0 & FD_ST0_IC) == FD_ST0_ICM) {
			fd_fmt_finish(EIO);
			return;
		}
		fd_cyl[fd_fmt_unit] = c;
		(void) fd_fmt_go();
		return;
	}
	if (fd_state == FD_FMTXFER) {
		st0 = fd_recv();
		st1 = fd_recv();
		st2 = fd_recv();
		c = fd_recv();
		h = fd_recv();
		r = fd_recv();
		n = fd_recv();
		dmadone();
		if (st0 < 0 || st1 < 0 || st2 < 0 || c < 0 || h < 0 ||
		    r < 0 || n < 0 || (st0 & FD_ST0_IC) != FD_ST0_NR)
			fd_fmt_finish(EIO);
		else
			fd_fmt_finish(0);
		return;
	}

	if (fd_cur == NULL ||
	    (fd_state != FD_SEEKING && fd_state != FD_XFER)) {
		/*
		 *	Left over from the recalibrate, or otherwise before
		 *	the state machine started.  Read and drop it: a result
		 *	phase left pending wedges the next command.
		 */
		if (fd_send(FD_SENSEI) == 0) {
			(void) fd_recv();
			(void) fd_recv();
		}
		return;
	}
	bp = fd_cur;

	if (fd_state == FD_SEEKING) {
		if (fd_send(FD_SENSEI) != 0) {
			fd_error();
			return;
		}
		st0 = fd_recv();
		c = fd_recv();
		if (c < 0) {
			fd_error();
			return;
		}
		if ((st0 & FD_ST0_IC) == FD_ST0_ICM) {
			/*
			 *	Invalid command: the controller did not take
			 *	the seek.  A retry will re-issue it.
			 */
			fd_error();
			return;
		}
		{
			register int u;

			u = (bp->b_dev >> 3) & 0x1f;
			if (u >= fd_ndrive)
				u = 0;
			fd_cyl[u] = c;
		}
		fd_state = FD_XFER;
		(void) fdstart();
		return;
	}

	/*
	 *	The data transfer's result phase: seven bytes.
	 */
	st0 = fd_recv();
	st1 = fd_recv();
	st2 = fd_recv();
	c = fd_recv();
	h = fd_recv();
	r = fd_recv();
	n = fd_recv();
	if (st0 < 0 || st1 < 0 || st2 < 0 || c < 0 || h < 0 || r < 0 ||
	    n < 0) {
		fd_error();
		return;
	}

	dmadone();
	/*
	 *	The interrupt code is the truth about whether the command
	 *	ran.  ST1/ST2 carry the detail and are only worth reporting
	 *	when it says abnormal.
	 */
	if ((st0 & FD_ST0_IC) != FD_ST0_NR) {
		printf("\nfd: error ST0 %x ST1 %x ST2 %x C %d H %d R %d\n",
		    st0, st1, st2, c, h, r);
		fd_error();
		return;
	}

	if (fd_bounced && (bp->b_flags & B_READ))
		bcopy(fdbounce, bp->b_un.b_addr + fd_done, fd_xfer_n);
	fd_advance(bp, fd_xfer_n);
	fd_retry = 0;
	(void) fdstart();
}

/*
 * fdopen / fdclose -- nothing to do, but the entries must exist: a NULL
 * d_open is ENXIO from open(2) and then there is no descriptor to read.
 */
fdopen(dev, flag)
	int dev, flag;
{
	dev = dev;
	flag = flag;
	if (!fd_present)
		return (ENXIO);
	return (0);
}

fdclose(dev, flag)
	int dev, flag;
{
	dev = dev;
	flag = flag;
	return (0);
}

/*
 * fdstrategy -- queue a buffer and start the controller if it is idle.
 */
fdstrategy(bp)
	register struct buf *bp;
{
	register int s;

	s = splbio();
	bp->av_forw = NULL;
	if (fd_head.b_actf == NULL)
		fd_head.b_actf = bp;
	else
		fd_head.b_actl->av_forw = bp;
	fd_head.b_actl = bp;
	if (fd_state == FD_IDLE)
		(void) fdstart();
	splx(s);
	return (0);
}

/*
 * fd_rwsector -- one sector through the driver's own queue.
 *
 *	The raw interface (fdread/fdwrite) is built the way wd_physio() is:
 *	a sector at a time through a buffer of the buffer cache, the same
 *	fdstrategy() the cached path uses beneath it.  Not a hand-rolled
 *	polled transfer: the controller's DMA and interrupt path is the one
 *	that is exercised by every file-system operation and tested on
 *	boot, and a second copy of it in the raw path would be a second
 *	implementation to drift.
 */
static
fd_rwsector(unit, blk, buf, rw)
	int unit;
	long blk;
	char *buf;
	int rw;
{
	register struct buf *bp;
	register int err;
	dev_t dev;

	if (!fd_present || unit < 0 || unit >= fd_ndrive)
		return (EIO);
	dev = makedev(1, (unit << 3));
	bp = geteblk(FD_SECSIZE);
	if (bp == 0)
		return (ENOMEM);
	bp->b_dev = dev;
	bp->b_blkno = (daddr_t)blk;
	bp->b_bcount = FD_SECSIZE;
	bp->b_error = 0;
	if (rw == B_WRITE)
		bcopy(buf, bp->b_un.b_addr, FD_SECSIZE);
	bp->b_flags = B_BUSY | (rw == B_READ ? B_READ : 0);
	(*bdevsw[major(dev)].d_strategy)(bp);
	biowait(bp);
	err = 0;
	if (bp->b_flags & B_ERROR) {
		err = bp->b_error ? bp->b_error : EIO;
		bp->b_flags &= ~B_ERROR;
	} else if (rw == B_READ)
		bcopy(bp->b_un.b_addr, buf, FD_SECSIZE);
	brelse(bp);
	return (err);
}

/*
 * fd_getlabel -- read the label off sector 0, once.
 *
 *	The flag is set BEFORE the read: bread() calls fdstrategy(), and if
 *	anything under it asks for the label again the answer must not be "go
 *	read the label", which would recurse into a strategy call that has not
 *	completed.
 *
 *	Returns 1 when there is a valid 4.3BSD label at LABELOFFSET.
 */
static
fd_getlabel()
{
	register struct buf *bp;

	if (fd_labelread)
		return (fd_labelvalid);
	fd_labelread = 1;
	bp = bread(fd_lbldev, 0L, FD_SECSIZE);
	if (bp != NULL) {
		if ((bp->b_flags & B_ERROR) == 0 && bp->b_un.b_addr != NULL) {
			register struct disklabel *dl;

			dl = (struct disklabel *)(bp->b_un.b_addr + LABELOFFSET);
			if (dl->d_magic == DISKMAGIC) {
				fd_label = *dl;
				fd_labelvalid = 1;
			}
		}
		brelse(bp);
	}
	return (fd_labelvalid);
}

/*
 * fdpsize -- the partition's size in sectors, from the medium's own label.
 *
 *	A 1.44MB medium has one file system filling it and its label says so
 *	(partition a, 2880 sectors).  With no label the whole medium is the
 *	answer, which is what the geometry constants describe.
 */
fdpsize(dev)
	int dev;
{
	register int part;

	part = dev & 0x07;
	if (fd_lbldev == 0)
		fd_lbldev = makedev(1, dev & 0377);
	if (fd_getlabel() && part < fd_label.d_npartitions &&
	    fd_label.d_partitions[part].p_size > 0)
		return ((int)fd_label.d_partitions[part].p_size);
	return (FD_NBLK);
}

/*
 * fd_fmt_finish -- end a format (successfully or not) and wake the ioctl.
 */
static
fd_fmt_finish(err)
	int err;
{
	fd_fmt_err = err;
	fd_fmt_done = 1;
	fd_state = FD_IDLE;
	wakeup((caddr_t)&fd_fmt_done);
	(void) fdstart();
}

/*
 * fd_fmt_go -- issue the FORMAT TRACK command on the current cylinder.
 *
 *	The 8272 takes 4 bytes of ID data per sector through DMA:
 *	cylinder, head, sector number, size code.  The data fields are
 *	filled with fd_fmt_fill by the controller.  The descriptor block
 *	lives in fdbounce, which is aligned and known to fit DMA.
 */
static
fd_fmt_go()
{
	register char *p;
	register int r, mis;

	p = fdbounce;
	for (r = 1; r <= fd_fmt_nsect; r++) {
		*p++ = fd_fmt_cyl;
		*p++ = fd_fmt_head;
		*p++ = r;
		*p++ = 2;			/* 512-byte sectors */
	}
	if (dmastart((unsigned)fdbounce, 4 * fd_fmt_nsect, 0) != 0) {
		fd_fmt_finish(EIO);
		return (-1);
	}
	mis = 0;
	mis |= fd_send(FD_FORMAT);
	mis |= fd_send(fd_fmt_unit | (fd_fmt_head << 2));
	mis |= fd_send(2);
	mis |= fd_send(fd_fmt_nsect);
	mis |= fd_send(fd_fmt_gap);
	mis |= fd_send(fd_fmt_fill);
	if (mis != 0) {
		dmadone();
		fd_fmt_finish(EIO);
		return (-1);
	}
	fd_state = FD_FMTXFER;
	return (0);
}

/*
 * fd_fmt_start -- seek if needed, then start formatting one track.
 */
static
fd_fmt_start(unit, cyl, head)
	int unit, cyl, head;
{
	fd_fmt_unit = unit;
	fd_fmt_cyl = cyl;
	fd_fmt_head = head;
	fd_select(unit);
	if (fd_cyl[unit] != cyl) {
		if (fd_send(FD_SEEK) < 0 ||
		    fd_send(unit | (head << 2)) < 0 ||
		    fd_send(cyl) < 0) {
			fd_fmt_finish(EIO);
			return (-1);
		}
		fd_state = FD_FMTSEEK;
		return (0);
	}
	return (fd_fmt_go());
}

/*
 * fdioctl -- DIOCGPART, DIOCGDINFO, DIOCWLABEL.
 *
 *	THIS IS NOT OPTIONAL, and its absence was a trap on the first boot
 *	that got this far.  mountfs() does
 *
 *	    (*bdevsw[major(dev)].d_ioctl)(dev, DIOCGPART, ...)
 *
 *	unconditionally, to learn the device's block size.  The bdevsw entry
 *	here had a zero in d_ioctl, so that call jumped to address 0 -- and
 *	the boot reached "the name cache initialises", mounted nothing, and
 *	died with "*** TRAP *** pc 3f", which is a call through a near-NULL
 *	pointer and looks nothing like a missing ioctl.
 *
 *	wd has had this since it gained a label.  A disk driver without it is
 *	a disk driver mountfs() cannot use.
 */
fdioctl(dev, cmd, data, flag)
	int dev, cmd;
	caddr_t data;
	int flag;
{
	register int part, i;

	flag = flag;
	if (!fd_present)
		return (ENXIO);
	if (fd_lbldev == 0)
		fd_lbldev = makedev(1, dev & 0377);
	(void) fd_getlabel();
	part = dev & 0x07;
	if (part >= MAXPARTITIONS)
		part = 0;

	switch (cmd) {

	case DIOCGDINFO:
		if (!fd_labelvalid)
			return (EINVAL);
		*(struct disklabel *)data = fd_label;
		return (0);

	case DIOCGPART:
		/*
		 *	Even with no label this must answer: the caller
		 *	dereferences the result without checking.  A zeroed
		 *	label whose partition a is the whole medium is the
		 *	honest stand-in -- it names a file system of the right
		 *	size and no type.
		 */
		if (!fd_labelvalid) {
			for (i = 0; i < MAXPARTITIONS; i++)
				fd_label.d_partitions[i].p_size = 0;
			fd_label.d_npartitions = 1;
			fd_label.d_secsize = FD_SECSIZE;
			fd_label.d_nsectors = FD_NSECT;
			fd_label.d_ntracks = FD_NHEAD;
			fd_label.d_ncylinders = FD_NCYL;
			fd_label.d_partitions[0].p_size = FD_NBLK;
			fd_label.d_partitions[0].p_offset = 0;
		}
		((struct partinfo *)data)->disklab = &fd_label;
		((struct partinfo *)data)->part = &fd_label.d_partitions[part];
		return (0);

	case DIOCWLABEL:
		/*
		 *	Accepted and ignored.  disklabel(8) turns the flag on,
		 *	writes the label and turns it off; nothing here refuses
		 *	a write to sector 0, so there is nothing to guard yet.
		 *	Answering EINVAL made the first line of a disklabel run
		 *	an error about a safety check that does not exist.
		 */
		return (0);

	case FDFORMAT:
		{
			register struct fdformat *f =
			    (struct fdformat *)data;
			register int unit, s;

			unit = (dev >> 3) & 0x1f;
			if (unit >= fd_ndrive)
				return (ENXIO);
			if (f->fdf_cyl < 0 || f->fdf_cyl >= FD_NCYL ||
			    f->fdf_head < 0 || f->fdf_head >= FD_NHEAD ||
			    f->fdf_nsect <= 0 ||
			    f->fdf_nsect > FD_NSECT ||
			    f->fdf_secsize != FD_SECSIZE)
				return (EINVAL);
			fd_align();
			/*
			 *	Flush and then invalidate the cache: a dirty
			 *	buffer left over from before the format must not
			 *	be written over the new tracks later, and a
			 *	cached sector from before it must not be read
			 *	back as if it were the format's fill.
			 */
			(void) bflush(dev);
			binval(dev);
			s = splbio();
			if (fd_state != FD_IDLE || fd_cur != NULL ||
			    fd_head.b_actf != NULL) {
				splx(s);
				return (EBUSY);
			}
			fd_fmt_nsect = f->fdf_nsect;
			fd_fmt_gap = f->fdf_gap;
			fd_fmt_fill = f->fdf_fill;
			fd_fmt_done = 0;
			fd_fmt_err = 0;
			if (fd_fmt_start(unit, f->fdf_cyl,
			    f->fdf_head) != 0) {
				splx(s);
				return (EIO);
			}
			while (!fd_fmt_done)
				sleep((caddr_t)&fd_fmt_done, PRIBIO);
			binval(dev);
			fd_labelread = 0;
			fd_labelvalid = 0;
			splx(s);
			return (fd_fmt_err);
		}
	}
	return (EINVAL);
}

/*
 * fdread / fdwrite -- the raw (character) floppy device.
 *
 *	The block device /dev/fd0a goes through the buffer cache; the raw
 *	device /dev/rfd0a (character major 12) is what newfs, fsck,
 *	disklabel -r and dd address when they mean the medium itself rather
 *	than a file system on it.  Same shape as wdread/wdwrite: one sector
 *	at a time through a kernel buffer and uiomove(), with the partition
 *	offset added from the label when one is present, and read-modify-
 *	write for partial sectors so a 100-byte write does not destroy the
 *	other 412.
 */
static char fdrawbuf[DEV_BSIZE];

int
fdread(dev, uio)
	dev_t dev;
	register struct uio *uio;
{

	return (fd_physio(dev, uio, B_READ));
}

int
fdwrite(dev, uio)
	dev_t dev;
	register struct uio *uio;
{

	return (fd_physio(dev, uio, B_WRITE));
}

fd_physio(dev, uio, rw)
	dev_t dev;
	register struct uio *uio;
	int rw;
{
	register int unit, part, n, off, error;
	register long blk;
	register char *buf = fdrawbuf;

	unit = (dev >> 3) & 0x1f;
	part = dev & 0x07;
	if (!fd_present || unit < 0 || unit >= fd_ndrive)
		return (ENXIO);
	if (fd_lbldev == 0)
		fd_lbldev = makedev(1, (unit << 3));
	(void) fd_getlabel();
	if (fd_labelvalid && part >= fd_label.d_npartitions)
		return (ENXIO);
	while (uio->uio_resid > 0) {
		blk = uio->uio_offset / DEV_BSIZE;
		off = (int)(uio->uio_offset % DEV_BSIZE);
		if (fd_labelvalid)
			blk += fd_label.d_partitions[part].p_offset;
		n = DEV_BSIZE - off;
		if (n > uio->uio_resid)
			n = uio->uio_resid;
		if (rw == B_READ || n != DEV_BSIZE) {
			if (fd_rwsector(unit, blk, buf, B_READ) != 0)
				return (EIO);
		}
		error = uiomove(buf + off, n,
		    rw == B_READ ? UIO_READ : UIO_WRITE, uio);
		if (error)
			return (error);
		if (rw == B_WRITE &&
		    fd_rwsector(unit, blk, buf, B_WRITE) != 0)
			return (EIO);
	}
	return (0);
}
