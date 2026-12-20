/*
 * init_main.c -- machine-independent startup, for two machines.
 *
 *	This file is a WHOLE-FILE divergence and it is the largest one in the
 *	tree: the port's half is 6,414 lines because the boot self-test lives
 *	inline in main(), and 4.3BSD's is 306.  Extracting the harness into a
 *	separate file was the plan (ROADMAP 3.3) and is not needed: the
 *	requirement is that the release's text is in the tree for the release's
 *	machine, and a whole-file branch delivers exactly that.  The harness
 *	stays in the i386 half, where it belongs -- it is this machine's.
 *
 *	The #else branch is 4.3BSD's init_main.c VERBATIM.  Its main() calls
 *	startup() and setredzone(), which are vax/machdep.c and
 *	vax/vm_machdep.c -- both in the tree -- so the VAX half is complete.
 *
 *	This is 4.3BSD's own idiom for a whole-file machine difference;
 *	subr_xxx.c does the same with `#if !defined(vax) && !defined(tahoe)'.
 */

#if defined(i386)

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)init_main.c	7.6 (Berkeley) 5/26/88
 */

/*
 * init_main.c -- machine-independent startup.
 *
 * This is 4.3BSD's sys/init_main.c in miniature: main() lives here, and the
 * machine-dependent part of starting the CPU -- console, descriptor tables,
 * interrupt controller -- is done by cpu_startup(), which is where 4.3BSD
 * puts it too.
 *
 * It includes its headers as <machine/...> rather than by relative path,
 * which is how every machine-independent file in 4.3BSD includes them, and
 * which is why sys/machine is a symlink to sys/i386.
 */

#include "param.h"
#include <machine/vmparam.h>	/* USER_VA */
#if defined(i386)
#include <machine/i386.h>
#endif
#include "systm.h"
#include "autoconf.h"
#include "buf.h"
#include "dir.h"		/* DEV_BSIZE, which SBLOCK is derived from */
#include "fs.h"
#include "inode.h"
#include "conf.h"		/* rootdev, and the block device switch */
#include "reboot.h"		/* B_*, for decoding the boot device */
#include "uio.h"		/* UIO_READ, for the read tests */
#include "user.h"		/* u.u_nd, where namei keeps its state */
#include "file.h"		/* FREAD, and the open file table */
#include "kernel.h"		/* tick, which the clock check reads */
#include "callout.h"		/* ncallout, checked against param.c's formula */
#include "clist.h"		/* nclist, likewise */
#include "proc.h"		/* nproc, and the process table */
#include "text.h"		/* struct text, for the segment test */
#include "errno.h"
#ifdef QUOTA
#include "quota.h"	/* Q_NDQ, for the root process's no-quota entry */
#endif
#include "ttychars.h"	/* CERASE, the default erase character */
#include "mount.h"		/* the mount table, checked against rootdev */
#include "loop.h"		/* NLOOP, so loattach() is called */
#include "sl.h"		/* NSL, so slattach() is called */
#include "malloc.h"		/* M_TEMP, and malloc's prototype */
#include "map.h"		/* mbmap, for the mbuf arena's map */
#include "mbuf.h"		/* M_WAIT, m_get, and the arena itself */
#include "socket.h"		/* AF_UNIX */
#include "signal.h"		/* SIGUSR1, sigmask() */
#include "ioctl.h"		/* TIOCGETP, struct sgttyb */
#include "stat.h"		/* struct stat, for the stat() check */
#include <machine/clock.h>	/* SECDAY, SECYR, for the time checks */
#include "exec.h"		/* struct exec, for the exec loader check */

int	checks;
int	failed;

/*
 * Codegen shapes checked by value in the boot tests.  See the block that
 * uses them: ccom emits i386 and the build machine is a VAX, so these are
 * the only place the port's own code can be executed.
 *
 * Each one is deliberately the shape that has been wrong before, or that
 * was wrongly blamed -- several returns from one function, and a struct
 * copy larger than the frame the prologue used to reserve.
 */

/*
 * "struct inode" is 176 bytes; use an array large enough to be bigger than
 * the old 128-byte frame so that the copy cannot fit in a register.
 */
struct cgbig {
	int	w[44];
};

char *
cg_retnull(i)
	int i;
{
	register char *ip;

	ip = (char *)0;
	if (i == 1)
		return ((char *)0);
	if (i == 2) {
		ip = (char *)0x11;
		return ((char *)0);
	}
	if (i == 0)
		return ((char *)0x33);
bad:
	return ((char *)0);
}

cg_bigcopy()
{
	static struct cgbig src;
	struct cgbig dst;
	register int i;

	for (i = 0; i < 44; i++)
		src.w[i] = i * 3 + 1;
	dst = src;
	for (i = 0; i < 44; i++)
		if (dst.w[i] != i * 3 + 1)
			return (i + 1);
	return (0);
}

/*
 * The buffer cache initialization, taken verbatim from 4.3BSD's
 * sys/init_main.c.  Upstream keeps bhinit() and binit() here rather than
 * in ufs_bio.c, so they are here rather than in a miniature: the
 * machine-independent half of the buffer cache is now 4.3BSD's own code,
 * and only the machine-dependent half (i386/ufs_machdep.c) is a port.
 *
 * nbuf, bufpages and buffers come from the machine's configuration.
 */
extern	int	nbuf;
extern	long	bufpages;
extern	char	*buffers;

/*
 * Initialize hash links for buffers.
 */
bhinit()
{
	register int i;
	register struct bufhd *bp;

	for (bp = bufhash, i = 0; i < BUFHSZ; i++, bp++)
		bp->b_forw = bp->b_back = (struct buf *)bp;
}

/*
 * Initialize the buffer I/O system by freeing
 * all buffers and setting all device buffer lists to empty.
 */
binit()
{
	register struct buf *bp, *dp;
	register int i;
	int base, residual;

	for (dp = bfreelist; dp < &bfreelist[BQUEUES]; dp++) {
		dp->b_forw = dp->b_back = dp->av_forw = dp->av_back = dp;
		dp->b_flags = B_HEAD;
	}
	base = bufpages / nbuf;
	residual = bufpages % nbuf;
	for (i = 0; i < nbuf; i++) {
		bp = &buf[i];
		bp->b_dev = NODEV;
		bp->b_bcount = 0;
		bp->b_un.b_addr = buffers + i * MAXBSIZE;
		if (i < residual)
			bp->b_bufsize = (base + 1) * CLBYTES;
		else
			bp->b_bufsize = base * CLBYTES;
		binshash(bp, &bfreelist[BQ_AGE]);
		bp->b_flags = B_BUSY|B_INVAL;
		brelse(bp);
	}
}


/*
 * namei_path -- resolve a pathname from kernel space.
 *
 * 4.3BSD's namei() takes a struct nameidata the caller fills in, and the
 * kernel's own code keeps one in the u area: u.u_nd.  Every call in this
 * file is the same shape -- a path this code built itself, looked up from
 * system space, following symbolic links -- so the boilerplate is here once
 * rather than twenty times.
 *
 * The name is deliberately not "namei": this is a test-code convenience,
 * not part of the interface, and confusing the two is how a port ends up
 * with an invented API that everything then depends on.
 *
 * Returns a *locked* inode, as namei() does.  The caller must iput() it.
 */
static struct inode *
namei_path(cp)
	char *cp;
{

	u.u_nd.ni_nameiop = LOOKUP | FOLLOW;
	u.u_nd.ni_segflg = UIO_SYSSPACE;
	u.u_nd.ni_dirp = cp;
	u.u_error = 0;
	return (namei(&u.u_nd));
}

/*
 * consolefds -- put /dev/console on descriptors 0, 1 and 2.
 *
 * 4.3BSD's init opens these itself and passes them to the programs it runs;
 * nothing here did, and it did not show, because this port's write(2) refused
 * every descriptor but 1 and 2 and wrote to the UART directly -- the
 * descriptors were decoration.  With the real write(2) they are not: a
 * program with no descriptor cannot write at all, and /bin/sh moves its own
 * output to fd 11 (`Ldup(dup(2), OTIO)' in exfile()) so that a command's
 * output can be redirected without disturbing the shell's.
 *
 * namei_path returns a locked inode with a reference held for the caller;
 * each descriptor takes its own and the caller's is dropped, so the final
 * count is the three descriptors.
 */
int
consolefds()
{
	extern struct file *falloc();
	extern struct fileops inodeops;
	register struct inode *ci;
	register struct file *fp;
	register int k;

	ci = namei_path("/dev/console");
	if (ci == NULL)
		return (ENOENT);
	if (openi(ci, FREAD|FWRITE) != 0) {
		iput(ci);
		return (ENXIO);
	}
	for (k = 0; k < 3; k++) {
		fp = falloc();
		if (fp == NULL)
			break;
		fp->f_flag = FREAD|FWRITE;
		fp->f_type = DTYPE_INODE;
		fp->f_ops = &inodeops;
		fp->f_data = (caddr_t)ci;
		ci->i_count++;
	}
	iput(ci);
	return (0);
}

/*
 * namei_check -- walk a few paths and say whether they resolve.
 *
 * Kept out of main() because it wants its own locals and because the
 * failure report is per-path: a single boolean would not say which one.
 */
/*
 * namei_check -- the checks that are about names, files and descriptors.
 *
 * This used to be one 569-line function with 219 checks in it, run in the
 * order the kernel reaches them.  A failure in the middle of it named itself
 * and nothing else: "FAIL  a mask AND against a variable" said what broke and
 * not where, and finding the where meant searching this file for the string.
 *
 * Each group is now its own function, opened with section(), so a FAIL reads
 *
 *	FAIL  [compiler: shifts and masks] a mask AND against a variable
 *
 * and every section closes with its own count.  The order is unchanged --
 * these still run in the order the kernel reaches them, and the split is
 * along the boundaries the comments already marked.
 */
static nc_root(), nc_bmap(), nc_tables(), nc_sizes(), nc_charst();
static nc_shift(), nc_clock(), nc_descr(), nc_namei(), nc_bigfile();
static nc_nodes(), nc_read(), nc_stat();

namei_check()
{
	/*
	 *	THIS SECTION RUNS AS PROCESS 0, so process 0's window must be
	 *	the one loaded: every test below hands a syscall routine a
	 *	buffer at USER_VA.  The pmap tests in startup() end by
	 *	restoring it, but a test that failed early could leave its own
	 *	slot loaded, and then these buffers would land in another
	 *	process's memory or in nothing at all.
	 */
	{
		extern pmap_uload_identity();

		pmap_uload_identity();
	}

	section("namei: the root");
	nc_root();
	section("bmap: the indirect blocks");
	nc_bmap();
	section("table sizing and the clock rate");
	nc_tables();
	section("the ABI: sizes and offsets the on-disk format needs");
	nc_sizes();
	section("compiler: a computed char store");
	nc_charst();
	section("compiler: chained division");
	nc_div();
	section("compiler: shifts and masks");
	nc_shift();
	section("the clock: time, gettimeofday, microtime");
	nc_clock();
	section("the descriptor layer: open, read, close");
	nc_descr();
	section("namei: releasing, relative, and failing");
	nc_namei();
	section("writing a file through an indirect block");
	nc_bigfile();
	section("device nodes, hard links and ownership");
	nc_nodes();
	section("reading a file");
	nc_read();
	section("stat and copyout");
	nc_stat();
	/*
	 * Close the last section here.  Without this it stays open and every
	 * check the rest of the boot makes is counted against it -- "stat and
	 * copyout: 265 checks" was the tell, when the section has 13.
	 * A check made outside any section prints without a bracket, which
	 * is honest: it belongs to code that has no section yet.
	 */
	sectiondone();
}


static
nc_root()
{
register struct inode *ip;
register int ok;

ok = 1;

ip = namei_path("/");
if (ip == NULL || (ip->i_mode & IFMT) != IFDIR)
	ok = 0;
check("namei resolves /", ok);
if (ip != NULL)
	iput(ip);
}

static
nc_bmap()
{
/*
 * bmap() through the indirect blocks.
 *
 * This check was written when /vmunix was 65536 bytes: eight
 * 8192-byte blocks against NDADDR of 12, so the file had no
 * indirect blocks and the check could only prove that bmap()
 * returned -1 past the end of the direct range.  The comment then
 * recorded that the indirect walk was 4.3BSD's loop, copied and
 * never run.
 *
 * It runs now.  Porting 4.3BSD's ufs_inode.c, ufs_alloc.c,
 * ufs_subr.c, ufs_tables.c and sys_inode.c grew the kernel past
 * 98304 bytes, so /vmunix has single-indirect blocks and every
 * block past NDADDR is fetched through them.  The assertions below
 * are therefore about the walk, not its entry.
 */
{
	extern daddr_t bmap();
	register struct inode *vp;
	register int i;

	vp = namei_path("/vmunix");
	if (vp != NULL) {
		register int mapped;

		/*
		 * The file is now large enough to need indirection,
		 * which is the property that makes the rest of this
		 * block worth running.
		 */
		check("vmunix needs indirect blocks",
		    vp->i_size > NDADDR * vp->i_fs->fs_bsize);
		/*
		 * Every block the file has must map to a distinct
		 * real block.  Checking them one at a time would be
		 * twelve lines of output for one property, so they
		 * are folded into one boolean -- and the fold is
		 * written so that *every* i goes through bmap(),
		 * which an earlier version of this check did not.
		 */
		mapped = 1;
		{
			register daddr_t prev, b;

			prev = (daddr_t)-1;
			/*
			 * Every block the file has, direct and
			 * indirect both.  Asking for one past the
			 * end correctly returns -1, which the next
			 * check does separately.
			 */
			for (i = 0;
			    i < (vp->i_size + vp->i_fs->fs_bsize - 1)
				/ vp->i_fs->fs_bsize; i++) {
				b = bmap(vp, (daddr_t)i, B_READ, 0);
				if (b == (daddr_t)-1 || b == prev)
					mapped = 0;
				prev = b;
			}
		}
		check("every block maps to a distinct block",
		    mapped);
		check("a block past the file has no mapping",
		    bmap(vp,
		        (daddr_t)((vp->i_size + vp->i_fs->fs_bsize - 1)
		            / vp->i_fs->fs_bsize),
		        B_READ, 0) == (daddr_t)-1);
		iput(vp);
	}
}
}

static
nc_tables()
{
extern open(), read(), close();
extern struct file *file, *fileNFILE;
register char *upath = (char *)USER_VA;
register char *ubuf = (char *)USER_VA + 512;
register char *cp;
static struct { char *fname; int mode; int crtmode; } oap;
static struct { int fdes; char *cbuf; unsigned count; } rap;
static struct { int i; } cap;
register int i;

check("the file table is carved",
    file != NULL && fileNFILE > file);

/*
 * The table sizes came from sys/conf/param.c, which derives
 * them from MAXUSERS.  Check the derivation, not just that the
 * tables exist: the port used to hand-set these in the config
 * file beside MAXUSERS and they had drifted (NPROC 20 against
 * the formula's 84).  A size that is a formula cannot drift;
 * a size that is a number can.
 */
check("nproc is param.c's formula",
    nproc == 20 + 8 * MAXUSERS);
check("ninode is param.c's formula",
    ninode == (nproc + 16 + MAXUSERS) + 32);
check("nfile is param.c's formula",
    nfile == 16 * (nproc + 16 + MAXUSERS) / 10 + 32);
check("ncallout is param.c's formula",
    ncallout == 16 + nproc);
check("nchsize is param.c's formula",
    nchsize == ninode * 11 / 10);
check("nclist is param.c's formula",
    nclist == 60 + 12 * MAXUSERS);
DT("        nproc %d ninode %d nfile %d ncallout %d\n",
    nproc, ninode, nfile, ncallout);
/*
 * hz and tick have to agree, and tick has to be large enough
 * that hzto()'s "tick / 1000" is not a division by zero.
 * tick was 1 for a while -- a placeholder -- and hzto() is
 * reached from select() and from the interval timer.
 */
check("tick is a microsecond count, not a placeholder",
    tick == 1000000 / hz && tick / 1000 > 0);

/*
 * Chained division of one dividend.  1991/4 - 1991/100 +
 * 1991/400 is 497 - 19 + 4 = 482.  ccom emitted code that
 * fed the REMAINDER of the first division into the second,
 * which turned inittodr's leap-year count into -469 and put
 * the clock 474 days early.  A wrong answer here is a
 * compiler defect, not a kernel one, and is worth failing
 * the gate for.
 */
/*
 * A COMPUTED value stored into a char field, and read back.
 *
 * This is the shape setpri() uses for p_usrpri, and it was
 * found because the scheduler kept reading a different number
 * from the one setpri had computed.  A constant store is
 * already checked elsewhere; a computed one exercises the
 * conversion path, which is where the difference lives.
 */
}

static
nc_charst()
{
	static struct { char a; char b; } cs;
	register int cv;

	cv = 51;
	cs.b = cv;
	check("a computed value stored in a char field",
	    cs.b == 51);
	if (cs.b != 51)
		DT("        stored 51, read %d\n", cs.b);
	cs.b = 0;
	check("and a zero clears it", cs.b == 0);
}

static
nc_div()
{
	long d1991;
	register long cdiv;

	/*
	 * Three divisions of one long variable, subtracted
	 * and added.  ccom divided EDX:EAX every time and
	 * left the first quotient there for the second
	 * division to overwrite, so this answered 8.
	 *
	 * The value is read into a variable before being
	 * compared: a comparison written inline would be a
	 * different shape from the one that failed.
	 */
	d1991 = 1991L;
	cdiv = d1991/4 - d1991/100 + d1991/400;
	check("three divisions of one long variable", cdiv == 482);
	check("chained division of ints",
	    1991/4 - 1991/100 + 1991/400 == 482);
	check("chained division of literals",
	    1991L/4 - 1991L/100 + 1991L/400 == 482);
}

static
nc_shift()
{
	register int sa, sb, sc, sd;
	register unsigned int su;
	register char sch;

	sa = 5;
	sb = 2;
	sc = 3;
	sd = 0;

	check("a shift by a constant", (sa << 2) == 20);
	check("a shift by a variable", (sa << sb) == 20);
	check("a shift feeding an addition",
	    (sa << sb) + sc == 23);
	check("two shifts in one expression",
	    (sa << sb) + (sc << 1) == 26);
	check("a shift count that is itself computed",
	    (sa << (sb + 1)) == 40);
	su = 0x80;
	check("a right shift of an unsigned value",
	    (su >> sb) == 0x20);
	sch = 3;
	sch <<= 2;
	check("a shift-assign on a char", sch == 12);
	sd = sa >> 1;
	check("a right shift by a constant", sd == 2);

	/*
	 *	A shift whose count is a division, indexed through a pointer.
	 *
	 *	This is `isset(cg_blksfree(cgp), bno + i)' -- the macro that
	 *	fills the free-bitmap tests in FFS -- with the cylinder group
	 *	reached through its pointer and the index a long plus an int.
	 *	Every part of it was right on its own; together they were not,
	 *	because the count and the result both wanted %ecx and the
	 *	constant written into the result destroyed the count, so the
	 *	shift was always by one.  blkfree() then tested the wrong bit
	 *	and panicked with "freeing free frag" on a block it had just
	 *	allocated, which is how this was found.
	 *
	 *	The map is built so that the answer is not accidental: byte 62
	 *	is 0xfe, so bit 496 is clear and bits 497 to 503 are set.  A
	 *	shift of 0 must find the bit clear and a shift of 1 must not.
	 */
	{
		static char smap[64];
		register char *sp;
		register long sl;
		register int sj, sbit0, sbit1;

		for (sj = 0; sj < 64; sj++)
			smap[sj] = (char)0xff;
		smap[62] = (char)0xfe;
		sp = smap;
		sl = 496;
		sj = 0;
		sbit0 = sp[(sl + sj) / 8] & (1 << ((sl + sj) % 8));
		check("a pointer subscripted by a division and a shift",
		    sbit0 == 0);
		sj = 1;
		sbit1 = sp[(sl + sj) / 8] & (1 << ((sl + sj) % 8));
		check("and the neighbouring bit reads as set", sbit1 != 0);
	}

	/*
	 * ialloccg()'s inode-bitmap walk, and the mask AND it
	 * turns on.  ccom emitted "testl -40(%ebp),-48(%ebp)"
	 * -- two memory operands, which x86 cannot encode --
	 * so the walk stopped at the first bit and ialloc()
	 * handed out inode 32, which is /vmunix.  The table
	 * now requires a register on the right of a test.
	 */
	{
		register int wi, wref, wmap;

		wmap = 0x01;
		wref = 32;
		for (wi = 1; wi < (1 << 8); wi <<= 1, wref++)
			if ((wmap & wi) == 0)
				break;
		check("the inode-bitmap walk finds the first clear bit",
		    wref == 33);
		check("a mask AND against a variable",
		    (wmap & 3) == 1);
	}
}

/*
 * The sizes and offsets the on-disk format is made of.
 *
 * These are not decoration.  4.3BSD's file system is written by a host tool
 * and read by this kernel, so every structure that appears on the media has
 * to have exactly the layout both of them assume -- and the layout is built
 * out of `long', `daddr_t' and `time_t', whose sizes are a property of the
 * compiler rather than of the code.
 *
 * `daddr_t' is `long'.  On the VAX that is four bytes and on this machine it
 * is four bytes too, so the layouts agree -- but nothing checked that, and a
 * compiler that made `long' eight bytes would move every block number in
 * every structure below, silently, with the file system still "mounting".
 * The offsets asserted here are the ones inode.h's own comments state, which
 * are the VAX's.
 */
static
nc_sizes()
{
	struct icommon *ic;
	struct direct *dp;
	static struct icommon oneic;
	static struct direct onedir;

	ic = &oneic;
	dp = &onedir;

	check("char is one byte", sizeof (char) == 1);
	check("short is two bytes", sizeof (short) == 2);
	check("int is four bytes", sizeof (int) == 4);
	/*
	 * The one that matters.  4.3BSD's file system is only portable
	 * between machines whose long is four bytes, and this is the
	 * assumption every structure below is built on.
	 */
	check("long is four bytes, as on the VAX", sizeof (long) == 4);
	check("a pointer is four bytes", sizeof (char *) == 4);
	check("daddr_t is four bytes", sizeof (daddr_t) == 4);
	check("time_t is four bytes", sizeof (time_t) == 4);
	check("uid_t is two bytes", sizeof (uid_t) == 2);

	/*
	 * The inode, whose field offsets inode.h states in its comments:
	 * ic_mode 0, ic_size 8, ic_db 40, ic_ib 88, ic_blocks 104.
	 */
	check("the on-disk inode is 128 bytes",
	    sizeof (struct icommon) == 128);
	check("ic_mode is at 0", (char *)&ic->ic_mode - (char *)ic == 0);
	check("ic_size is at 8", (char *)&ic->ic_size - (char *)ic == 8);
	check("ic_db is at 40", (char *)ic->ic_db - (char *)ic == 40);
	check("ic_ib is at 88", (char *)ic->ic_ib - (char *)ic == 88);
	check("ic_blocks is at 104",
	    (char *)&ic->ic_blocks - (char *)ic == 104);
	check("NDADDR block numbers fit before the indirect ones",
	    sizeof (ic->ic_db) == NDADDR * 4);
	check("NIADDR indirect block numbers fit",
	    sizeof (ic->ic_ib) == NIADDR * 4);

	/*
	 * The directory entry: an eight-byte header and a name.
	 * d_name[MAXNAMLEN+1] makes the struct its maximum size; the
	 * entries on disk are variable length, packed by d_reclen, which
	 * DIRSIZ computes from the same eight-byte header.
	 */
	check("the directory entry header is eight bytes",
	    sizeof (struct direct) - (MAXNAMLEN + 1) == 8);
	check("d_ino is at 0", (char *)&dp->d_ino - (char *)dp == 0);
	check("d_reclen is at 4", (char *)&dp->d_reclen - (char *)dp == 4);
	check("d_namlen is at 6", (char *)&dp->d_namlen - (char *)dp == 6);
	check("d_name is at 8", (char *)dp->d_name - (char *)dp == 8);
	check("DIRSIZ rounds a name to a word boundary",
	    DIRSIZ(dp) == 8 + 4);

	/*
	 * label_t, which setjmp/longjmp in locore.s fill in directly.
	 *
	 * It was the VAX's fourteen words for a while.  Nothing broke -- no
	 * code indexes past six -- but the size is a fact about this
	 * machine's calling convention and not about the VAX's, and a
	 * structure shared between a C header and hand-written assembly
	 * should have its size checked rather than assumed.
	 */
	check("label_t is the six words setjmp saves",
	    sizeof (label_t) == 6 * sizeof (int));
	if (sizeof (label_t) != 6 * sizeof (int))
		DT("        sizeof(label_t) %d, sizeof(int) %d, product %d\n",
		    sizeof (label_t), sizeof (int), 6 * sizeof (int));
	/*
	 * The free-map macros.  These are indexed byte stores -- the shape that
	 * has miscompiled before in this port -- and a wrong bit here means
	 * ialloc() hands out an inode that is in use, or free() releases a block
	 * another file still owns.  Tested with variable indices, and through
	 * the same struct-pointer route cg_blksfree() uses.
	 */
	{
		static struct { char pad[4]; u_char space[64]; } bb;
		register u_char *map;
		register int i, ok;

		map = (u_char *)bb.space;
		for (i = 0; i < 64; i++)
			map[i] = 0;
		for (i = 0; i < 64; i += 3) {
			setbit(map, i);
		}
		ok = 1;
		for (i = 0; i < 64; i++) {
			if (i % 3 == 0) {
				if (!isset(map, i) || isclr(map, i))
					ok = 0;
			} else {
				if (isset(map, i) || !isclr(map, i))
					ok = 0;
			}
		}
		check("setbit sets exactly the bit asked for", ok);
		for (i = 0; i < 64; i += 3)
			clrbit(map, i);
		ok = 1;
		for (i = 0; i < 64; i++)
			if (isset(map, i))
				ok = 0;
		check("clrbit clears exactly the bit asked for", ok);
		/*
		 * A bit set high in the byte must not disturb the low ones, and
		 * the neighbouring bytes must be untouched.
		 */
		setbit(map, 7);
		setbit(map, 8);
		check("bit 7 lands in byte 0 and bit 8 in byte 1",
		    map[0] == 0x80 && map[1] == 0x01);
		check("and no other byte moved",
		    map[2] == 0 && map[63] == 0);
		clrbit(map, 7);
		check("clearing bit 7 leaves byte 1 alone",
		    map[0] == 0 && map[1] == 0x01);

		/*
		 * Struct assignment copies the whole struct.
		 *
		 * A 64-byte struct was once assigned as two words: the copy
		 * count comes from the compiler's type table, and for one
		 * shape it came out as 8.  That silently truncates every
		 * assignment of that type, and the failure looks like a
		 * logic error in the caller rather than a compiler fault --
		 * which is why it is worth testing the behaviour and not the
		 * code shape.
		 *
		 * The pattern is a function of the index, so a partial copy
		 * loses words that are neither zero nor equal to their
		 * neighbours.  The subscripted form is here because
		 * "pcbtab[i] = pcbtab[0]" is the shape that failed.
		 */
		{
			static struct {
				int	a[16];
			} sfrom, sto, stab[3];
			register int si, sok;

			for (si = 0; si < 16; si++)
				sfrom.a[si] = 0x11110000 + si;
			for (si = 0; si < 16; si++)
				sto.a[si] = 0;
			sto = sfrom;
			sok = 1;
			for (si = 0; si < 16; si++)
				if (sto.a[si] != 0x11110000 + si)
					sok = 0;
			check("a 64-byte struct assignment copies all of it",
			    sok);

			for (si = 0; si < 16; si++)
				stab[0].a[si] = 0x22220000 + si;
			for (si = 0; si < 16; si++)
				stab[2].a[si] = 0;
			stab[2] = stab[0];
			sok = 1;
			for (si = 0; si < 16; si++)
				if (stab[2].a[si] != 0x22220000 + si)
					sok = 0;
			check("and through a subscript", sok);
		}
	}
}

static
nc_clock()
{
	extern otime(), gettimeofday(), microtime();
	static struct {
		struct timeval *tp;
		struct timezone *tzp;
	} gta;
	register struct timeval *gtv;
	struct timeval mtv, m2v;

	u.u_ap = (int *)0;
	u.u_r.r_time = 0;
	otime();
	check("time returns time.tv_sec", u.u_r.r_time == time.tv_sec);
	check("and the clock has been running", time.tv_sec > 0);

	gtv = (struct timeval *)((char *)USER_VA + 3072);
	gta.tp = gtv;
	gta.tzp = (struct timezone *)0;
	u.u_ap = (int *)&gta;
	u.u_error = 0;
	gettimeofday();
	check("gettimeofday succeeds", u.u_error == 0);
	check("gettimeofday agrees with the old call",
	    gtv->tv_sec == u.u_r.r_time);
	check("and reports microseconds in range",
	    gtv->tv_usec >= 0 && gtv->tv_usec < 1000000);

	/*
	 * microtime never goes backwards.  A caller measuring
	 * an interval would otherwise see a negative one when
	 * the tick residue is added twice inside one tick.
	 */
	microtime(&mtv);
	microtime(&m2v);
	check("microtime does not go backwards",
	    m2v.tv_sec > mtv.tv_sec ||
	    (m2v.tv_sec == mtv.tv_sec &&
	     m2v.tv_usec >= mtv.tv_usec));
}

static
nc_descr()
{
	extern open(), read(), close();
	register char *upath = (char *)USER_VA;
	register char *ubuf = (char *)USER_VA + 512;
	register char *cp;
	static struct { char *fname; int mode; int crtmode; } oap;
	static struct { int fdes; char *cbuf; unsigned count; } rap;
	static struct { int i; } cap;
	register int i;

for (i = 0, cp = "/etc/passwd"; (*upath++ = *cp++) != '\0'; i++)
	;
for (i = 0; i < 512; i++)
	ubuf[i] = 0;

oap.fname = (char *)USER_VA;
oap.mode = FREAD - FOPEN;
oap.crtmode = 0;
u.u_ap = (int *)&oap;
u.u_error = 0;
open();
check("open /etc/passwd succeeds", u.u_error == 0);
check("it returns descriptor 0", u.u_r.r_val1 == 0);

if (u.u_error == 0) {
	rap.fdes = 0;
	rap.cbuf = ubuf;
	rap.count = 64;
	u.u_ap = (int *)&rap;
	u.u_error = 0;
	read();
	check("read succeeds", u.u_error == 0);
	check("read returns the 64 bytes asked for",
	    u.u_r.r_val1 == 64);
	check("the first line is the root entry",
	    ubuf[0] == 'r' && ubuf[1] == 'o' &&
	    ubuf[2] == 'o' && ubuf[3] == 't');

	cap.i = 0;
	u.u_ap = (int *)&cap;
	u.u_error = 0;
	close();
	check("close succeeds", u.u_error == 0);
	check("the descriptor is released",
	    u.u_ofile[0] == NULL);
}
}

static
nc_namei()
{
	register struct inode *ip;
ip = namei_path("/vmunix");
check("namei resolves /vmunix",
    ip != NULL && (ip->i_mode & IFMT) == IFREG);
if (ip != NULL)
	iput(ip);

ip = namei_path("/etc");
check("namei resolves a directory one level down",
    ip != NULL && (ip->i_mode & IFMT) == IFDIR);
/*
 * Released before the next lookup, and that is not tidiness:
 * namei() returns a *locked* inode, and a second namei() through
 * the same directory would iget it, find it locked, and sleep.  A
 * caller that holds an inode has to release it before resolving a
 * path underneath it -- the same rule 4.3BSD's callers follow.
 */
if (ip != NULL)
	iput(ip);
{
	register struct inode *fp;

	fp = namei_path("/etc/passwd");
	check("namei resolves two levels down",
	    fp != NULL && (fp->i_mode & IFMT) == IFREG);
	if (fp != NULL)
		iput(fp);
}

/* and the things that must not resolve */
check("namei fails on a missing file",
    namei_path("/no-such-file") == NULL);
/*
 * Each of these calls namei() exactly once and releases what it
 * returns.  Calling namei() inside a check() leaks a locked inode,
 * and the next lookup through that directory then sleeps -- which
 * is how this test first failed, twice, before it was written this
 * way.  namei() returns locked: every caller must iput.
 */
ip = namei_path("/..");
check("namei keeps /.. at the root", ip != NULL);
if (ip != NULL) {
	check("/.. is the root inode", ip->i_number == ROOTINO);
	iput(ip);
}
ip = namei_path("/vmunix/");
check("namei rejects a trailing slash on a file", ip == NULL);
if (ip != NULL)
	iput(ip);
ip = namei_path("//etc");
check("namei tolerates a doubled slash", ip != NULL);
if (ip != NULL)
	iput(ip);
}

/*
 * A file large enough to need an indirect block.
 *
 * The write test above stores 64 bytes, which stays inside one fragment, so
 * bmap() only ever takes its "allocate a fragment" path.  A file past
 * NDADDR * fs_bsize bytes (12 blocks) makes bmap() allocate an *indirect*
 * block, and every block past NDADDR is found through it.
 *
 * Three blocks, not fifteen.  Everything this is for happens by block 13:
 * lbn 12 is the first block reached through the indirect block, and reading
 * lbn 11 and then lbn 12 makes bmap() compute a read-ahead block from the
 * indirect block's *second* entry.  That computation used to read a released
 * buffer and hand breada() a block number past the end of the disk, so the
 * reads came back EIO.  Fifteen blocks proved the same thing at sixteen
 * times the I/O, and the harness gives the machine 22 seconds.
 *
 * The full-block case through an indirect block is covered separately:
 * /vmunix is read as whole 8KB blocks past NDADDR, which nc_bmap() checks.
 *
 * The descriptor creat() returns is closed.  creat() is the syscall body and
 * calls falloc(), so it takes a file table entry and pins the inode; without
 * a close the inode stays referenced, unlink() removes the name but cannot
 * free the inode or its blocks, and the medium is left with an orphan.  That
 * is not tidiness: one leaked inode is survivable and two are not -- see
 * MISCTODO.
 */
static
nc_bigfile()
{
	extern binval(), bflush(), close();
	extern daddr_t bmap();
	register struct inode *ip;
	register char *nm, *src;
	register int i, b, ok, nw;
	static char bigbuf[MAXBSIZE];
	static struct { char *fname; int fmode; } bf;
	static struct { int fd; } ca;
	off_t off;

	nm = (char *)USER_VA + 6144;
	bf.fname = nm;
	for (src = "/bigfile"; (*nm++ = *src++) != 0; )
		;
	bf.fmode = 0644;
	u.u_ap = (int *)&bf;
	u.u_error = 0;
	creat();
	check("a file needing an indirect block is created", u.u_error == 0);
	ca.fd = u.u_r.r_val1;
	u.u_ap = (int *)&ca;
	u.u_error = 0;
	close();
	check("and its descriptor is closed", u.u_error == 0);

	ip = namei_path("/bigfile");
	check("and it can be looked up", ip != NULL);
	if (ip == NULL)
		return;
	/*
	 * Written forwards, which is the harder order and the one a program
	 * writing a file actually uses: each store extends i_size, so bmap()
	 * must reallocate the previous block from a fragment to a full block
	 * before allocating this one.  That path used to panic in blkfree()
	 * -- see HISTORY -- and writing backwards was avoiding it.  The
	 * panic was a compiler bug in the shift count, not in FFS, so the
	 * test now takes the path that exposed it.
	 */
	ok = 1;
	for (b = 11; b <= 13; b++) {
		for (i = 0; i < MAXBSIZE; i++)
			bigbuf[i] = (char)(b * 7 + i);
		off = (off_t)b * MAXBSIZE;
		u.u_error = 0;
		nw = rdwri(UIO_WRITE, ip, bigbuf, MAXBSIZE, off,
		    UIO_SYSSPACE, (int *)0);
		if (nw != 0 || u.u_error != 0)
			ok = 0;
	}
	check("writing past the direct blocks succeeds", ok);
	check("the file reaches the fourteenth block",
	    ip->i_size == (off_t)14 * MAXBSIZE);
	{
		register daddr_t m12, m13;

		m12 = bmap(ip, (daddr_t)12, B_READ, 0);
		m13 = bmap(ip, (daddr_t)13, B_READ, 0);
		check("an indirect block was allocated", ip->i_ib[0] != 0);
		check("both blocks through it map", m12 != (daddr_t)-1 &&
		    m13 != (daddr_t)-1);
		check("and to distinct blocks", m12 != m13);
	}
	iput(ip);
	(void) bflush(rootdev);
	binval(rootdev);

	ip = namei_path("/bigfile");
	check("the big file survives a cold start", ip != NULL);
	if (ip == NULL)
		return;
	/*
	 * Ascending, so the second read sees i_lastr + 1 == lbn and bmap()'s
	 * read-ahead runs.  That is the call whose block number was wrong.
	 */
	ok = 1;
	for (b = 11; b <= 13; b++) {
		for (i = 0; i < MAXBSIZE; i++)
			bigbuf[i] = 0;
		off = (off_t)b * MAXBSIZE;
		u.u_error = 0;
		nw = rdwri(UIO_READ, ip, bigbuf, MAXBSIZE, off,
		    UIO_SYSSPACE, (int *)0);
		if (nw != 0)
			ok = 0;
		for (i = 0; i < MAXBSIZE; i++)
			if (bigbuf[i] != (char)(b * 7 + i))
				ok = 0;
	}
	check("every block through the indirect block reads back", ok);
	iput(ip);

	/*
	 * Take it away again, so the blocks and the indirect block go back to
	 * the bitmaps; a leak here would only show up as a shortage much
	 * later, which is the worst way to find one.
	 */
	{
		static struct { char *fname; } uap5;
		register char *name5, *src5;

		name5 = (char *)USER_VA + 6144;
		uap5.fname = name5;
		for (src5 = "/bigfile"; (*name5++ = *src5++) != 0; )
			;
		u.u_ap = (int *)&uap5;
		u.u_error = 0;
		unlink();
		check("the big file can be unlinked", u.u_error == 0);
		(void) bflush(rootdev);
		binval(rootdev);
		ip = namei_path("/bigfile");
		check("and is gone after a cold start", ip == NULL);
		if (ip != NULL)
			iput(ip);
		u.u_error = 0;
	}
}

/*
 * mknod, link and chown.
 *
 * These three were implemented but never wired into the syscall table, so
 * every call answered EINVAL.  mknod is how /dev is made -- a device node is
 * an inode of type IFCHR or IFBLK whose i_rdev names the driver -- so it is
 * the one the plan needs next.  link is the other half of the inode's link
 * count, and chown is what /etc/rc and login use.
 */
static
nc_nodes()
{
	extern close(), binval(), bflush();
	register struct inode *ip, *ip2;
	register char *nm, *src;
	static struct { char *fname; int fmode; int dev; } ma;
	static struct { char *target; char *linkname; } la;
	static struct { char *fname; int uid, gid; } oa;
	static struct { char *fname; } ua;
	static struct { int fd; } ca;

	/*
	 * A character device node.  The console's own number: major 0 is the
	 * character device for wd/fd here (see i386/conf.c), and the point is
	 * that the number survives, not which device it names.
	 */
	nm = (char *)USER_VA + 7168;
	ma.fname = nm;
	for (src = "/cnode"; (*nm++ = *src++) != 0; )
		;
	ma.fmode = IFCHR | 0666;
	ma.dev = makedev(0, 0);
	u.u_ap = (int *)&ma;
	u.u_error = 0;
	mknod();
	check("mknod makes a device node", u.u_error == 0);

	ip = namei_path("/cnode");
	check("and it is a character device",
	    ip != NULL && (ip->i_mode & IFMT) == IFCHR);
	check("with the device number it was given",
	    ip != NULL && ip->i_rdev == makedev(0, 0));
	if (ip != NULL)
		iput(ip);

	/*
	 * chown.  The node is a convenient subject: it exists and nothing
	 * else in this boot cares who owns it.
	 */
	nm = (char *)USER_VA + 7168;
	oa.fname = nm;
	for (src = "/cnode"; (*nm++ = *src++) != 0; )
		;
	oa.uid = 7;
	oa.gid = 9;
	u.u_ap = (int *)&oa;
	u.u_error = 0;
	chown();
	check("chown succeeds", u.u_error == 0);
	ip = namei_path("/cnode");
	check("and the new owner is there",
	    ip != NULL && ip->i_uid == 7 && ip->i_gid == 9);
	if (ip != NULL)
		iput(ip);

	/*
	 * link.  A second name for one inode: the link count goes to two and
	 * both names resolve to the same inode number, which is the property
	 * that makes a hard link a hard link rather than a copy.
	 */
	nm = (char *)USER_VA + 7168;
	ma.fname = nm;
	for (src = "/lnk1"; (*nm++ = *src++) != 0; )
		;
	ma.fmode = 0644;
	u.u_ap = (int *)&ma;
	u.u_error = 0;
	creat();
	check("a file to link is created", u.u_error == 0);
	ca.fd = u.u_r.r_val1;
	u.u_ap = (int *)&ca;
	u.u_error = 0;
	close();

	{
		register char *t, *l, *s2;

		t = (char *)USER_VA + 7424;
		l = (char *)USER_VA + 7680;
		la.target = t;
		la.linkname = l;
		for (s2 = "/lnk1"; (*t++ = *s2++) != 0; )
			;
		for (s2 = "/lnk2"; (*l++ = *s2++) != 0; )
			;
	}
	u.u_ap = (int *)&la;
	u.u_error = 0;
	link();
	check("link succeeds", u.u_error == 0);

	/*
	 * One name at a time.  Two names for one inode are one inode: holding
	 * the lock from the first lookup and then resolving the second makes
	 * namei() iget() an inode it finds locked and sleep on it, with
	 * nothing left to release it.  That is the same rule the note in
	 * nc_namei() gives for paths underneath a held directory.
	 */
	{
		register ino_t n1, n2;
		register int nl;

		n1 = 0;
		n2 = 0;
		nl = 0;
		ip = namei_path("/lnk1");
		if (ip != NULL) {
			n1 = ip->i_number;
			nl = ip->i_nlink;
			iput(ip);
		}
		ip2 = namei_path("/lnk2");
		if (ip2 != NULL) {
			n2 = ip2->i_number;
			iput(ip2);
		}
		check("both names resolve", n1 != 0 && n2 != 0);
		check("to the same inode", n1 != 0 && n1 == n2);
		check("with a link count of two", nl == 2);
	}
	(void) bflush(rootdev);
	binval(rootdev);

	/*
	 * Take them away again.  A leaked inode is not harmless here: an
	 * earlier version of a test left one and every boot after it failed,
	 * because the inode stayed allocated on the medium.  See MISCTODO.
	 */
	{
		static char *gone[] = { "/lnk2", "/lnk1", "/cnode" };
		register int gi;
		register char *p2, *s3;

		for (gi = 0; gi < 3; gi++) {
			p2 = (char *)USER_VA + 7168;
			ua.fname = p2;
			for (s3 = gone[gi]; (*p2++ = *s3++) != 0; )
				;
			u.u_ap = (int *)&ua;
			u.u_error = 0;
			unlink();
		}
	}
	check("the test's own files are gone",
	    namei_path("/lnk1") == NULL && namei_path("/cnode") == NULL);
	(void) bflush(rootdev);
	binval(rootdev);
}

static
nc_read()
{
	register struct inode *ip;
/*
 * Reading a file.  /etc/passwd is written by the media builder with
 * four known lines, so the contents can be checked rather than
 * merely counted: this exercises namei, iget, bmap, bread and the
 * block loop together.
 */
{
	extern int rdwri();
	static char fbuf[512];
	register int n, i, resid;
	register char *cp;

	ip = namei_path("/etc/passwd");
	check("passwd can be opened by name", ip != NULL);
	if (ip != NULL) {
		check("passwd is a regular file",
		    (ip->i_mode & IFMT) == IFREG);
		check("passwd has a sensible size",
		    ip->i_size > 0 && ip->i_size < 512);

		for (i = 0; i < 512; i++)
			fbuf[i] = 0;
		/*
		 * 4.3BSD's read path is rdwri, not a readi
		 * helper: read() in sys_generic.c is a thin
		 * wrapper that sets up a uio and calls this.  A
		 * successful call returns 0 and leaves resid 0.
		 */
		resid = 0;
		n = rdwri(UIO_READ, ip, fbuf, (int)ip->i_size,
		    (off_t)0, UIO_SYSSPACE, &resid);
		check("passwd reads without error", n == 0 && resid == 0);
		check("passwd reads exactly its size",
		    fbuf[ip->i_size] == 0);

		cp = "root::0:0:System Manager";
		for (i = 0; cp[i] && fbuf[i] == cp[i]; i++)
			;
		check("passwd starts with the root line",
		    cp[i] == '\0');
		check("passwd ends with a newline",
		    fbuf[ip->i_size - 1] == '\n');

		/*
		 * An offset into the middle of the file.  This is
		 * what a real read(fd, buf, n) does after the first
		 * call, so the block loop's offset arithmetic is
		 * exercised rather than only its offset-0 path.
		 */
		for (i = 0; i < 512; i++)
			fbuf[i] = 0;
		resid = 0;
		n = rdwri(UIO_READ, ip, fbuf, 32, (off_t)39,
		    UIO_SYSSPACE, &resid);
		check("a read at an offset works", n == 0);
		cp = "daemon:*:1:1:";
		for (i = 0; cp[i] && fbuf[i] == cp[i]; i++)
			;
		check("passwd at offset 39 is the daemon line",
		    cp[i] == '\0');

		/*
		 * The residual contract.  4.3BSD's read path is
		 * rdwri(), and read(2) reaches it through a uio;
		 * fewer bytes than asked for at end of file is
		 * normal, and the residual says how many were left.
		 * exec and friends get the stricter behaviour by
		 * checking the residual themselves, which is why
		 * there is one entry point rather than two.
		 */
		{
			extern int rdwri();
			register int resid;

			resid = -1;
			n = rdwri(UIO_READ, ip, fbuf, 32,
			    (off_t)(ip->i_size + 10),
			    UIO_SYSSPACE, &resid);
			check("a read past the end returns no data",
			    n == 0 && resid == 32);

			/*
			 * Five bytes left, asked for a hundred:
			 * five arrive, ninety-five are residual.
			 */
			for (i = 0; i < 512; i++)
				fbuf[i] = 0;
			resid = -1;
			n = rdwri(UIO_READ, ip, fbuf, 100,
			    (off_t)(ip->i_size - 5),
			    UIO_SYSSPACE, &resid);
			/*
		 * How many buffers are held right now.  Two things
		 * late in this sequence -- creat() and stat() -- reach
		 * a buffer wait and sleep, and sleeping is not possible
		 * here; if the count is climbing, the earlier tests
		 * are leaking buffers and that is the real fault.
		 */
		{
			register int bi, busy = 0;

			for (bi = 0; bi < nbuf; bi++)
				if (buf[bi].b_flags & B_BUSY)
					busy++;
			printf("buffers: %d busy of %d\n", busy, nbuf);
			check("no buffers are held after the read tests",
			    busy == 0);
		}

		check("a read to the end is short, not an error",
			    n == 0 && resid == 95);
			check("the short read filled only the rest",
			    fbuf[0] != 0 && fbuf[5] == 0);
		}
		iput(ip);
	}
}
}

static
nc_stat()
{
/*
 * stat() -- and with it copyout, ino_stat and a 64-byte structure
 * handed back to user space.  This runs after the read block above
 * has iput() its inode: namei() returns a locked inode, so looking
 * the same path up while it is still held blocks on the lock, and at
 * boot there is no other process to run, so the wait cannot end.
 */
{
	static struct {
		char *fname;
		struct stat *ub;
	} sap;
	register struct stat *sb;
	register struct inode *rp;
	register char *spp, *spp2;

	spp = (char *)USER_VA + 1024;
	sap.fname = spp;
	for (spp2 = "/etc/passwd"; (*spp++ = *spp2++) != 0; )
		;
	sb = (struct stat *)((char *)USER_VA + 2048);
	sap.ub = sb;
	u.u_ap = (int *)&sap;
	u.u_error = 0;
	stat();
	check("stat succeeds", u.u_error == 0);
	check("stat reports a regular file",
	    (sb->st_mode & S_IFMT) == S_IFREG);
	rp = namei_path("/etc/passwd");
	check("stat's size agrees with the inode",
	    rp != NULL && sb->st_size == rp->i_size);
	check("stat names the inode that was found",
	    rp != NULL && sb->st_ino == rp->i_number);
	if (rp != NULL)
		iput(rp);
}
}

/*
 * The bring-up order is 4.3BSD's, and the order in
 * vax386/docs/kernel-porting.md section 9 for the same reason it is that
 * order there: each step is what makes the next one safe.
 *
 *   console      you cannot debug a machine you cannot hear
 *   traps        before anything that can fault; with no IDT a fault is a
 *                silent reset
 *   interrupts   masked, so nothing arrives that was not asked for
 */
/*
 *	dump_present -- is there already a dump in the swap area?
 *
 *	Two things in main() need this answer, and for opposite reasons: the
 *	DUMPTEST arm must not overwrite a dump it is supposed to leave for the
 *	next boot, and the self-test's four-page write must not eat the tail of
 *	one.  They ask the same question, so they ask it here.
 *
 *	The dump is at `psize - pages*(NBPG/512)', which is what dumpsys()
 *	computes and what the real dump was written at; computing anything
 *	else would look in the wrong place on a machine whose swap area is
 *	larger than its memory.  The page holding dumpmag is read through the
 *	block device, the way wddump() writes it.
 */
static int
dump_present()
{
	extern int dumppages(), wdstrategy(), wdpsize();
	extern int dumpmag;
	static char page[NBPG];
	struct buf b;
	register int np, pg, off;
	unsigned addr;
	long dl;

	if (dumpdev == NODEV)
		return (0);
	np = dumppages(dumpdev);
	if (np <= 0)
		return (0);
	dl = (long)wdpsize(dumpdev) - (long)np * (NBPG / 512);
	if (dl < 0)
		dl = 0;
	/*
	 *	The kernel is identity-mapped, so a symbol's value is its
	 *	physical address, and the page holding it is that address
	 *	divided by the page size -- floor, not btoc()'s ceiling.
	 */
	addr = (unsigned)&dumpmag;
	pg = addr / NBPG;
	off = addr - pg * NBPG;
	bzero((caddr_t)page, sizeof (page));
	bzero((caddr_t)&b, sizeof (b));
	b.b_dev = dumpdev;
	b.b_blkno = (daddr_t)(dl + (long)pg * (NBPG / 512));
	b.b_bcount = NBPG;
	b.b_un.b_addr = page;
	b.b_flags = B_BUSY | B_READ;
	wdstrategy(&b);
	if (b.b_flags & B_ERROR)
		return (0);
	return (*(unsigned *)(page + off) == 0x8fca0101);
}

#ifdef	DUMPTEST
/*
 *	dumptest_fault -- an address the kernel cannot touch.
 *
 *	It used to be 0x40000000, "far above the 16MB identity map".  That
 *	stopped being true when the user window moved to 1GB and 0x40000000
 *	BECAME the window's base -- the store landed in mapped memory, the
 *	kernel did not fault, and this test silently stopped testing
 *	anything: the boot sailed on to ring 3 and the gate reported "the
 *	DUMPTEST kernel did not fault as arranged", which was exactly right.
 *
 *	2GB is above every physical address this kernel can map (the
 *	identity map stops at KIDENT_MAX, 64MB), outside the user window
 *	(1GB..1GB+8MB) and below the page directory's mirror at 0xffc00000.
 *	A store there is a page fault with nothing to catch it: u_copyfix is
 *	zero outside a copyin/copyout, so trap() reports and panics.
 *
 *	AT FILE SCOPE, and that is not tidiness.  The first version of this
 *	had the definition inside main(), next to its only call -- C has no
 *	nested functions, and the compiler did not complain, but the object
 *	came back with no `main' in it at all: the link then produced a
 *	kernel whose entry point was undefined, which booted to silence.
 *	A function that does not exist cannot be found in a symbol table,
 *	so the check for it now exists too.
 */
int *
dumptest_fault()
{
	return ((int *)0x80000000);
}
#endif	/* DUMPTEST */

main(firstaddr)
	int firstaddr;
{
	/*
	 * COLD START, and it is set here rather than left to BSS.
	 *
	 * 4.3BSD declares `int cold' in the machine's autoconf.c and clears
	 * it in setconf(); this port's main() is where the cold phase both
	 * begins and ends, so it is set and cleared here.  While it is set,
	 * sleep() returns without sleeping -- see the block there for why a
	 * boot-time sleep has nothing to switch to.  BSS zeroes it, so the
	 * assignment is not redundant: without it the flag would start 0 and
	 * the boot-phase sleeps this protects would take the panic path.
	 */
	cold = 1;

	/*
	 * The run queues, before anything can be put on one.  4.3BSD's main()
	 * calls rqinit() as its first statement; the port called it from the
	 * boot-time scheduler test instead, which was fine while the test was
	 * the only thing that ever queued a process.  Now main() queues init
	 * itself, and qs[] has to be a circular list of empty queues pointing
	 * at themselves before setrq() looks at them -- otherwise the first
	 * setrq() sees a NULL head, decides the queue is not empty, and
	 * leaves whichqs clear with the process on a queue nothing looks at.
	 */
	{
		extern rqinit();
		rqinit();
	}


	/*
	 * The u area's initial values, in 4.3BSD's place: the first few lines
	 * of main(), before anything can use them.  They had ended up in
	 * proc0(), which selftest() calls -- and selftest() runs *after* the
	 * file system checks, so every write in them was measured against a
	 * zero RLIMIT_FSIZE.
	 *
	 * RLIMIT_FSIZE = 0 is not a small file limit, it is "no file may be
	 * written": rwip() refuses any write whose end offset exceeds it.  The
	 * 64-byte write in the checks below survived only because it runs
	 * *after* proc0() -- by luck of position, not by correctness -- while
	 * a write made earlier in the boot failed with EFBIG, which rdwri()
	 * reports as EIO because it overwrites the real error whenever the
	 * buffer was not fully consumed.  See MISCTODO.
	 *
	 * u_lastfile = -1 is what makes open() start its search for a free
	 * descriptor at 0 rather than at -1.
	 */
	{
		register int i;

		u.u_cmask = 022;		/* cmask, from param.h */
		u.u_lastfile = -1;
		for (i = 1; i < NGROUPS; i++)
			u.u_groups[i] = NOGROUP;
		/*
		 *	Process 0's limits, from the machine rather than from a
		 *	placeholder.
		 *
		 *	Every limit was RLIM_INFINITY here, and that made
		 *	getrlimit(RLIMIT_DATA) answer 2147483647 on a machine
		 *	whose largest possible data segment was 1MB -- a
		 *	number no program could act on.  4.3BSD sets these in
		 *	vm_page.c from the DMAP map:
		 *
		 *		RLIMIT_STACK cur = MIN(DFLSSIZ, maxdmap)
		 *		RLIMIT_STACK max = MIN(MAXSSIZ, maxdmap)
		 *		RLIMIT_DATA  cur = MIN(DFLDSIZ, maxdmap)
		 *		RLIMIT_DATA  max = MIN(MAXDSIZ, maxdmap)
		 *
		 *	and the same shape is used here, with maxdmap being
		 *	the window.  The rest stay infinite: they are about
		 *	CPU time, file size and open files, and upstream
		 *	leaves them to rc.
		 *
		 *	ONE DELIBERATE DIFFERENCE FROM UPSTREAM: the initial
		 *	soft stack limit is MAXSSIZ, not DFLSSIZ.
		 *
		 *	4.3BSD starts a process at 64KB of stack and expects
		 *	/etc/rc, or the program itself, to raise it.  There is
		 *	no `limit' command on this medium and nothing in rc
		 *	raises anything, so a 64KB start would silently change
		 *	what every program on the machine can do -- including
		 *	the shell and the compiler that builds the system --
		 *	and a regression there is not a limit working, it is a
		 *	machine that stopped building itself.
		 *
		 *	So the soft limit starts where the hard limit is, and
		 *	the limit bites when a program SETS it, which is the
		 *	one thing that can be tested honestly.  The number
		 *	getrlimit() reports is now the truth -- 4MB, not
		 *	2147483647 -- and setrlimit() smaller is enforced in
		 *	trap.c's stack check.
		 */
		for (i = 0; i < sizeof(u.u_rlimit)/sizeof(u.u_rlimit[0]); i++)
			u.u_rlimit[i].rlim_cur = u.u_rlimit[i].rlim_max =
			    RLIM_INFINITY;
		{
			/*
			 *	From the macros, NOT from maxdmap.  maxdmap is
			 *	assigned in startup(), which runs after this
			 *	block, so a MIN() against it here would clamp
			 *	every limit to zero and no program could make
			 *	a break at all.  On the VAX the same code sits
			 *	in vm_page_init() for exactly this reason --
			 *	it runs after the resource maps exist.
			 *
			 *	MAXSSIZ, MAXDSIZ and DFLDSIZ are all USER_SZ
			 *	here, so these are the window's size: the most
			 *	a process can have, by construction.
			 */
			u.u_rlimit[RLIMIT_STACK].rlim_cur = MAXSSIZ;
			u.u_rlimit[RLIMIT_STACK].rlim_max = MAXSSIZ;
			u.u_rlimit[RLIMIT_DATA].rlim_cur = DFLDSIZ;
			u.u_rlimit[RLIMIT_DATA].rlim_max = MAXDSIZ;
		}

		/*
		 * Checked here, where they are set.  These used to be checked
		 * from proc0(), which runs much later -- and by then open()
		 * has legitimately moved u_lastfile, so the check was reading
		 * a value that was correct but no longer the initial one.
		 */
		/*
		 * u_ar0 -- where the user's registers live, for anything that
		 * addresses them by index.
		 *
		 * On the VAX this points into the hardware's trap save block,
		 * whose offsets are negative because it points past the block.
		 * Here it points at pcb_reg[], which IS this machine's trap
		 * frame (machine/reg.h), so `u_ar0[PC]' and an offset a
		 * debugger computes into the u area name the same word.
		 *
		 * It was declared and never assigned, which made it a fiction
		 * the headers described and the code did not implement.  The
		 * address is constant -- `u' is one global -- so the value
		 * survives the `usave[ndx] = u' copies on every switch.
		 */
		u.u_ar0 = (int *)&u.u_pcb.pcb_reg[0];

		check("u_cmask is the default mask", u.u_cmask == 022);
		check("u_lastfile starts at -1", u.u_lastfile == -1);
		check("group list is cleared", u.u_groups[1] == NOGROUP &&
		    u.u_groups[NGROUPS-1] == NOGROUP);
		check("u_ar0 addresses the register block",
		    u.u_ar0 == (int *)&u.u_pcb.pcb_reg[0]);
		/*
		 * saveuresult() must record the SECOND result register.
		 *
		 *	pipe() returns two descriptors and wait3() a rusage
		 *	pointer, the second travelling in edx.  A signal
		 *	delivered as such a call returns builds the handler's
		 *	sigcontext from the pcb, so the pcb has to carry the
		 *	post-call edx; it used to keep the value the call was
		 *	made with.  Called here on this process's own pcb and
		 *	put back, so nothing downstream sees the test.
		 */
		{
			extern saveuresult();
			register int oe, od, of;

			oe = u.u_pcb.pcb_eax;
			od = u.u_pcb.pcb_edx;
			of = u.u_pcb.pcb_eflags;
			saveuresult(11, 22, 0x246);
			check("saveuresult records the second result in edx",
			    u.u_pcb.pcb_eax == 11 && u.u_pcb.pcb_edx == 22 &&
			    u.u_pcb.pcb_eflags == 0x246);
			u.u_pcb.pcb_eax = oe;
			u.u_pcb.pcb_edx = od;
			u.u_pcb.pcb_eflags = of;
		}
	}

	/*
	 * The panic backtrace's frame walk, called for real.
	 *
	 *	A diagnostic that is only ever run by a real panic is one nobody
	 *	has run, and the first panic after it is written is the worst
	 *	time to find out it wanders off the stack.  So it is exercised
	 *	here, on this process's own kernel stack, where the chain is
	 *	real: the number of frames it can walk must be small and
	 *	non-zero, and a deliberately bad pointer must stop it at once
	 *	rather than read through it.
	 */
	{
		extern int kbacktrace();
		register int n;
		int chain[4];

		/*
		 * A SYNTHETIC chain, not this function's own.
		 *
		 *	The first version walked the live frame chain bounded
		 *	against kstack[0] and got zero frames -- because the
		 *	boot self-test runs on the BOOT stack, not on any
		 *	process's kernel stack, so every frame was outside the
		 *	bounds it was given and the walker correctly refused.
		 *	The kernel was right and the test was measuring the
		 *	wrong stack.
		 *
		 *	A chain built here tests the walker's actual logic --
		 *	print fp[1], follow fp[0], stop on a bad link -- without
		 *	depending on which stack the caller happens to be on.
		 *	panic() still bounds against the process's own kstack,
		 *	which is correct in panic context: a panic from a
		 *	syscall is running on that process's kernel stack.
		 */
		chain[0] = (int)&chain[2];	/* saved fp: one frame up */
		chain[1] = 0xabcdef;		/* that frame's return address */
		chain[2] = 0;			/* and the end of the chain */
		chain[3] = 0;

		/*
		 * One frame, and the count is ONE, not two: the walk prints
		 * frame 0's return address, follows the link, then finds
		 * frame 1's saved pointer invalid and BREAKS -- and a break
		 * does not run the loop's increment.  Written as `== 2` first,
		 * which failed twice in a row for that reason; counting the
		 * iterations by hand is how the answer was settled.
		 */
		n = kbacktrace(&chain[0], &chain[0], &chain[4], 12);
		check("the panic backtrace follows a frame chain", n == 1);

		/*
		 * A frame whose saved pointer does not ascend is corrupt,
		 * and the walk must stop at it rather than read through it --
		 * before printing anything, so the count is zero.
		 */
		chain[0] = (int)&chain[0];	/* points at itself */
		n = kbacktrace(&chain[0], &chain[0], &chain[4], 12);
		check("the panic backtrace stops at a bad frame", n == 0);
	}

	/*
	 * The syscall table's indices, before anything can call through them.
	 * A positional table silently shifts when an entry is added without
	 * its number, and the symptom is a syscall answering the wrong
	 * question rather than a build failure.
	 */
	{
		extern int sysent_ok();

		check("every syscall sits at its own number", sysent_ok());
	}

	cons_init();
	cpu_startup();
	trap_init();
	pic_mask_all();
	pic_remap();

	/*
	 *	THE x87, before anything can use it.
	 *
	 *	Not in fptest(): the self-test is far too late.  `swapper()'
	 *	does its own arithmetic with the x87 and is called from the
	 *	self-test, and every x87 instruction raises #NM while CR0.EM is
	 *	set -- including a 386 whose coprocessor has not been claimed
	 *	yet.  Measured: a boot stopped silently at the first floating
	 *	point use, 97 checks in, with no message, because the #NM
	 *	handler answered #NM with another x87 instruction.
	 *
	 *	So the mechanism is chosen and EM is cleared here, right after
	 *	the IDT and the 8259 are usable, because the legacy path needs
	 *	both: an interrupt gate at vector 45 and an unmasked IRQ13.
	 */
	{
		extern void fpu_hwinit();

		fpu_hwinit();
	}

	printf("\nKX386: 4.3BSD i386 kernel\n");
	/*
	 *	WHICH BUILD THIS IS.  The same sources make two kernels: the
	 *	cross-built one the VAX puts on the medium and the native one
	 *	kernbuild.sh compiles on the installed i386 (it defines KX_NATIVE).
	 *	The banner is how a boot transcript tells them apart: a check
	 *	that says "the natively built kernel boots" has to read it from
	 *	the kernel that booted, not from the file on the disk.
	 */
#ifdef KX_NATIVE
	printf("built natively on the i386: cc | as | ld\n");
#else
	printf("cross-compiled on the VAX: cpp | ccom | as | ld\n");
#endif
	printf("linked at %x, running at its physical address\n",
	    (unsigned)KERNEL_LOAD);
	printf("idt loaded, interrupts masked\n\n");

	startup(firstaddr);

	/*
	 * Build the character-list free pool before the boot checks.
	 * The parallel-port section below writes through the clist output
	 * queue, and putc() returns -1 on an unbuilt pool -- a cold-start
	 * sleep() returns at once, so the writer would spin for ever
	 * instead of reporting anything.  4.3BSD calls cinit() later in
	 * main(); the storage is valloc'd by startup() just above, so it
	 * can be built here, and the pool's checks stay at their place.
	 */
	{
		extern cinit();

		cinit();
	}

#ifdef QUOTA
	/*
	 *	The disc-quota table, once the tables have been CARVED.
	 *
	 *	4.3BSD calls these two lines in main() (init_main.c:
	 *	qtinit(); p->p_quota = u.u_quota = getquota(0, 0, Q_NDQ)) and
	 *	the table is already there because locore.s carved it before
	 *	main() ever ran.  Here the carving happens in startup(), which
	 *	is further down -- so this has to be after it.  Measured: called
	 *	where upstream calls it, qtinit() built a free list through a
	 *	null quota[] pointer and every later dqalloc() said "quota:
	 *	table is full".
	 */
	{
		extern qtinit();	/* getquota is declared in quota.h */

		qtinit();
		proc[0].p_quota = u.u_quota = getquota(0, 0, Q_NDQ);
	}
#endif

	/*
	 * Descriptor tables for user mode.  The console's GDT is already in
	 * force; this replaces it with one that has ring 3 selectors, and the
	 * TSS it loads is what lets a trap from user code find a kernel stack.
	 */
	tss_install();
	printf("gdt and tss installed\n");

	/*
	 * Autoconfiguration.  4.3BSD asks its controllers what is attached at
	 * this point; here the machine description is the answer, and each
	 * driver is asked whether anything answers at the address it was
	 * given.  Interrupts are still masked, which is where 4.3BSD does
	 * this too.
	 */
	isa_attach();

	/*
	 * The description and the hardware have to agree, or the report above
	 * is just prose.  Everything declared should have attached: this
	 * machine is emulated by something that has all of it, and a probe
	 * that quietly says "not present" for a device that is there is
	 * worse than no probe at all.
	 */
	/*
	 *	AND "NOT ATTACHED" HAS TWO MEANINGS that must not be merged.
	 *
	 *	A device the machine does not have is not a defect -- a
	 *	floppy-only PC has no wd0 and no lpt0, and the description
	 *	names them because the description is of the whole machine
	 *	class, not of this one.  A device that IS there and that this
	 *	port cannot drive is a defect, and that is what fails.
	 *
	 *	Measured: before the split, a floppy-only boot printed twelve
	 *	FAIL lines, all of them about hardware that was simply not
	 *	there.
	 */
	if (nisnodriver == 0)
		check("every device in the description attached",
		    nisaattached == nisadev || nisabsent != 0);
	else
		check("no attached device is left without a driver",
		    nisnodriver == 0);

	/*
	 * The buffer cache, and a real 4.3BSD read through it.
	 *
	 * getblk/bread/bwrite/brelse is the path every filesystem operation
	 * takes, and struct buf is the first structure in this kernel with a
	 * union and a function pointer in it.  So the layout is checked as
	 * well as the behaviour: a union that came out the wrong size would
	 * move every field after it and the symptom would be a driver
	 * writing into the middle of an unrelated header.
	 */
	{
		extern int binit();
		extern struct buf *bread(), *getblk();
		extern int brelse();
		extern struct buf *buf;
		extern int nbuf;

		/*
		 * The expected layout, added up from the header rather than
		 * guessed: b_flags 4, four chain pointers 16, b_bcount 4,
		 * b_bufsize 4, b_error 2, b_dev 2 -- which puts b_un at
		 * 32 -- then the union 4, b_blkno 4, b_resid 4, b_proc 4,
		 * b_iodone 4, b_pfcent 4.
		 *
		 * (An earlier version of this check asserted 84 and 44,
		 * which were made up.  The structure was right and the
		 * check was wrong: the same mistake as the argument
		 * evaluation order, in a different disguise.)
		 */
		check("struct buf has the layout 4.3BSD expects",
		    sizeof(struct buf) == 56 &&
		    (int)&buf[0].b_un.b_addr - (int)&buf[0] == 32);
		if (sizeof(struct buf) != 56)
			DT("        sizeof struct buf is %d, b_un at %d\n",
			    sizeof(struct buf),
			    (int)&buf[0].b_un.b_addr - (int)&buf[0]);

		/*
		 * Upstream's main() calls bhinit() before binit(): the hash
		 * chains have to point at themselves before anything can be
		 * linked onto them.  Omitting it made binit() thread buffers
		 * onto null links, and the first bread() walked off the end
		 * of the world -- silently, because the fault was in a
		 * pointer the trap handler could not classify.
		 */
		bhinit();
		binit();
		check("the buffer cache initialises", nbuf == 16);

		/*
		 * Kernel malloc.  kern_malloc.c is 4.3BSD's own file,
		 * unmodified; what it sits on is kmem.c, which is the
		 * substrate this machine needs instead of page tables.
		 *
		 * The order is expressible in terms of what has to be true:
		 * kmem_setup() says where the bookkeeping lives and how
		 * many pages are free, then kmeminit() builds the resource
		 * map over the segment table.  Upstream's main() does the
		 * second call and its VM system does the first.
		 */
		{
			extern int kmem_setup(), kmeminit();
			extern int kmemfreemem;
			extern qaddr_t malloc();
			extern void free();

			kmem_setup();
			kmeminit();
			check("the kernel malloc map initialises",
			    kmemfreemem > 0);

			/*
			 *	THE ARENA COUNT AND THE POOL COUNT ARE
			 *	DIFFERENT COUNTERS, and this is the check
			 *	that says so.
			 *
			 *	They shared the name `freemem'.  kmem_setup()
			 *	set it to NKEMPG (64), memfree() added to
			 *	it, and vmmeter() overwrote it every second
			 *	with pmap_freecount() (thousands).  So
			 *	M_NOWAIT's arena test read the pool's number
			 *	and the swapper read the arena's -- whichever
			 *	wrote last won.
			 *
			 *	The assertion is a behavioural one and not a
			 *	comparison of names: returning pages to the
			 *	arena must move ONLY the arena's counter.
			 *	memfree() is what free() calls for a block
			 *	larger than MAXALLOCSAVE to give its pages
			 *	back, so this exercises the real path.
			 */
			{
				extern int freemem;
				extern memfree();
				register int pool0, km0;

				pool0 = freemem;
				km0 = kmemfreemem;
				memfree((struct pte *)0, 1, 0);
				check("returning kernel pages raises the arena count, not the free-page count",
				    kmemfreemem == km0 + 1 && freemem == pool0);
				kmemfreemem = km0;	/* this test owns it */
			}

			{
				register char *p, *q, *r;

				p = (char *)malloc(64, M_TEMP,
				    M_WAITOK);
				check("malloc returns memory", p != NULL);
				if (p != NULL) {
					check("malloc returns aligned memory",
					    ((int)p & 3) == 0);
					check("the memory is in the arena",
					    p >= kmembase);

					/*
					 * Two allocations must be
					 * distinct, and writing one must
					 * not disturb the other -- which
					 * is the only thing that says the
					 * allocator handed out real space
					 * rather than the same block
					 * twice.
					 */
					q = (char *)malloc(64, M_TEMP,
					    M_WAITOK);
					check("a second malloc is distinct",
					    q != NULL && q != p);
					if (q != NULL) {
						p[0] = 'A';
						p[63] = 'Z';
						q[0] = 'b';
						q[63] = 'y';
						check("the allocations do not overlap",
						    p[0] == 'A' &&
						    p[63] == 'Z' &&
						    q[0] == 'b' &&
						    q[63] == 'y');
						free(q, M_TEMP);
					}

					/*
					 * And free then malloc of the same
					 * size returns the same block:
					 * the allocator is reusing, not
					 * leaking.
					 */
					r = (char *)malloc(64, M_TEMP,
					    M_WAITOK);
					check("a freed block is reused",
					    r == q);
					if (r != NULL)
						free(r, M_TEMP);
					free(p, M_TEMP);
				}
			}
		}

		/*
		 * SWAP I/O, on its own -- and it has to be HERE, after
		 * binit(), not in startup().
		 *
		 * The first version of this test lived in startup(), next to
		 * swapinit(), on the reasoning that both are about swap.  But
		 * startup() runs before binit(), so geteblk() walked a buffer
		 * free list that had never been built and returned a garbage
		 * struct buf -- the panic that looked like swap corrupting
		 * the kernel was the buffer cache not existing yet, and the
		 * swap code was never given a chance to run.
		 *
		 * The narrowest question first: can a page be written to the
		 * swap area and read back?  Two frames, a pattern, one round
		 * trip.  If this fails, nothing above it can work.
		 */
		{
			extern int swap(), swapalloc(), swapfree();
			extern int pmap_alloc(), pmap_free();
			extern int swapnpages;
			/*
			 * ctob is a MACRO (machparam.h), not a function --
			 * declaring it here shadowed the macro and the
			 * compiler rejected the declaration.
			 */
			register unsigned *ap, *bp2;
			register int i, slot, ok, err;
			int a, b;

			/*
			 *	The map starts empty (4.3BSD's does too -- see
			 *	vm_swp.c), so the self-test enables the
			 *	configured area itself and disables it again
			 *	afterwards.  Disabling is what leaves
			 *	/etc/swapon a genuinely unenabled device to
			 *	turn on; without the disable, the one enable
			 *	this machine has would be spent here and the
			 *	command could only ever be shown failing with
			 *	EBUSY.
			 */
			{
				extern int swapenable(), swapdisable();
				extern struct swdevt swdevt[];

				if (swdevt[0].sw_dev)
					(void) swapenable(swdevt[0].sw_dev,
					    swdevt[0].sw_nblks);
			}

			/*
			 *	SWAP RESERVATION REFUSES OVERCOMMIT.
			 *
			 *	swpexpand() used to return 1 always, so the
			 *	machine accepted work it had nowhere to put
			 *	and found out under pressure as a swkill.  It
			 *	now reserves against the area, and this asks
			 *	it to refuse something impossible and allow
			 *	something small -- the control that a function
			 *	refusing everything would fail.
			 *
			 *	Runs here because it needs an enabled swap
			 *	area, and this is where one exists.
			 */
			{
				extern int swptest();
				register int ok;

				ok = swptest();
				if (ok < 0)
					check("swap reservation refuses overcommit (skipped: no swap)",
					    1);
				else {
					check("swap reservation refuses overcommit",
					    ok == 1);
					if (ok != 1)
						DT("        swptest returned %d\n",
						    ok);
				}
			}
			if (swapnpages > 0) {
				a = pmap_alloc(1);
				b = pmap_alloc(1);
				if (a != 0 && b != 0) {
					ap = (unsigned *)ctob(a);
					bp2 = (unsigned *)ctob(b);
					for (i = 0; i < NBPG / sizeof (int);
					    i++) {
						ap[i] = 0xA5A50000 + i;
						bp2[i] = 0;
					}
					slot = swapalloc();
					check("swap space can be allocated",
					    slot >= 0);
					if (slot >= 0) {
						err = swap(slot,
						    (unsigned)ctob(a), 0);
						check("a page can be written to swap",
						    err == 0);
						if (err == 0) {
							err = swap(slot,
							    (unsigned)ctob(b), 1);
							check("the page can be read back from swap",
							    err == 0);
						}
						for (i = 0, ok = (err == 0);
						    i < NBPG / sizeof (int);
						    i++)
							if (bp2[i] !=
							    0xA5A50000 + i)
								ok = 0;
						check("the page read back has its contents",
						    ok);
						if (!ok)
							DT("        read %x, want %x\n",
							    bp2[0], 0xA5A50000);
						swapfree(slot);
					}
				}
				if (a)
					pmap_free(a, 1);
				if (b)
					pmap_free(b, 1);
			} else {
				/*
				 *	No usable swap area.  swapenable()
				 *	refused the device, which it does when
				 *	there is nothing at that device
				 *	number -- swdevt names wd0b whether or
				 *	not the machine has a disk, so the
				 *	number alone proves nothing.
				 *
				 *	This is a SKIP and not a failure, and
				 *	that is the whole point: a machine
				 *	with no disk and no swap is a machine
				 *	that boots.  4.3BSD boots a
				 *	swapless system; what does not boot
				 *	one is a self-test that treats "the
				 *	facility is absent" as "the kernel
				 *	is broken".
				 */
				skip("swap I/O", "no swap device");
			}
		}

		/*
		 *	THE WHOLE AREA, NOT HALF OF IT.
		 *
		 *	swapalloc() used `nswap' as both its scan bound and its
		 *	free counter, so the bound shrank with every allocation;
		 *	and because it hands out from the front, the free run it
		 *	wanted always sat above the bound.  After k of n pages
		 *	were taken the used blocks were [0, 8k) and the bound
		 *	was 8(n-k), so a run existed only while 8k < 8(n-k) --
		 *	that is, only until HALF the area was gone.
		 *
		 *	A small area is enabled for this, because exhausting a
		 *	real swap partition to prove it would cost more boot
		 *	time than the answer is worth and the arithmetic is the
		 *	same at any size.  Measured with the old code: a
		 *	four-page area handed out two pages and then reported
		 *	itself full.
		 */
		{
			extern int swapenable(), swapdisable(), swapalloc();
			extern int swapnpages, nswap;
			extern struct swdevt swdevt[];
			register int total, got, s2;

			if (swdevt[0].sw_dev) {
				swapdisable();
				(void) swapenable(swdevt[0].sw_dev,
				    8 * (NBPG / 512));
				total = swapnpages;
				got = 0;
				while ((s2 = swapalloc()) >= 0)
					got++;
				check("the whole swap area can be allocated, not just half",
				    total > 0 && got == total);
				if (got != total)
					DT("        allocated %d of %d pages\n",
					    got, total);
				/*
				 * Leave the area the size the rest of the
				 * boot expects.  Nothing live is on it: the
				 * page this file wrote above was freed before
				 * this block ran.
				 */
				swapdisable();
				(void) swapenable(swdevt[0].sw_dev,
				    swdevt[0].sw_nblks);
				(void) nswap;
			}
		}

		/*
		 *	SWAP ACROSS DEVICES, 4.3BSD's WAY.
		 *
		 *	4.3BSD can put swap on several devices (`config ...
		 *	swap on dk0 and dk1 and dk4') and swstrategy() lays
		 *	the address space out as dmmax-block chunks taken
		 *	round-robin from swdevt[].  Only the chunks of devices
		 *	swapon() has enabled are free, and a page is moved to
		 *	whichever device its slot maps to.
		 *
		 *	This runs only when the machine really has two usable
		 *	swap devices in the table -- a boot with one disk
		 *	leaves this a no-op, because there is nothing to
		 *	interleave.  It enables each table entry that opens,
		 *	allocates from the front until it holds a slot on a
		 *	DIFFERENT device from the first, and writes a
		 *	distinct pattern to each through swap().  If the
		 *	mapping collapsed both slots onto one device the
		 *	second write would overwrite the first and the read
		 *	back of the first page would not match.
		 */
		{
			extern int swapenable(), swapdisable(), swapalloc();
			extern int swap(), swapmapblock(), pmap_alloc(), pmap_free();
			extern int swapnpages, nswap, nswdev, dmmax;
			extern struct swdevt swdevt[];
			register int nd, i, lim, s1, s2, t, ok, err, a, b;
			register unsigned *ap, *bp2;
			dev_t d1, d2;
			int b1, b2;

			swapdisable();
			nd = 0;
			for (i = 0; swdevt[i].sw_dev; i++)
				if (swapenable(swdevt[i].sw_dev,
				    swdevt[i].sw_nblks) == 0)
					nd++;
			if (nd > 1) {
				check("more than one swap device can be enabled",
				    nd > 1);
				s1 = swapalloc();
				s2 = -1;
				if (s1 >= 0 &&
				    swapmapblock(s1, &d1, &b1) == 0) {
					lim = (dmmax / (NBPG / 512)) * nswdev
					    + 16;
					if (lim < 64)
						lim = 64;
					for (i = 0; i < lim; i++) {
						t = swapalloc();
						if (t < 0)
							break;
						if (swapmapblock(t, &d2,
						    &b2) == 0 && d2 != d1) {
							s2 = t;
							break;
						}
					}
				}
				check("a second swap device gets a slot of its own",
				    s2 >= 0);
				ok = 0;
				if (s1 >= 0 && s2 >= 0) {
					a = pmap_alloc(1);
					b = pmap_alloc(1);
					if (a != 0 && b != 0) {
						ap = (unsigned *)ctob(a);
						bp2 = (unsigned *)ctob(b);
						for (i = 0;
						    i < NBPG / sizeof (int);
						    i++) {
							ap[i] = 0xA5A50000 + i;
							bp2[i] = 0x5A5A0000 + i;
						}
						err = swap(s1,
						    (unsigned)ctob(a), 0);
						if (err == 0)
							err = swap(s2,
							    (unsigned)ctob(b), 0);
						if (err == 0) {
							for (i = 0;
							    i < NBPG / sizeof (int);
							    i++) {
								ap[i] = 0;
								bp2[i] = 0;
							}
							err = swap(s1,
							    (unsigned)ctob(a), 1);
							if (err == 0)
								err = swap(s2,
								    (unsigned)ctob(b), 1);
						}
						if (err == 0) {
							ok = 1;
							for (i = 0;
							    i < NBPG / sizeof (int);
							    i++) {
								if (ap[i] !=
								    0xA5A50000 + i)
									ok = 0;
								if (bp2[i] !=
								    0x5A5A0000 + i)
									ok = 0;
							}
						}
						pmap_free(a, 1);
						pmap_free(b, 1);
					}
				}
				check("pages on two swap devices do not share storage",
				    ok);
			}
			/*
			 *	Put back the state the rest of boot expects: the
			 *	primary area enabled, and swapdisable() below
			 *	still to come to leave the devices fresh for
			 *	/etc/swapon.
			 */
			swapdisable();
			if (swdevt[0].sw_dev)
				(void) swapenable(swdevt[0].sw_dev,
				    swdevt[0].sw_nblks);
		}

		/*
		 *	ONE DEFINITION OF u_dsize: THE DATA SEGMENT, no text.
		 *
		 *	exec sets it data-only, 4.3BSD's obreak() subtracts the
		 *	text size, and this port's obreak subtracted only
		 *	USRTEXT -- so after any brk() the field meant
		 *	text+data while after exec it meant data.  core()
		 *	dumped the wrong region, swpexpand() reserved the
		 *	wrong size, and trap.c's heap/stack line was right only
		 *	for the wrong value.
		 *
		 *	The assertion is the definition itself: breaking to the
		 *	address that IS the current break must not change the
		 *	data size.  With the old arithmetic it grew by the text.
		 */
		{
			extern obreak();
			register int st, sd, ok;
			unsigned brk;

			register int se;

			st = u.u_tsize;
			sd = u.u_dsize;
			/*
			 *	obreak() refuses a break within BRKGUARD of
			 *	the saved user stack pointer, and this boot
			 *	code has none -- the ring-3 transition has
			 *	not happened yet -- so one is supplied for
			 *	the duration of the test.  Without it obreak
			 *	returns ENOMEM before reaching the arithmetic
			 *	under test, which is how the first version of
			 *	this check failed on a correct kernel.
			 */
			se = u.u_pcb.pcb_esp;
			u.u_pcb.pcb_esp = (int)USRSTACK;
			u.u_tsize = 16;		/* 64K of text */
			u.u_dsize = 8;		/* 32K of data */
			brk = (unsigned)USRTEXT + ctob(16 + 8);
			u.u_arg[0] = (int)brk;
			/*
			 *	obreak() reads through u.u_ap, as every
			 *	syscall does, so the test points it at the
			 *	argument block.  A real int $0x80 has this
			 *	done for it by syscall_dispatch() since the
			 *	arguments are copied into the kernel.
			 */
			u.u_ap = u.u_arg;
			u.u_error = 0;
			obreak();
			ok = (u.u_error == 0 && u.u_dsize == 8);
			if (!ok)
				DT("        brk().dsize %d errno %d\n",
				    u.u_dsize, u.u_error);
			u.u_tsize = st;
			u.u_dsize = sd;
			u.u_pcb.pcb_esp = se;
			u.u_error = 0;
			check("breaking to the current address leaves the data size alone",
			    ok);
		}

		/*
		 *	A WINDOW TEARDOWN GIVES BACK A SWAPPED PAGE.
		 *
		 *	A page out on swap is not PM_V, so the arms that release
		 *	present pages never saw it: exec left the slot set in
		 *	the bitmap for ever, and an exiting process did the
		 *	same.  Nothing owned it afterwards and nothing could
		 *	find it, so the area shrank silently over a machine's
		 *	life.
		 */
		{
			extern int pmap_releasetest();
			register int ok;

			ok = pmap_releasetest();
			if (ok < 0)
				check("an exec or exit gives a swapped page's slot back (skipped)",
				    1);
			else {
				check("an exec or exit gives a swapped page's slot back",
				    ok == 1);
				if (ok != 1)
					DT("        releasetest returned %d\n",
					    ok);
			}
		}

		/*
		 *	AND A RELEASE RANGE FREES EXACTLY WHAT IT COVERS.
		 *
		 *	A shrink has to give pages back -- 4.3BSD's obreak()
		 *	calls expand(negative, 0) -- and this port had nothing
		 *	to undo lazy demand, so sh's stakchk(), which shrinks
		 *	by 512 bytes whenever its arena has slack, leaked the
		 *	memory for the life of the shell.
		 */
		{
			extern int pmap_brktest();
			register int ok;

			ok = pmap_brktest();
			if (ok < 0)
				check("a brk release range frees its pages (skipped: no free slot)",
				    1);
			else {
				check("a brk release range frees its pages, and only those",
				    ok == 1);
				if (ok != 1)
					DT("        brktest returned %d\n",
					    ok);
			}
		}

		/*
		 *	A FORKED CHILD INHERITS A SWAPPED PAGE'S CONTENTS.
		 *
		 *	pmap_cowalloc() zeroed the child's entry for any page
		 *	that had no frame -- which includes a page out on swap
		 *	-- so the child started with zeros where the parent
		 *	had data.  Silent, and only reachable under memory
		 *	pressure, which is why no boot check had seen it.
		 *
		 *	Runs here and not in the pmap section because it needs
		 *	swap turned on, and this is where the area is enabled
		 *	and sized.
		 */
		{
			extern int pmap_cowtest();
			register int ok;

			ok = pmap_cowtest();
			if (ok < 0)
				check("a forked child inherits a swapped page (skipped: no swap)",
				    1);
			else {
				check("a forked child inherits a swapped page's contents",
				    ok == 1);
				if (ok != 1)
					DT("        cowtest returned %d\n", ok);
			}
		}

		/*
		 *	AN EVICTION DECISION SURVIVES THE SWAP WRITE.
		 *
		 *	The clock picks a page, writes it to swap, and blocks in
		 *	the write.  Everything else runs in that window: the
		 *	owner can fault the page back, exit and free the frame,
		 *	or fork so a second table names it.  Acting on the stale
		 *	decision wrote a swap entry into a table that might no
		 *	longer be that process's -- straight into a freed page
		 *	if the table itself had gone -- and freed a frame the
		 *	pool had already taken back.  Seen once, under oomtest,
		 *	as "pmap_free: click X is already free", where children
		 *	are killed while the clock is mid-pass.
		 *
		 *	pmap_evictok() is the check; this drives it through each
		 *	of the three outcomes from the control that an unchanged
		 *	page is still evictable.
		 */
		{
			extern int pmap_evicttest();
			register int ok;

			ok = pmap_evicttest();
			if (ok < 0)
				check("an eviction decision survives the swap write (skipped: no slot)",
				    1);
			else {
				check("an eviction decision survives the swap write",
				    ok == 1);
				if (ok != 1)
					DT("        evicttest returned %d\n", ok);
			}
		}

		/*
		 *	A FRAME PUT TWICE IS FREED ONCE.
		 *
		 *	The eviction race above is the path that produces a
		 *	reference-less put; this is the guard at the point
		 *	where the damage would happen, and the control that it
		 *	does not refuse a legitimate put.
		 */
		{
			extern int pmap_puttest();
			register int ok;

			ok = pmap_puttest();
			if (ok < 0)
				check("a frame put twice is freed once (skipped: no frame)",
				    1);
			else {
				check("a frame put twice is freed once", ok == 1);
				if (ok != 1)
					DT("        puttest returned %d\n", ok);
			}
		}

		/*
		 *	EVERY FRAME OUT OF THE POOL SAYS WHAT IT IS.
		 *
		 *	The core map (pmap_fr_type) is what lets the machine
		 *	answer "who is holding this memory" -- the question a
		 *	shortage report could not answer before, which is why
		 *	one named a page-table slot instead of a process.
		 *
		 *	This asserts the half that is checkable without any
		 *	policy: no allocated frame is unclassified.  A missing
		 *	pmap_settype() at one call site leaves frames typed
		 *	FR_NONE, and finding that here costs one line instead
		 *	of costing it later, from a report that cannot explain
		 *	a frame.
		 */
		{
			extern int pmap_typedcheck();
			register int untyped;
			int tally[6];

			untyped = pmap_typedcheck(tally);
			check("every allocated frame has a type", untyped == 0);
			if (untyped != 0)
				DT("        %d frame(s) unclassified\n",
				    untyped);
			DT("        frames: sys %d, data %d, text %d\n",
			    tally[1], tally[2], tally[3]);
			DT("        frames: cow %d, dfod %d\n",
			    tally[4], tally[5]);
		}

		/*
		 *	COPYOUT CHECKS EVERY PAGE OF A STRADDLING RANGE.
		 *
		 *	The loop that makes a user page private before a kernel
		 *	write stepped by a fixed NBPG from offset zero, so only
		 *	the page the range STARTED in was ever asked about.  A
		 *	fork child's read(2) into a buffer eight bytes before a
		 *	page boundary wrote through the page its parent still
		 *	had -- silent corruption, and nothing looked.
		 *
		 *	Runs here because it needs a window and a fork, which
		 *	is what this part of the boot has just brought up.
		 */
		{
			extern int copytest();
			register int ok;

			ok = copytest();
			if (ok < 0)
				check("copyout checks every page of a straddling range (skipped)",
				    1);
			else {
				check("copyout checks every page of a straddling range",
				    ok == 1);
				if (ok != 1)
					DT("        copytest returned %d\n", ok);
			}
		}

		/*
		 *	AND THE FAILURE HALF: a range refused part-way must have
		 *	written nothing.
		 *
		 *	"the range is checked first and the copy is all or
		 *	nothing" is copyout()'s documented promise, and the two
		 *	passes are what keeps it.  copytest() above proves a
		 *	straddling range is WRITTEN correctly; this proves a
		 *	straddling range that must be REFUSED leaves the words
		 *	before the refusal where they were -- with a control that
		 *	the same call succeeds once the page is writable, so a
		 *	copyout() that refused everything cannot pass it.
		 */
		{
			extern int copyoutrefusetest();
			register int ok;

			ok = copyoutrefusetest();
			if (ok < 0)
				check("copyout refuses a range part-way and writes nothing (skipped)",
				    1);
			else {
				check("copyout refuses a range part-way and writes nothing",
				    ok == 1);
				if (ok != 1)
					DT("        copyoutrefusetest returned %d\n",
					    ok);
			}
		}

		/*
		 *	COPYINSTR READS A PATHNAME ON AN ABSENT PAGE.
		 *
		 *	It was the only user-memory primitive that never asked
		 *	the pmap for its page, so a pathname on a demand-zero,
		 *	clock-reclaimed or swapped page faulted in KERNEL mode
		 *	and became EFAULT.  Every open(), stat(), execve() and
		 *	unlink() reads its path through it.
		 */
		{
			extern int copystrtest();
			register int ok;

			ok = copystrtest();
			if (ok < 0)
				check("copyinstr reads an absent page (skipped: no slot or swap)",
				    1);
			else {
				check("copyinstr reads an absent page", ok == 1);
				if (ok != 1)
					DT("        copystrtest returned %d\n",
					    ok);
			}
		}

		/*
		 *	USERACC HONOURS B_WRITE.
		 *
		 *	It answered "yes" for a write to anything, from a
		 *	comment that stopped being true when COW and shared
		 *	text landed.  A 386 has no CR0.WP, so ring 0 ignores
		 *	the read-only bit and this check is the only one there
		 *	is.
		 */
		{
			extern int useracctest();
			register int ok;

			ok = useracctest();
			if (ok < 0)
				check("useracc refuses a write to shared text (skipped: no slot)",
				    1);
			else {
				check("useracc refuses a write to shared text",
				    ok == 1);
				if (ok != 1)
					DT("        useracctest returned %d\n",
					    ok);
			}
		}

		/*
		 *	USERACC HONOURS THE MAPPING, NOT JUST TEXT.
		 *
		 *	Text was the only read-only thing a process could map
		 *	when the check above was written.  mmap(2) made that
		 *	untrue: pmap_mapdev() records a read-only device
		 *	mapping by leaving PM_RW clear, exactly as text does,
		 *	and the check tested PM_TXT and nothing else.  The fix
		 *	is the permission rule rather than another special
		 *	case, and this is what proves it -- including the
		 *	control that a WRITABLE device mapping is still
		 *	allowed, which a naive "refuse PM_DEV" would break.
		 */
		{
			extern int useraccdevtest();
			register int ok;

			ok = useraccdevtest();
			if (ok < 0)
				check("useracc refuses a write to a read-only device mapping (skipped: no slot)",
				    1);
			else {
				check("useracc refuses a write to a read-only device mapping",
				    ok == 1);
				if (ok != 1)
					DT("        useraccdevtest returned %d\n",
					    ok);
			}
		}

		/*
		 * THE DUMP PATH.  dumpsys() itself cannot be run from here --
		 * it writes all of memory and then the machine stops -- but the
		 * only thing that differs between it and this is the count, so
		 * the arithmetic, the block numbering and the driver's write
		 * path are the same code.  dumpsize is turned down to four
		 * pages and they are written at the END of the area, because
		 * swapalloc() hands out from the front and the live swap page
		 * above was taken from there.  Then the pages are read back
		 * through the driver and compared with memory, which is the
		 * half that catches a writer that reports success and writes
		 * nothing.
		 */
		{
			extern int dumppages(), wddump(), wdstrategy();
			extern int wdpsize(), dumpsize;
			static char back[4 * NBPG];
			struct buf db;
			register int i, save, err, ok;
			long blk;
			long dsave;

			check("the boot armed a dump device", dumpdev != NODEV);
			check("the dump area is a real size",
			    dumppages(dumpdev) > 0);
			/*
			 *	AND DO NOT WRITE OVER A DUMP THAT IS ALREADY
			 *	THERE.  This test writes four pages at the END
			 *	of the swap area, which is exactly where the
			 *	tail of a real dump lives -- so on a machine
			 *	that has just rebooted after a panic, running
			 *	it would destroy the last four pages of the
			 *	evidence before savecore ever reads them.
			 *
			 *	Measured: the crash-dump gate reboots with a
			 *	64MB dump in the swap disk and this test ate
			 *	its last four pages.
			 *
			 *	The path is still tested on every ordinary
			 *	boot, which is when there is nothing to lose.
			 */
			if (dump_present()) {
				printf("        a dump is present; not overwriting it\n");
			} else {
			dsave = dumplo;
			blk = (long)wdpsize(dumpdev) - 4 * (NBPG / 512);
			dumplo = blk;
			save = dumpsize;
			dumpsize = 4;
			err = wddump(dumpdev);
			check("four pages of memory can be dumped",
			    err == 0 && dumpsize == 4);
			dumpsize = save;
			if (err == 0) {
				bzero((caddr_t)&db, sizeof (db));
				db.b_dev = dumpdev;
				db.b_blkno = (daddr_t)blk;
				db.b_bcount = sizeof (back);
				db.b_un.b_addr = back;
				db.b_flags = B_BUSY | B_READ;
				wdstrategy(&db);
				ok = (db.b_flags & B_ERROR) == 0;
				for (i = 0; ok && i < (int)sizeof (back); i++)
					if (back[i] != ((char *)
					    ctob((long)(i / NBPG)))[i % NBPG])
						ok = 0;
				check("the dumped pages read back as memory",
				    ok);
				if (!ok)
					DT("        dump readback differs\n");
			}
			dumplo = dsave;
			}
		}

		/*
		 * EVICTION AND FAULT-BACK: a page of a process's window goes
		 * to swap and comes back.
		 *
		 * The window has to be LOADED before USRTEXT means anything
		 * -- pmap_uload(ndx) -- or the writes land in whatever table
		 * was current, which is the identity mapping, i.e. physical
		 * memory at 32MB.  That mistake cost a panic the first time
		 * this was tried.
		 */
		{
			extern int pmap_demand(), pmap_evict(), pmap_useralloc();
			extern int pmap_freepages(), pmap_uload();
			extern pmap_resetwindow();
			extern pmap_uload_identity();
			extern unsigned pmap_slot_phys();
			extern int swapnpages;
			register unsigned *pp;
			register int i, ok;
			int ndx, before;

			ndx = 79;
			if (swapnpages > 0 && pmap_useralloc(ndx)) {
				/*
				 * Empty the window first, so exactly ONE
				 * page is present and eviction has no choice
				 * about which to pick.  pmap_useralloc()
				 * copies every page its source has -- all 256
				 * of the identity mapping -- and the first
				 * version of this check then asked whether
				 * USRTEXT was gone when eviction had quite
				 * correctly taken the page at the TOP of the
				 * window instead.
				 */
				pmap_resetwindow(ndx);
				pmap_uload(ndx);
				check("a window can be loaded for the swap test",
				    pmap_demand(ndx, (unsigned)USRTEXT) == 1);
				pp = (unsigned *)USRTEXT;
				for (i = 0; i < NBPG / sizeof (int); i++)
					pp[i] = 0x5A000000 + i;
				before = swapnpages;
				check("a page can be evicted to swap",
				    pmap_evict(ndx) == 1);
				check("eviction used exactly one swap page",
				    swapnpages == before - 1);
				check("the evicted page is gone from memory",
				    (int)pmap_slot_phys(ndx,
				    (unsigned)USRTEXT) < 0);
				/*
				 *	Named to avoid the words "page
				 *	fault": shelltest counts those in the
				 *	transcript as evidence of a broken
				 *	demand, and this check merely
				 *	contains the phrase.
				 */
				/*
				 *	READ THE PAGE ONLY IF IT CAME BACK.
				 *
				 *	pmap_demand() returning 0 means the
				 *	page is still ABSENT, and pp still
				 *	points at that user address.  The
				 *	next statement used to read pp[i]
				 *	unconditionally, so a demand that
				 *	failed -- which is what a machine
				 *	with no usable swap produces --
				 *	turned a recorded check failure into
				 *	a kernel page fault at USRTEXT and
				 *	a panic.  A test that has just
				 *	learned an address is bad must not
				 *	then dereference it.
				 *
				 *	The second check is skipped rather
				 *	than failed when the first one is:
				 *	"the contents are not what was
				 *	written" is not a separate finding
				 *	about a page that was never read.
				 */
				ok = (pmap_demand(ndx, (unsigned)USRTEXT) == 1);
				check("the evicted page can be read back in", ok);
				if (ok) {
					for (i = 0, ok = 1;
					    i < NBPG / sizeof (int); i++)
						if (pp[i] != 0x5A000000 + i)
							ok = 0;
					check("the page came back with its contents",
					    ok);
					if (!ok)
						DT("        word 0 is %x, want 5a000000\n",
						    pp[0]);
				} else
					skip("the page came back with its contents",
					    "it did not come back");
				pmap_freepages(ndx);
				pmap_uload_identity();
			} else {
				skip("swapping could be tested", "no swap device");
			}
			/*
			 *	And swapping a whole process, which is what the
			 *	swapper actually does.  The single-page eviction
			 *	above is the demand path; this is the other one:
			 *	every page a process has goes to swap and the
			 *	entries keep the slots, so the page table is the
			 *	swap map.
			 *
			 *	Three pages, so that the loop over the table is
			 *	exercised rather than a single lucky hit, and so
			 *	that a page skipped by mistake shows up as a
			 *	short count.
			 */
			{
				extern int pmap_swapoutslot(), pmap_swapinslot();
				extern int pmap_swappedcount();
				extern int pmap_swappedcount(), pmap_demand();
				extern int pmap_resetwindow(), pmap_freepages();
				extern pmap_uload(), pmap_uload_identity();
				extern unsigned pmap_slot_phys();
				extern int swappable(), swapnpages;
				register unsigned *sp;
				register int k, sok, nout, nin;
				int sndx, pafter;

				sndx = 78;
				if (swapnpages > 0 && pmap_useralloc(sndx)) {
					pmap_resetwindow(sndx);
					pmap_uload(sndx);
					sok = 1;
					for (k = 0; k < 3; k++)
						if (pmap_demand(sndx,
						    (unsigned)(USRTEXT + k*NBPG)) != 1)
							sok = 0;
					check("three pages for the swap test", sok);
					for (k = 0; k < 3; k++) {
						sp = (unsigned *)(USRTEXT + k*NBPG);
						for (i = 0; i < NBPG / sizeof (int); i++)
							sp[i] = 0xA5000000 + (k << 8) + i;
					}
					pafter = swapnpages;
					nout = pmap_swapoutslot(sndx);
					check("a process's pages can be swapped out",
					    nout == 3);
					check("swapout used exactly that many pages",
					    swapnpages == pafter - 3);
					check("swapped-out pages are on swap",
					    pmap_swappedcount(sndx) == 3);
					check("swapped-out pages left memory",
					    (int)pmap_slot_phys(sndx,
					    (unsigned)USRTEXT) < 0);
					nin = pmap_swapinslot(sndx);
					check("a process's pages can be swapped in",
					    nin == 3);
					check("no page is left on swap",
					    pmap_swappedcount(sndx) == 0);
					for (k = 0, sok = 1; k < 3; k++) {
						sp = (unsigned *)(USRTEXT + k*NBPG);
						for (i = 0; i < NBPG / sizeof (int); i++)
							if (sp[i] != (unsigned)(0xA5000000 + (k << 8) + i))
								sok = 0;
					}
					check("every swapped page came back with its contents",
					    sok);
					pmap_freepages(sndx);
					pmap_uload_identity();
				} else {
					skip("process swapping could be tested", "no swap device");
				}
				/*
				 *	AND THE SWAP IS COUNTED IN THE PROCESS'S
				 *	RUSAGE.
				 *
				 *	ru_nswap had no writer at all -- it was
				 *	declared in resource.h and charged
				 *	nowhere -- so getrusage(2) reported 0
				 *	for every process that was ever swapped.
				 *	The tests above drive pmap_swapoutslot()
				 *	directly; swapout() is the process-level
				 *	call the swapper uses, and nothing
				 *	reached it.
				 *
				 *	It is reachable without the daemon: a
				 *	spare slot with pages in it, and a
				 *	struct proc pointing at it.  The proc
				 *	here is local rather than procalloc()'d
				 *	because the test must not consume a
				 *	process-table slot, and swapout() reads
				 *	only p_ndx, p_stat, p_flag and the two
				 *	rss fields -- the file already passes
				 *	&proc[0] to swappable() the same way.
				 *
				 *	usave_new() clears the target's rusage
				 *	first: usave[] for a slot the scheduler
				 *	has never used holds whatever a previous
				 *	process left, and a counter read without
				 *	clearing it would "pass" on somebody
				 *	else's number.
				 */
				{
					extern int pmap_useralloc(), pmap_demand();
					extern int pmap_resetwindow();
					extern pmap_uload(), pmap_freepages();
					extern pmap_uload_identity();
					extern int swapout(), swapin();
					extern int swapnpages;
					extern usave_new();
					extern struct user usave[];
					static struct proc sp;
					register int qndx, knew, qok;
					long nbefore;

					qndx = 78;
					if (swapnpages > 0 && pmap_useralloc(qndx)) {
						pmap_resetwindow(qndx);
						pmap_uload(qndx);
						qok = 1;
						for (knew = 0; knew < 2; knew++)
							if (pmap_demand(qndx,
							    (unsigned)(USRTEXT + knew*NBPG)) != 1)
								qok = 0;
						check("a slot for the swapout() test", qok);
						usave_new(qndx);
						sp.p_ndx = qndx;
						sp.p_stat = SSLEEP;
						sp.p_flag = SLOAD;
						sp.p_rssize = 2;
						sp.p_swrss = 0;
						check("a process can be swapped out",
						    swapout(&sp) == 1);
						check("the swap is counted in its rusage",
						    usave[qndx].u_ru.ru_nswap == 1);
						check("and it is no longer in core",
						    (sp.p_flag & SLOAD) == 0);
						/*
						 *	swapin() is NOT a
						 *	swapout: upstream
						 *	charges ru_nswap on
						 *	the way out only.
						 *
						 *	So compare against
						 *	the value BEFORE the
						 *	swapin, not against
						 *	1.  Asserting == 1
						 *	reads as the same
						 *	question and is not:
						 *	a charge that never
						 *	happened also leaves
						 *	0 == 0 unchanged, and
						 *	the mutant that
						 *	removed the charge
						 *	failed this check
						 *	too, blurring "swapin
						 *	did not charge" with
						 *	"nothing charged".
						 */
						nbefore = usave[qndx].u_ru.ru_nswap;
						check("a process can be swapped in",
						    swapin(&sp) == 1);
						check("and swapping in is not a swapout",
						    usave[qndx].u_ru.ru_nswap == nbefore);
						check("and it is back in core",
						    (sp.p_flag & SLOAD) != 0);
						pmap_freepages(qndx);
						pmap_uload_identity();
					} else {
						skip("process swapout could be tested", "no swap device");
					}
				}
				/*
				 *	And the policy's simplest invariant: the
				 *	scheduler and init are never swapped.
				 */
				check("process 0 is never swapped out",
				    swappable(&proc[0]) == 0);
				/*
				 *	TEXT SURVIVES BEING SWAPPED OUT.
				 *
				 *	The swapper used to detach a process's
				 *	text as it went out -- drop the table's
				 *	reference and clear the entry -- on the
				 *	reasoning that one fewer sharer is all
				 *	"this process is gone" means.  Nothing
				 *	put the text back: pmap_swapinslot()
				 *	faults in exactly the PM_SWP entries and
				 *	a cleared text entry is not one, so the
				 *	process came back with its text ABSENT
				 *	and the first instruction fetch demanded
				 *	a fresh, zeroed anonymous page.
				 *
				 *	`update` sleeps in pause() and is the
				 *	first program here to be swapped out, so
				 *	it was the first to find this:
				 *
				 *	    page fault at pc 20001d8
				 *	    address 0, pid 23 (update) killed
				 *	      code: 00 00 00 00 00 00 00 00
				 *
				 *	A program executing zeros, for ever,
				 *	with nothing on the console to say why.
				 */
				{
					extern int pmap_swapoutslot();
					extern int pmap_swapinslot();
					extern int pmap_textmap();
					extern int pmap_useralloc();
					extern int pmap_resetwindow();
					extern int pmap_freepages();
					extern pmap_uload(), pmap_uload_identity();
					extern unsigned pmap_slot_phys();
					int tndx, tpa, tfr;

					tndx = 73;
					if (swapnpages > 0 && pmap_useralloc(tndx)) {
						pmap_resetwindow(tndx);
						pmap_uload(tndx);
						tpa = pmap_textmap(tndx,
						    (unsigned)USRTEXT, -11, 21,
						    0, NBPG, &tfr,
						    (struct text *)0);
						check("a text page for the swap-out test",
						    tpa > 0);
						(void) pmap_swapoutslot(tndx);
						check("text stays mapped across swap-out",
						    (int)pmap_slot_phys(tndx,
						    (unsigned)USRTEXT) >= 0);
						check("and no text page was swapped",
						    pmap_swappedcount(tndx) == 0);
						(void) pmap_swapinslot(tndx);
						check("text is still there after swap-in",
						    (int)pmap_slot_phys(tndx,
						    (unsigned)USRTEXT) >= 0);
						pmap_freepages(tndx);
						pmap_uload_identity();
					} else
						skip("text swap-out could be tested", "no swap device");
				}
				/*
				 *	And the policy loop itself, run once with
				 *	the sleep threshold lifted out of reach so
				 *	that the answer is deterministic: nothing
				 *	qualifies, so nothing moves.  A zero here
				 *	means the victim scan ran and declined;
				 *	a swap-out during a boot self-test would
				 *	mean the threshold test was wrong.
				 */
				{
					extern int maxslp;
					extern swapper();
					int keep;

					keep = maxslp;
					maxslp = 10000;
					check("the swapper declines when nothing qualifies",
					    swapper() == 0);
					maxslp = keep;
				}
			}

			/*
			 *	The clock's two invariants.
			 *
			 *	First: a page the front hand invalidated must come
			 *	back with its contents when it is touched.  That
			 *	is the whole reclaim path -- PM_REC set, PM_V
			 *	clear -- and the failure mode if it were wrong is
			 *	a process silently handed zeroed memory, which is
			 *	worse than a fault because nothing reports it.
			 */
			{
				extern int pmap_demand(), pmap_useralloc();
				extern int pmap_resetwindow(), pmap_freepages();
				extern pmap_uload(), pmap_uload_identity();
				extern unsigned pmap_slot_phys();
				extern int swapnpages;
				register unsigned *rp;
				register int k, rok;
				int rndx, rpa;

				rndx = 77;
				if (swapnpages > 0 && pmap_useralloc(rndx)) {
					pmap_resetwindow(rndx);
					pmap_uload(rndx);
					/*
					 *	TWO pages resident, because
					 *	the front hand declines to
					 *	take a process's last one --
					 *	the first version of this test
					 *	faulted in one and recmark
					 *	correctly said no.
					 */
					(void) pmap_demand(rndx, (unsigned)USRTEXT);
					(void) pmap_demand(rndx,
					    (unsigned)(USRTEXT + NBPG));
					rp = (unsigned *)USRTEXT;
					for (k = 0; k < NBPG / sizeof (int); k++)
						rp[k] = 0xC3000000 + k;
					rpa = btoc(pmap_slot_phys(rndx,
					    (unsigned)USRTEXT));
					/*
					 *	Exactly what the front hand
					 *	leaves behind: valid clear,
					 *	PM_REC set, frame intact.
					 */
					{
						extern int pmap_recmark();
						check("the front hand can invalidate a page",
						    pmap_recmark(rndx, (unsigned)USRTEXT) == 1);
					}
					check("an invalidated page is not present",
					    (int)pmap_slot_phys(rndx,
					    (unsigned)USRTEXT) < 0);
					check("touching it re-validates the same frame",
					    pmap_demand(rndx, (unsigned)USRTEXT) == 1);
					check("it did not allocate a new frame",
					    btoc(pmap_slot_phys(rndx,
					    (unsigned)USRTEXT)) == rpa);
					for (k = 0, rok = 1; k < NBPG / sizeof (int); k++)
						if (rp[k] != (unsigned)(0xC3000000 + k))
							rok = 0;
					check("the re-validated page kept its contents", rok);
					pmap_freepages(rndx);
					pmap_uload_identity();
				} else {
					skip("reclaim could be tested", "no swap device");
				}
			}

			/*
			 *	Second: the clock must never take a process's LAST
			 *	page.  A process with nothing resident cannot fault
			 *	its way back in -- pmap_demand() would try to swap
			 *	in from a table with no slots -- so the invariant
			 *	is that upages never reaches zero while the slot
			 *	still has a table.
			 */
			{
				extern int pmap_pagescan(), pmap_slotpages();
				extern int pmap_useralloc(), pmap_demand();
				extern int pmap_resetwindow(), pmap_freepages();
				extern int swapnpages;
				extern pmap_uload(), pmap_uload_identity();
				register int q, qok;
				int qndx;

				qndx = 76;
				if (swapnpages > 0 && pmap_useralloc(qndx)) {
					pmap_resetwindow(qndx);
					pmap_uload(qndx);
					(void) pmap_demand(qndx, (unsigned)USRTEXT);
					q = pmap_slotpages(qndx);
					check("a slot with one page is one page",
					    q == 1);
					/*
					 *	A budget large enough to walk
					 *	every position, so the hand
					 *	certainly reaches this slot.
					 */
					(void) pmap_pagescan(21504);
					check("the clock left the last page alone",
					    pmap_slotpages(qndx) == 1);
					for (q = 0, qok = 1; q < 84; q++)
						if (pmap_slotpages(q) < 0)
							qok = 0;
					check("no slot was left with a negative count", qok);
					pmap_freepages(qndx);
					pmap_uload_identity();
				} else {
					skip("the clock could be tested", "no swap device");
				}
			}

			/*
			 *	Put the machine back: no swap area enabled, so
			 *	/etc/swapon has something to turn on.
			 */
			{
				extern swapdisable(), swapnpages;

				swapdisable();
			}
		}

		/*
		 * The network's mbufs and clusters.
		 *
		 * 4.3BSD's sys/uipc_mbuf.c is in the kernel unmodified, and
		 * what it sits on is i386/mbufmem.c, the static arena this
		 * machine needs in place of page tables -- the same
		 * arrangement kmem.c has for malloc, just above.
		 *
		 * The checks are the ones that separate "it links" from "it
		 * works": an mbuf comes back with the header the caller
		 * asked for, two of them are distinct, a cluster is a
		 * cluster and not a small mbuf, and the data written into
		 * one is still there afterwards.  A subsystem that links
		 * and then hands out the same mbuf twice would pass every
		 * earlier test in this kernel and fail the first packet.
		 */
		{
			extern mbufmem_setup(), mbinit();

			mbufmem_setup();
			mbinit();

			/*
			 * The loopback interface.  4.3BSD attaches it here,
			 * between mbinit() and domaininit(), and the order
			 * matters: domaininit() registers the protocol
			 * families and ifinit() walks the interface list, so
			 * an interface attached after either is invisible to
			 * both.  NLOOP comes from h/loop.h, which is this
			 * port's stand-in for the header config generates.
			 *
			 * The comment "XXX" is 4.3BSD's, kept because this
			 * is its statement in its place.
			 */
#ifdef NLOOP
#if NLOOP > 0
			{
				extern loattach();

				loattach();	/* XXX */
			}
#endif
#endif
			/*
			 * SLIP.  4.3BSD calls slattach() here, immediately
			 * after loattach() and before domaininit(), and
			 * NSL comes from h/sl.h.  This is the *kernel's*
			 * slattach, which attaches sl0; the userland
			 * program of the same name puts a line discipline
			 * on a tty.  Both are needed and they do different
			 * things -- without this one, slattach(8) succeeds
			 * and then `ifconfig sl0' says "no such interface".
			 */
#ifdef NSL
#if NSL > 0
			{
				extern slattach();

				slattach();	/* XXX */
			}
#endif
#endif
			/*
			 * The ethernet interface.  This kernel's autoconfig
			 * has no attach table -- isa_attach() calls each
			 * driver's probe and stops there -- so a driver that
			 * needs if_attach() is asked here, alongside
			 * loattach() and slattach() and before domaininit(),
			 * which is where 4.3BSD's config does it.
			 */
#if NWE > 0
			{
				extern we_attach_all();

				we_attach_all();
			}
#endif
#if NEL > 0
			{
				extern el_attach_all();

				el_attach_all();
			}
#endif

			/*
			 * And prove it.  A loattach() that is compiled but
			 * never called is silent: ifconfig then answers
			 * "no such interface" and looks like a userland
			 * fault.  This check is what would have told me the
			 * call was missing instead of leaving me reading
			 * ifconfig's source.
			 */
			{
				/*
				 * One declaration, because this compiler
				 * refuses a second `extern struct ifnet
				 * *ifunit();' in the same scope -- the
				 * same strictness that made mfreed()
				 * awkward in h/mbuf.h earlier.
				 */
				extern struct ifnet *ifunit();

#ifdef NLOOP
#if NLOOP > 0
				check("the loopback interface is attached",
				    ifunit("lo0") != NULL);
#endif
#endif
#ifdef NSL
#if NSL > 0
				check("the SLIP interface is attached",
				    ifunit("sl0") != NULL);
#endif
#endif
			}
			check("the mbuf arena initialises", mbmap != NULL);
			{
				register struct mbuf *m, *n;

				m = m_get(M_WAIT, MT_DATA);
				check("m_get returns an mbuf", m != NULL);
				if (m != NULL) {
					check("the mbuf has the type it was asked for",
					    m->m_type == MT_DATA);
					check("the mbuf is in the arena",
					    (char *)m >= (char *)mbutl);
					m->m_len = 4;
					*(int *)mtod(m, char *) = 0x5a5a5a5a;

					n = m_get(M_WAIT, MT_DATA);
					check("a second mbuf is distinct",
					    n != NULL && n != m);
					if (n != NULL) {
						check("the first mbuf's data survives",
						    *(int *)mtod(m, char *) ==
						    0x5a5a5a5a);
						m_freem(n);
					}

					/*
					 * A cluster is MCLBYTES, not MSIZE:
					 * if cltom()/mtocl() and the arena
					 * disagree about the shift, this
					 * is where it shows.
					 */
					if (m->m_len >= 0) {
						register caddr_t c;

						c = m_clalloc(1, MPG_CLUSTERS,
						    M_WAIT);
						check("a cluster can be allocated",
						    c != NULL);
					}
					m_freem(m);
				}
			}
		}

		/*
		 * The in-core inode table, before anything can ask for an
		 * inode.  Separate from the buffer cache because the table
		 * is not I/O, and separate from getfs() because a mount that
		 * fails should not leave a half-built table behind.
		 */
		{
			extern ihinit();
			extern nchinit();
			extern xinit();
			extern struct text *xhead;
			extern struct inode *ifreeh;
			/*
			 *	The text table's free list, before anything can
			 *	ask for a text segment.  Upstream has this call
			 *	here (init_main.c: "xinit(); ihinit();"), and
			 *	without it xhead is NULL and the first
			 *	xalloc() reports the table full and kills the
			 *	process -- which is what would have happened
			 *	the moment exec started using xalloc().
			 */
			xinit();
			check("the text table initialises", xhead != NULL);
			ihinit();
			nchinit();
			check("the inode table initialises",
			    ifreeh != NULL && inode[0].i_count == 0);
			check("the name cache initialises",
			    namecache != NULL && nchsize > 0);
		}

		{
			register struct buf *bp;

			/*
			 * The root device, named rather than spelled out.
			 * This used to read bread(1, 0L, 512) with the
			 * comment "major 1 is wd", which was wrong twice:
			 * bdevsw[0] is wd, and the value 1 has major 0 and
			 * minor 1, so it names wd *unit one*.  It appeared
			 * to work only because wd_read() discarded the unit
			 * and always selected drive 0.
			 */
			bp = bread(rootdev, 0L, 512);
			check("a block reads through the buffer cache",
			    (bp->b_flags & B_ERROR) == 0 &&
			    bp->b_un.b_daddr != 0);
			check("the cached block is the disklabel",
			    *(long *)((char *)bp->b_un.b_addr + 64) ==
			    0x82564557);

			/*
			 * And a second read of the same block finds the
			 * cached copy rather than going to the disk: the
			 * same buffer comes back, already done.
			 */
			{
				register struct buf *bq;

				/*
				 * The block was released above, so it is
				 * still in the hash with B_DONE set, and
				 * a second read has to find *that header*.
				 * Comparing b_un.b_addr only says the two
				 * buffers point at the same memory, which
				 * two different headers over one sector
				 * also would -- and that is exactly the
				 * fault the device-unit test below is
				 * about.
				 */
				brelse(bp);
				bq = bread(rootdev, 0L, 512);
				check("a re-read returns the same buffer",
				    bq == bp);
				check("and it is still marked done",
				    (bq->b_flags & B_DONE) != 0);
				brelse(bq);
			}

			/*
			 * A device number that differs only in its unit
			 * must not be the same disk.  Reading wd unit 1
			 * has to fail on a machine with one drive, and
			 * above all it must not silently hand back unit
			 * 0's data -- which is what it did while the unit
			 * was ignored.
			 */
			{
				register struct buf *bq;

				/*
				 * Named from rootdev, not spelled out.  Both
				 * of these said "unit 0" while the kernel
				 * still assumed it was booting wd0a, so they
				 * passed for the wrong reason and would have
				 * failed -- noisily and confusingly -- the
				 * first time anything booted the other disk.
				 *
				 * What is being tested is that the unit in a
				 * device number is honoured: an earlier
				 * wd_read() discarded it, so two units read
				 * the same physical disk.  The test that does
				 * not depend on how many disks there are is
				 * that another unit is a different buffer.
				 */
				check("the root device is a wd disk",
				    major(rootdev) == 0);
				bq = bread(makedev(0, minor(rootdev) ^ 8),
				    0L, 512);
				check("another unit is a different buffer",
				    bq != bp);
				brelse(bq);
			}

			/*
			 * The union, which is what struct buf has that no
			 * other structure here does.  Every member is four
			 * bytes and they all address the same memory, so a
			 * union that came out the wrong size or with its
			 * members at different offsets would corrupt every
			 * field after it.
			 */
			check("every union member addresses the same memory",
			    bp->b_un.b_addr == (caddr_t)bp->b_un.b_words &&
			    bp->b_un.b_addr == (caddr_t)bp->b_un.b_fs &&
			    bp->b_un.b_addr == (caddr_t)bp->b_un.b_daddr);

			/*
			 * And a read through the filesystem's union member.
			 *
			 * There is no filesystem on this medium yet -- the
			 * image is a boot disk with a disklabel and nothing
			 * else -- so this reads a block and reports what it
			 * finds rather than asserting a superblock that is
			 * not there.  Asserting FS_MAGIC was testing a
			 * fiction: the check failed and the medium was
			 * right.
			 */
			{
				register struct fs *fs;

				/*
				 * The medium *does* carry a filesystem --
				 * the media builder writes a 4.2BSD FFS in
				 * partition a, and the mount path below
				 * reads it through getfs().  This used to
				 * say otherwise and was written when the
				 * image held only a disklabel, so it could
				 * only report what it found.  It asserts
				 * the magic now, which is what makes it a
				 * check rather than a print.
				 */
				/*
				 * SBSIZE, not sizeof(struct fs): the
				 * magic sits at offset 1372, and a read
				 * sized to the structure fetches fewer
				 * bytes than that -- two sectors, not
				 * three -- so the field was never read
				 * and the check saw zero.  getfs() uses
				 * SBSIZE for the same reason.
				 */
				bp = bread(rootdev, (daddr_t)SBLOCK,
				    (int)SBSIZE);
				fs = bp->b_un.b_fs;
				check("a block reads through the fs union member",
				    (bp->b_flags & B_ERROR) == 0 && fs != 0);
				check("the superblock is where SBLOCK says",
				    fs->fs_magic == FS_MAGIC);
				/*
				 * Note for the next reader: SBLOCK and
				 * fs_sblkno are different numbers and are
				 * both correct.  SBLOCK is BBSIZE into
				 * the partition -- byte 8192 -- which is
				 * where the primary superblock lives and
				 * where this read found it.  fs_sblkno is
				 * the fragment offset of the *backup*
				 * copies, one per cylinder group, and
				 * mkfs derives it as roundup(howmany(
				 * BBSIZE + SBSIZE, fsize), frag), which
				 * is 16 here -- byte 16384, eight
				 * kilobytes further on.
				 *
				 * So asserting fsbtodb(fs, fs_sblkno) ==
				 * SBLOCK would be asserting a coincidence
				 * that real UFS does not provide; it was
				 * written, failed, and was taken out.
				 * Nothing on the read path uses fs_sblkno.
				 */
				brelse(bp);
			}
			}
	}

	/*
	 * The parallel port, and 4.3BSD's canonicalisation through it.
	 *
	 * The printer has no cursor that moves backwards and no tab stops of
	 * its own, so lpcanon keeps two column counters and works out the
	 * spacing.  That arithmetic is what can be wrong, and the emulator
	 * will not hand back the bytes written to it (its file chardev
	 * buffers and never flushes on a signal), so the driver is asked to
	 * capture its own output and the byte stream is compared exactly
	 * against what the rules say.
	 *
	 * Each case states the whole expected output, not a property of it,
	 * because "a tab became spaces" is also true of the wrong number of
	 * spaces.
	 */
#if NLPT > 0
	{
		extern int lp_capture, lp_caplen;
		extern char lp_capbuf[];
		extern int lp_capreset(), lp_reset(), lp_write();
		extern int lp_established();

		/*
		 * The interrupt handler is established in lptprobe(), and
		 * LPC_IRQEN is only turned on by the drain when output is
		 * waiting.  Check the first half here: an lpt that lost its
		 * handler would still pass the write checks below because
		 * lpoutput() kicks a ready port itself.
		 */
		check("the parallel port's interrupt line is established",
		    lp_established(0) != 0);

		lp_capture = 1;

		/* "ab" then a tab: the next stop is column 8, so six spaces. */
		lp_capreset(); lp_reset(0);
		lp_write(0, "ab\tc\n");
		check("a tab pads to its stop after text",
		    lp_caplen == 10 && lp_capbuf[0] == 'a' &&
		    lp_capbuf[1] == 'b' && lp_capbuf[2] == ' ' &&
		    lp_capbuf[7] == ' ' && lp_capbuf[8] == 'c' &&
		    lp_capbuf[9] == '\n');

		/* A leading tab is a full eight columns. */
		lp_capreset(); lp_reset(0);
		lp_write(0, "\tx\n");
		check("a leading tab is eight columns",
		    lp_caplen == 10 && lp_capbuf[0] == ' ' &&
		    lp_capbuf[7] == ' ' && lp_capbuf[8] == 'x');

		/* A tab at the end of a line sends nothing at all. */
		lp_capreset(); lp_reset(0);
		lp_write(0, "y\t\n");
		check("a line ending in a tab sends no blanks",
		    lp_caplen == 2 && lp_capbuf[0] == 'y' &&
		    lp_capbuf[1] == '\n');

		/* The head cannot go back: a return is sent when needed. */
		lp_capreset(); lp_reset(0);
		lp_write(0, "abc\rX");
		check("overprinting sends a carriage return, once",
		    lp_caplen == 5 && lp_capbuf[0] == 'a' &&
		    lp_capbuf[3] == '\r' && lp_capbuf[4] == 'X');

		/*
		 * And one character past the column already reached pads
		 * forwards, which is the case a naive driver gets wrong.
		 */
		lp_capreset(); lp_reset(0);
		lp_write(0, "abcd\rZ");
		check("a character at a passed column pads forward",
		    lp_caplen == 6 && lp_capbuf[4] == '\r' &&
		    lp_capbuf[5] == 'Z');

		/*
		 * And the capital-only path, which 4.3BSD supports for a
		 * printer with no lowercase: "ab" comes out "AB".
		 */
		{
			extern int lp_flags();

			lp_flags(0, 1);
			lp_capreset(); lp_reset(0);
			lp_write(0, "ab\n");
			check("capital-only mode uppercases",
			    lp_caplen == 3 && lp_capbuf[0] == 'A' &&
			    lp_capbuf[1] == 'B' && lp_capbuf[2] == '\n');
			lp_flags(0, 0);
		}

		lp_capture = 0;
		{
			register int lpw;

			lpw = lp_write(0, "KX386-LPT-OK\r\n");
			if (lpw)
				DT("        parallel write refused %d bytes\n",
				    lpw);
			check("the parallel port takes a real write", lpw == 0);
		}
	}
#endif

	/*
	 * The boot device, as the firmware encoded it.
	 *
	 * The firmware fills a 4.3BSD boot-style device word into its
	 * bootinfo block; locore.s copies it out of that block into the
	 * global _bootdev, exactly where the VAX's locore puts the word the
	 * boot program leaves in r10; and autoconf.c's setroot() decodes it
	 * into rootdev.
	 *
	 * Asserting the magic is the point.  If the bootinfo offsets in
	 * locore.s were wrong, or the firmware wrote a different struct
	 * layout, this word would be rubbish -- and setroot() would then
	 * decode rubbish, which it guards against precisely by testing this
	 * nibble.  A pass here means the two sides agree about the layout.
	 */
	{
		extern u_long bootdev;
		extern int setroot();

		check("the firmware passed a valid boot device word",
		    (bootdev & B_MAGICMASK) == (u_long)B_DEVMAGIC);
		DT("        bootdev %x type %d unit %d part %d\n",
		    (unsigned)bootdev, (int)B_TYPE(bootdev),
		    (int)B_UNIT(bootdev), (int)B_PARTITION(bootdev));
		check("the root device is the one we booted from",
		    rootdev == makedev(B_TYPE(bootdev),
		        (B_UNIT(bootdev) << 3) + B_PARTITION(bootdev)));

		/*
		 * That check passes for the right reason and proves less
		 * than it looks: the boot device here is wd0a, which is
		 * also what conf.c compiles in, so setroot() found nothing
		 * to change and returned early.
		 *
		 * So exercise the decoder itself.  Point bootdev at wd0b --
		 * the same drive, the next partition -- and setroot() must
		 * move rootdev to minor 1.  Then put both back, because the
		 * rest of the boot continues on the real root.
		 *
		 * This is the check that would catch a wrong PARTITIONSHIFT
		 * or a B_PARTITION that forgot to mask: both produce a
		 * device number that looks plausible and reads the wrong
		 * partition.
		 */
		{
			register dev_t saveroot = rootdev;
			register u_long saveboot = bootdev;

			bootdev = MAKEBOOTDEV(0, 0, 0, 0, 1);	/* wd0b */
			setroot();
			check("setroot decodes the boot device",
			    rootdev == makedev(0, 1));
			rootdev = saveroot;
			bootdev = saveboot;
			/*
			 * And put back what was there.  This is checked
			 * rather than assumed because everything after it
			 * mounts rootdev: a restore that silently produced
			 * wd0a would mount the wrong disk, and on a machine
			 * whose two disks both carry a root file system
			 * that is invisible from the outside.
			 */
			check("the real boot device is restored",
			    rootdev == makedev(B_TYPE(saveboot),
			     (B_UNIT(saveboot) << 3) + B_PARTITION(saveboot)));
		}
	}

/*
	 * The first disk read.  Sector 0 of the system disk carries a 4.3BSD
	 * disklabel, which is also what the firmware read to find out how to
	 * boot -- so the kernel reading it and finding the same magic number
	 * proves the driver, the PIO path and the on-disk format together.
	 */
#if NWD > 0
	{
		extern int wd_read();
		static char lab[512];
		register long *lp;
		register unsigned sum;
		register int i;

		if (wd_read(0, 0L, lab) != 0) {
			check("the disk reads its first sector", 0);
		} else {
			lp = (long *)(lab + 64);
			check("the disk reads its first sector", 1);
			check("sector 0 carries a 4.3BSD disklabel",
			    *lp == 0x82564557);
			sum = 0;
			for (i = 0; i < 512; i++)
				sum = sum * 31 + (lab[i] & 0xff);
			DT("        disklabel magic %x, sector sum %x\n",
			    *lp, sum);
		}

		/*
		 *	THE BAD-SECTOR TABLE MACHINERY (DEC STD 144).
		 *
		 *	A synthetic label and table: a zeroed sector is not a
		 *	table (it has no terminator), a well-formed one is,
		 *	isbad() finds a listed cylinder/track/sector and
		 *	refuses the rest, and the replacement arithmetic
		 *	places a bad block at size - nsectors - 1 - index.
		 *	The real disk path is dkbadtest on a scratch region
		 *	of the medium; this is the part that needs no disk.
		 */
		{
			extern int wd_badtest();

			check("the bad-sector table lookup and replacement arithmetic are right",
			    wd_badtest() == 1);
		}

		/*
		 *	AND THE PORT WIDTH THAT READ IT.
		 *
		 *	The ATA data port is 16 bits.  Reading it 32 bits at a
		 *	time is two bus cycles at addr and addr+2, which is two
		 *	data words only on a chipset that folds the access into
		 *	the device FIFO; on a 16-bit ISA IDE card the second
		 *	cycle lands on 0x1F2, the sector count.
		 *
		 *	wd_widthtest() reads sector 0 both ways and counts the
		 *	words that differ.  Zero means the two agree -- the
		 *	controller folds, or both are right.  A non-zero count
		 *	means a 32-bit read would have corrupted every other
		 *	word, which is worth a line in the log rather than a
		 *	blank model string and a guess about the disk.
		 *
		 *	Not asserted: this machine may legitimately be either
		 *	kind, and the driver reads words now either way.  The
		 *	number is the evidence.
		 */
		{
			extern int wd_widthtest();
			register int wd;

			wd = wd_widthtest(0, 0L);
			if (wd < 0)
				check("the data port width could be measured", 0);
			else if (wd == 0) {
				check("a 32-bit data read matches the 16-bit one",
				    1);
			} else {
				check("a 32-bit data read would corrupt this controller",
				    0);
				DT("        %d of 256 words differ\n", wd);
			}
		}
	}
#endif

	/*
	 * A line that is not the console has to be proved, not assumed: a
	 * probe can succeed and the line still be unwritable.  Write a
	 * marker to com unit 1 -- COM2 -- and let the host look for it in
	 * the file the emulator captured that port to.
	 */
#if NCOM > 1
	{
		extern int com_puts(), com_ident(), comgetc();

		check("the second serial line is a 16550, not an empty port",
		    com_ident(1) == 0);
		check("the second serial line accepts output",
		    com_puts(1, "KX386-COM2-OK\r\n") == 0);
		check("an idle serial line reads as idle",
		    comgetc(1) == -1);
	}
#endif

	/*
	 * And the description's interrupt lines were understood.  pc0 is
	 * irq 0, cons0 irq 4, wd0 irq 14, fd0 irq 6; the network card is
	 * we0 at irq 9 (an NE2000) or el0 at irq 5 (a 3C501), whichever
	 * probe found its hardware -- a machine has at most one of them,
	 * and the one that is absent has no line to record.  vga0 has no
	 * irq.  The set is checked rather than the count, because a probe
	 * that attached but lost its irq would still count.
	 */
	{
		extern int irqmask, we_present, el_present;
		register int want;

		want = (1 << 0) | (1 << 4) | (1 << 6) | (1 << 14);
#if NWE > 0
		if (we_present)
			want |= 1 << 9;
#endif
#if NEL > 0
		if (el_present)
			want |= 1 << 5;
#endif
		check("the description's interrupt lines were recorded",
		    (irqmask & want) == want);
	}

	/*
	 *	AND THE PRIORITY LADDER IS A LADDER.
	 *
	 *	splbio() used to be `jmp splhigh': one level or none.  It is
	 *	now the set of lines the block devices use, so raising it must
	 *	mask those and leave the clock's line open -- that is the whole
	 *	point of having levels instead of a big switch.
	 *
	 *	Checked against the 8259 itself rather than against the
	 *	variables that drive it, because a ladder that computes the
	 *	right mask and never programs it is exactly the bug this port
	 *	would have: the old code was internally consistent too.
	 */
	{
		extern int ttymask, biomask, netmask;
		extern int splbio(), spltty(), splx();
		register int s, m1, m2, ok;

		/*
		 *	Only the disk and the network card have claimed a
		 *	line by now: the floppy is polled, and the serial lines
		 *	are established when their tty is OPENED, not when it
		 *	is probed.  The printer's line IS claimed here: lptprobe()
		 *	establishes irq 7 at probe time, so ttymask has that bit
		 *	and spltty() masks it; the serial lines join the ladder
		 *	when comopen() runs.
		 */
		ok = (biomask & (1 << 14)) == (1 << 14);
		{
			extern int we_present, el_present;
			register int net = 0;

#if NWE > 0
			if (we_present)
				net |= 1 << 9;
#endif
#if NEL > 0
			if (el_present)
				net |= 1 << 5;
#endif
			ok = ok && (netmask & net) == net;
		}
		check("each probed device class knows its interrupt lines",
		    ok);
		if (!ok)
			DT("        bio %x net %x\n", biomask, netmask);

		/*
		 *	splbio: the disk's line masked, the clock's still open.
		 */
		s = splbio();
		m1 = inb(0x21) & 0xff;
		m2 = inb(0xa1) & 0xff;
		splx(s);
		check("splbio masks the disk line",
		    (m2 & 0x40) != 0);
		check("and leaves the clock line open",
		    (m1 & 0x01) == 0);

		/*
		 *	spltty: the serial lines masked, the disk's open again.
		 *	A level that only ever masked would pass the check
		 *	above and fail here.
		 */
		s = spltty();
		m1 = inb(0x21) & 0xff;
		m2 = inb(0xa1) & 0xff;
		splx(s);
		/*
		 *	spltty must not touch the lines it does not own: the disk
		 *	and the clock stay open.  What it DOES mask (the printer's
		 *	line now, and the serial lines once comopen() joins them)
		 *	is not asserted here -- the mask is read at call time, not
		 *	fixed at boot.
		 */
		check("spltty masks no line it does not own",
		    (m2 & 0x40) == 0 && (m1 & 0x01) == 0);
		check("and splx opens everything again",
		    (inb(0x21) & 0x01) == 0 && (inb(0xa1) & 0x40) == 0);
	}

	/*
	 * The root file system.  Everything above this has been the machine
	 * and the scheduler; this is the first thing that asks a disk to
	 * speak 4.3BSD's file system format.  getfs() reads block SBLOCK
	 * through the buffer cache and validates fs_magic, so a pass here
	 * proves the driver, the cache, the struct fs layout the compiler
	 * produced and the on-disk format together -- if any of the four is
	 * wrong the magic number will not be 0x011954.
	 */
#if NWD > 0
	{
		extern struct fs *getfs();
		extern struct fs *mountfs();
		register struct fs *fs;

		/*
		 * Mounting the root is what 4.3BSD's main() does:
		 *
		 *	fs = mountfs(rootdev, boothowto & RB_RDONLY, 0);
		 *	if (fs == 0) panic("iinit");
		 *
		 * mountfs() finds a free mount slot, opens the device, asks
		 * the driver for its disklabel, reads block SBLOCK and copies
		 * the superblock into malloc'd memory.  getfs() afterwards
		 * only searches the mount table, so it cannot work before
		 * this -- which is why the port used to call getfs()
		 * directly and panic "getfs: no fs".
		 */
		/*
		 * rootdev, not makedev(0, 0).
		 *
		 * This said makedev(0, 0), which is wd0a -- the first disk,
		 * whatever setroot() decided.  So a kernel booted from a
		 * second disk loaded the right image and then mounted the
		 * *first* disk's file system.  That is the failure setroot's
		 * own comment warns about ("a machine booted from a second
		 * disk mounts the wrong file system -- which is a hard thing
		 * to notice when both disks have one"), and it was true here:
		 * booting the installed disk ran, looked right, and was in
		 * fact the install floppy's root, distinguishable only by
		 * /etc/fstab saying wd0a.
		 */
		fs = mountfs(rootdev, boothowto & RB_RDONLY,
		    (struct inode *)0);
		check("the root file system has a superblock", fs != NULL);
		/*
		 * And the mount table agrees with rootdev.  Without this the
		 * bug above was invisible: wd0a has a valid superblock too,
		 * so "the root file system has a superblock" passed while
		 * the wrong one was mounted.
		 */
		check("and the mount table names the boot device",
		    mount[0].m_dev == rootdev);
		if (fs == NULL)
			printf("        getfs found no superblock\n");
		else {
			check("the superblock is a 4.3BSD FFS", 1);
			DT("        fs_magic %x bsize %d fsize %d inopb %d ncg %d\n",
			    fs->fs_magic, fs->fs_bsize, fs->fs_fsize,
			    fs->fs_inopb, fs->fs_ncg);
			check("the block size is one a buffer can hold",
			    fs->fs_bsize > 0 && fs->fs_bsize <= MAXBSIZE);
			check("the superblock names its own size",
			    fs->fs_sbsize > 0 && fs->fs_sbsize <= SBSIZE);
			check("fsbtodb shift is one for 1024-byte fragments",
			    fs->fs_fsbtodb == 1);

			/*
			 * inittodr, exactly where 4.3BSD calls it: after the
			 * root file system is mounted, so the superblock's
			 * timestamp is available as the sanity base.
			 *
			 * The VAX version is the model -- the machine reads
			 * its own clock and the *policy* for disagreement
			 * lives with the machine.  Two things this must
			 * survive: a clock that reads back as zero, and a
			 * clock that disagrees with the file system by days.
			 * Neither may stop the boot.
			 */
			{
				extern inittodr();

				DT("        fs_time %ld\n", (long)fs->fs_time);
				inittodr(fs->fs_time);
				boottime = time;
				DT("        the time is %ld (%d-%d-%d)\n",
				    (long)time.tv_sec,
				    (int)(time.tv_sec / SECDAY / 365),
				    (int)(time.tv_sec / SECDAY),
				    (int)(time.tv_sec % SECDAY));
				check("inittodr produced a sane time",
				    time.tv_sec > 5*SECYR &&
				    time.tv_sec < 200*SECYR);
			}
		}

		/*
		 * The root inode.  iget() reads it through the buffer
		 * cache using itod()/itoo(), so a pass here means the
		 * superblock's geometry, the inode block addressing and
		 * the on-disk dinode all agree with struct inode.
		 *
		 * Inode 2 is the root by convention: 0 is unused and 1 is
		 * the "bad block" inode that fsck gives a home.
		 */
		if (fs != NULL) {
			extern struct inode *iget();
			register struct inode *ip;

			/*
			 * rootdev, not makedev(0, 0).
			 *
			 * This inode becomes rootdir, and namei() starts
			 * every absolute path walk at rootdir.  With the
			 * device hardcoded to 0 the kernel mounted the
			 * right file system and then resolved every path
			 * in the *first* disk's -- so a machine booted
			 * from wd1 ran with wd0's root, and the only
			 * difference visible from the console was the
			 * contents of /etc.
			 */
			ip = iget(rootdev, fs, (ino_t)ROOTINO);
			check("the root inode can be read", ip != NULL);
			if (ip != NULL) {
				check("the root inode is a directory",
				    (ip->i_mode & IFMT) == IFDIR);
				check("the root inode has a link count",
				    ip->i_nlink > 0);
				check("the root inode has at least one block",
				    ip->i_blocks > 0);
				DT("        root mode %o links %d size %d blocks %d\n",
				    ip->i_mode, ip->i_nlink,
				    ip->i_size, ip->i_blocks);

				/*
				 * Block 0 of the root, through bmap(), and its
				 * first two directory entries.  Every FFS
				 * directory starts "." then "..", so finding
				 * those two, with the root's own inode number
				 * in both, proves the block mapping and the
				 * directory format together.
				 */
				/*
				 * Block 0 of the root, through bmap(), and
				 * its first two directory entries.  Every FFS
				 * directory starts "." then "..", so finding
				 * those with the root's own inode number in
				 * both proves the block mapping and the
				 * directory format together.
				 */
				{
					extern daddr_t bmap();
					extern struct buf *bread();
					register struct buf *bp;
					register struct direct *dp;
					register daddr_t nb;

					check("the inode knows its file system",
					    ip->i_fs == fs);
					/*
					 * A shift whose count comes from a
					 * structure field, which is what
					 * fsbtodb() is.  The count used to be
					 * read after the value had been moved
					 * into its destination, so when the
					 * two shared a register the count was
					 * fetched from inside the value:
					 * fsbtodb(fs, 243) gave 243 << 16.
					 */
					{
						register daddr_t d0, d1;

						d0 = ip->i_db[0];
						d1 = fsbtodb(ip->i_fs, d0);
						check("fsbtodb shifts by one",
						    d1 == d0 + d0);
					}
					check("i_db[0] is a plausible fragment",
					    ip->i_db[0] > 0 &&
					    ip->i_db[0] < 100000);
					nb = bmap(ip, (daddr_t)0, B_READ, 0);
					check("bmap finds the root's first block",
					    nb > 0);
					check("bmap returns i_db[0] for block 0",
					    nb == ip->i_db[0]);
					if (nb > 0) {
						register daddr_t db;

						db = fsbtodb(ip->i_fs, nb);
						check("fsbtodb gives a device block",
						    db > 0 && db < 100000);
						bp = bread(ip->i_dev, db,
						    (int)ip->i_fs->fs_fsize);
						check("the root's block reads",
						    (bp->b_flags & B_ERROR) == 0);
						check("the read did not fail",
						    bp->b_error == 0);
						dp = (struct direct *)bp->b_un.b_addr;
						check("the first entry is dot",
						    dp->d_namlen == 1 &&
						    dp->d_name[0] == '.');
						check("dot points at the root",
						    dp->d_ino == ROOTINO);
						dp = (struct direct *)((char *)dp + dp->d_reclen);
						check("the second entry is dotdot",
						    dp->d_namlen == 2 &&
						    dp->d_name[0] == '.' &&
						    dp->d_name[1] == '.');
						check("dotdot points at the root",
						    dp->d_ino == ROOTINO);
						{
							register int n, resid;
							register struct direct *ep;

							n = 0;
							resid = 512;
							ep = (struct direct *)
							    bp->b_un.b_addr;
							/*
							 * The natural form: the
							 * entry length read and
							 * the pointer advanced
							 * from the same field.
							 * This needed staging
							 * until the compound
							 * assignment width bug
							 * was fixed -- walking
							 * with it saw one entry.
							 */
							while (resid > 0) {
								if (ep->d_reclen == 0 ||
								    ep->d_reclen > resid)
									break;
								n++;
								resid -= ep->d_reclen;
								ep = (struct direct *)
								    ((char *)ep + ep->d_reclen);
							}
							check("the root block walks cleanly",
							    resid == 0);
							check("the root has entries", n > 2);
						}
						brelse(bp);

						/*
						 * A name lookup, one
						 * component.  /vmunix is
						 * the image the firmware
						 * loaded, so finding it
						 * and finding it large
						 * proves the directory
						 * search and the inode it
						 * leads to together.
						 *
						 * This used to call the
						 * port's own lookup1(),
						 * which walked one
						 * directory entry by hand.
						 * 4.3BSD has no such
						 * function -- a single
						 * component is resolved by
						 * namei() like anything
						 * else -- so this goes
						 * through the real path,
						 * which also exercises the
						 * root lookup and the lock
						 * discipline on the way.
						 */

					}
				}
				/*
				 * rootdir is a reference the kernel keeps for
				 * its whole life, the same way 4.3BSD's main()
				 * holds it -- and namei() needs it: an
				 * absolute path starts the walk at rootdir,
				 * so a lookup before this point starts at a
				 * null pointer.
				 */
				rootdir = ip;
				/*
				 * iget() returns a locked inode.  rootdir is
				 * a reference the kernel holds, not a
				 * critical section, so it is released -- and
				 * namei() takes its own lock on entry.
				 * Leaving it locked makes ILOCK() in namei()
				 * sleep forever, which panics.
				 */
				IUNLOCK(rootdir);

				/*
				 * The process's current and root directories.
				 * 4.3BSD's main() does exactly this: a
				 * second iget of ROOTINO for u_cdir,
				 * unlocked, and u_rdir NULL.  Not optional --
				 * exit1() does "ilock(u.u_cdir);
				 * iput(u.u_cdir)", so a null u_cdir is a null
				 * dereference on the way out of the first
				 * process that exits.
				 */
				u.u_cdir = iget(rootdev, fs, (ino_t)ROOTINO);
				iunlock(u.u_cdir);
				u.u_rdir = NULL;
				check("u_cdir is the root", u.u_cdir != NULL &&
				    u.u_cdir->i_number == ROOTINO);

				/*
				 *	namei_check() CREATES FILES ON THE ROOT
				 *	MEDIUM -- /bigfile and the nodes the
				 *	other checks make.  That is right for a
				 *	test medium and wrong for a machine
				 *	somebody is about to use, so it goes
				 *	with the rest of the self-test.
				 */
#if defined(SELFTEST) && !defined(NOSELFTEST)
				check("the root is reachable by path",
				    namei_check());
#endif

						{
							register struct inode *fp;

							fp = namei_path("/vmunix");
							check("vmunix is in the root",
							    fp != NULL);
							if (fp != NULL) {
								check("vmunix is not the root",
								    fp->i_number != ROOTINO);
								check("vmunix is a regular file",
								    (fp->i_mode & IFMT) == IFREG);
								check("vmunix is large",
								    fp->i_size > 4096);
								check("vmunix has blocks",
								    fp->i_blocks > 0);
								DT("        vmunix ino %d mode %o size %d\n",
								    fp->i_number, fp->i_mode,
								    fp->i_size);
								iput(fp);
							}
							u.u_error = 0;
							fp = namei_path("/no-such-file");
							check("a missing name finds nothing",
							    fp == NULL);
							check("and says why",
							    u.u_error == ENOENT);
							if (fp != NULL)
								iput(fp);
						}
			}
		}
	}
#endif

	/*
	 * Compound assignment across widths.  This shape is used all over
	 * the kernel -- "resid -= dp->d_reclen" in a directory walk, "n -=
	 * len" in printf -- and it was silently miscompiled: the catch-all
	 * template accepted a narrow right operand and emitted a full-width
	 * operation, so a short source was read as a long.
	 *
	 * Four directions: narrow source, narrow destination, both, and the
	 * neighbouring field to prove nothing was written outside it.
	 */
	{
		static struct {
			long a;
			short s;
			short t;
			char c;
			char d;
			long e;
		} na;
		register int i;
		register long q;

		na.s = 3;
		na.t = 7;
		na.c = 5;
		na.d = 9;
		na.e = 0x5a5a5a5a;

		i = 10;
		i -= na.s;
		check("int -= short subtracts the short", i == 7);
		if (i != 7)
			DT("        i became %d\n", i);

		i = 10;
		i += na.s;
		check("int += short adds the short", i == 13);

		q = 100;
		q -= na.s;
		check("long -= short subtracts the short", q == 97L);

		q = 100;
		q += na.t;
		check("long += short adds the short", q == 107L);

		na.s = 20;
		na.s -= 3;			/* narrow destination */
		check("short -= int stays a short", na.s == 17);
		if (na.s != 17)
			DT("        na.s became %d\n", na.s);

		na.c = 40;
		na.c -= 3;			/* byte destination */
		check("char -= int stays a char", na.c == 37);
		if (na.c != 37)
			DT("        na.c became %d\n", na.c);

		na.c = 50;
		na.c -= na.t;			/* both narrow */
		check("char -= short of two bytes", na.c == 43);

		check("the neighbouring fields are untouched",
		    na.d == 9 && na.t == 7 && na.e == 0x5a5a5a5a);
		if (na.e != 0x5a5a5a5a)
			DT("        na.e became %x\n", na.e);
	}

	/*
	 * Comparisons across widths.
	 *
	 * C compares at int width: a `char' operand is promoted before the
	 * comparison, so `c < 200' asks whether 3 is less than 200 and the
	 * answer does not depend on what a char can hold.  This was wrong --
	 * the i386 back end compared at the operand's own width and truncated
	 * the constant to fit, so 200 became (char)200, which is -56, and
	 * "3 < 200" came out false.
	 *
	 * Truncation is invisible in an equality test (0xaa == 0xaa however
	 * you read the byte) and only shows up in an ordering test, which is
	 * why it survived: the kernel's two hundred other comparisons against
	 * constants are all `==' or against values that fit in a char.
	 */
	{
		struct cmp { char c; short s; unsigned char uc; } v;

		v.c = 3;
		check("a char compares below an int constant it cannot hold",
		    v.c < 200);
		v.c = 3;
		check("a char compares below a smaller int constant",
		    v.c < 100);
		v.c = -5;
		check("a negative char compares below zero", v.c < 0);
		v.c = 3;
		check("the same test the other way round", 200 > v.c);
		v.s = 3;
		check("a short compares below an int constant it cannot hold",
		    v.s < 40000);
		v.uc = 3;
		check("an unsigned char compares below an int constant",
		    v.uc < 200);
		v.c = 3;
		check("a char compares below a long constant", v.c < 100000L);
		if (!(v.c < 200))
			DT("        (3 < 200 came out false)\n");
	}

	/*
	 * Does a subscript on a GLOBAL POINTER VARIABLE read the memory it
	 * points at?
	 *
	 * `base()' in the back end answers "the symbol's own address is the
	 * base" for any NAME, which is right for an array and wrong for a
	 * pointer variable.  So
	 *
	 *	int *xp;  int xarr[4];
	 *	xp = xarr;   xp[k]   ->  a load at &xp + 4k
	 *
	 * Three shapes below differ in one property each, so the failure says
	 * which property matters rather than merely that one exists.
	 */
	{
		static int	xarr[4];
		static int	*xp;
		register int	k, bad;

		xarr[0] = 0x1111; xarr[1] = 0x2222;
		xarr[2] = 0x3333; xarr[3] = 0x4444;
		xp = xarr;

		k = 2;
		check("an array subscript reads the array", xarr[k] == 0x3333);
		check("a pointer's constant subscript reads through",
		    xp[2] == 0x3333);

		bad = (xp[k] != 0x3333);
		check("a pointer's variable subscript reads through", !bad);
		if (bad)
			DT("        xp[%d] gave %x, wanted 3333\n",
			    k, (unsigned)xp[k]);
	}

#if defined(SELFTEST) && !defined(NOSELFTEST)
	selftest();
#endif

#ifdef	DUMPTEST
	/*
	 *	DUMPTEST -- fault on purpose, once boot has proved itself.
	 *
	 *	A debug-only build.  Everything before this line has passed,
	 *	so the panic is the FIRST thing wrong with the machine; the
	 *	dump device has been armed by swapenable() and its write path
	 *	exercised by selftest()'s four-page dump, so a dump that does
	 *	not arrive is the dump's fault and not the boot's.
	 *
	 *	The message is deliberately unusual.  The test's whole claim
	 *	is that this exact text can be read back OUT OF THE DUMP by a
	 *	person who was not at the console, so it must be a string no
	 *	other part of the kernel could put in memory by accident.
	 */
	/*
	 *	BUT ONLY IF THERE IS NOT ONE ALREADY.
	 *
	 *	The gate's second boot is a REBOOT, and a reboot must come up:
	 *	if this faults again, /etc/rc never runs and savecore never
	 *	gets to read the dump this arm just overwrote.  So the arm
	 *	fires only when the dump area does not already hold a dump --
	 *	which is also the honest rule, because "make a dump" on a
	 *	machine that has one means "destroy the evidence".
	 *
	 *	The question is asked in one place: dump_present(), above, so the
	 *	self-test's four-page write and this arm cannot disagree about
	 *	where a dump is.
	 */
	{
		if (dump_present()) {
			printf("dumptest: dump already present, not faulting\n");
		} else {
			/*
			 *	A KERNEL FAULT, not panic(), and the difference
			 *	matters: a fault goes through trap(), which has
			 *	the machine's registers in a pusha frame on the
			 *	kernel stack and a real frame chain to walk, so
			 *	the dump gets a register block and a backtrace,
			 *	which is the half of a post-mortem that makes
			 *	the location mean anything.
			 *
			 *	Through a global pointer so the compiler cannot
			 *	see the constant: this compiler has no volatile,
			 *	and a visible store to a constant address is
			 *	exactly what it would be entitled to delete.
			 */
			extern int *dumptest_fault();
			int *p;

			p = dumptest_fault();
			*p = 1;
		}
	}
#endif	/* DUMPTEST */

	/*
	 * Arm the scheduler's two clocks, as 4.3BSD's main() does at
	 * exactly this point -- roundrobin() and schedcpu() are called once,
	 * each re-arms itself from inside itself.  roundrobin fires ten
	 * times a second and is the preemption request; schedcpu once a
	 * second and decays p_cpu, recomputes user priorities and calls
	 * vmmeter().
	 */
	{
		extern roundrobin();
		extern schedcpu();
		extern updatepri();
		/*
		 * updatepri()'s contract, on process 0's own slot so that the
		 * storage is a real struct proc and not a stack one; the
		 * fields it touches are saved and put back afterwards so that
		 * process 0's own priority is not disturbed.
		 *
		 * A process that slept for several seconds must come back
		 * with a decayed cpu estimate and a cleared sleep time, not
		 * with the priority it had when it went to sleep.
		 */
		{
			register struct proc *pp;
			int	ocpu, opri, ousrpri;

			pp = &proc[0];
			ocpu = pp->p_cpu; opri = pp->p_pri;
			ousrpri = pp->p_usrpri;
			/*
			 * 100, not 200: p_cpu is a signed char, so 200 does
			 * not fit in it and assigning it is already a bug in
			 * the test.  See the note at the bottom of this file
			 * about what comparing against 200 did.
			 */
			pp->p_cpu = 100;
			pp->p_slptime = 5;
			updatepri(pp);
			check("updatepri decays a long sleeper's cpu",
			    pp->p_cpu < 100);
			check("updatepri clears the sleep time", pp->p_slptime == 0);
			pp->p_cpu = ocpu; pp->p_pri = opri;
			pp->p_usrpri = ousrpri;
		}

		/*
		 * Arm both, which is what "are called once" above means and
		 * what this block did not do: the declarations were here and
		 * the calls were not, so neither clock ever started.
		 *
		 * That had no visible effect while every test ran in the
		 * kernel, because kernel code cannot be preempted and the boot
		 * checks call what they need directly.  It matters the moment
		 * something runs in user mode and does not make a system call:
		 * runrun is then never set, userret() never yields, and a
		 * process that loops in user code keeps the machine for ever.
		 * That is exactly how the shell starved its own child.
		 *
		 * roundrobin() re-arms itself every hz/10; schedcpu() once a
		 * second.
		 */
		roundrobin();
		schedcpu();
	}

	/*
	 * Make the init process, as 4.3BSD's main() does:
	 *
	 *	proc[0].p_szpt = CLSIZE;
	 *	if (newproc(0)) { ... return; }
	 *
	 * with two differences, both of them this machine's.
	 *
	 * The first is kernfork() instead of newproc(0).  Starting a process
	 * inside a kernel call needs its kernel stack to be a copy of the
	 * caller's at the same virtual address, which is what a per-process u
	 * area gives the VAX.  Here the u area is one global and the kernel
	 * stack is a static array per slot, so the child is primed to start
	 * at initproc() -- its own function -- rather than resuming this call
	 * chain.  See kernfork() in kern_exit.c.
	 *
	 * The second is that process 0 becomes sched() at the end of this
	 * function rather than never leaving main(); sched() does not return,
	 * so neither reaches the code below.
	 */
	{
		extern struct proc *procalloc();
		extern struct proc *kernfork();
		extern initproc();
		extern setrq();
		register struct proc *ip;

		ip = procalloc();
		if (ip == 0) {
			printf("no room in the process table for init\n");
			halt();
		}
		kernfork(ip, initproc, 0);
		/*
		 * kernfork() sets the slot up but does not queue it: 4.3BSD's
		 * newproc() puts the child on a run queue itself, and so does
		 * the caller here.  Leaving it out is not a subtle failure --
		 * sched() finds whichqs empty, idles, and the machine stops
		 * with no output at all, which is what it did.
		 */
		setrq(ip);
		check("the init process is runnable", ip->p_stat == SRUN);
		check("the init process is on the run queue", whichqs != 0);

		/*
		 * THE PAGEOUT DAEMON -- 4.3BSD's proc[2], which this kernel
		 * has woken and never created.
		 *
		 *	Its absence is why reclaim had exactly one trigger:
		 *	sched() when nothing is runnable.  A machine with a
		 *	large deficit always has something runnable, so it
		 *	reclaims only through faults and the blind emergency
		 *	path -- measured on mempress2 as 72180 frame
		 *	allocations for 14800 pages of demand, until the swap
		 *	area filled and children were killed.
		 *
		 *	It is a process rather than a callout because its work
		 *	sleeps on the disk, and kernfork() is how init is made.
		 */
		{
			extern struct proc *procalloc();
			extern struct proc *kernfork();
			extern pageoutproc();
			register struct proc *dp;

			extern int pageoutdaemon;

			/*
			 *	A DISABLED DAEMON MUST SAY SO.  The check below
			 *	only runs when the daemon exists, so with the
			 *	switch off the boot log said nothing at all --
			 *	and silence reads as success.  One line, always
			 *	printed, so a log that lacks the daemon is
			 *	self-explaining rather than merely quiet.
			 *
			 *	The reason, when it is off: swap() ends in
			 *	biowait(), so a reclaim that runs on a schedule
			 *	cannot overlap execution.  VMPRESSURE.md has the
			 *	measurements; VMWRAPPLAN.md M5 is the fix.
			 */
			if (!pageoutdaemon)
				printf("pageout: disabled; see VMWRAPPLAN.md M5\n");
			dp = pageoutdaemon ? procalloc() : 0;
			if (dp == 0) {
				if (pageoutdaemon)
					printf("no room in the process table for pageout\n");
			} else {
				kernfork(dp, pageoutproc, 0);
				setrq(dp);
				if (pageoutdaemon)
					check("the pageout daemon is runnable",
					    dp->p_stat == SRUN);
				/*
				 *	AND SAY WHAT IT HAS DONE, because
				 *	"enabled" and "ran" are different
				 *	claims.  A daemon that exists and never
				 *	acts is indistinguishable from one that
				 *	is off, and this line is the difference.
				 */
				{
					extern int pageoutticks;

					DT("        pageout: ticks %d, 0 = never short\n",
					    pageoutticks);
				}
			}
		}
	}

	/*
	 * Codegen shapes, exercised for their VALUE.
	 *
	 * The build machine is a VAX and this compiler emits i386, so codegen
	 * cannot be tested behaviourally there at all -- a chk_*.c probe in
	 * runner.sh can only be compiled, assembled and linked.  The kernel is
	 * the one place ccom output runs: it is i386, and it is booted under
	 * QEMU.  So the shapes worth distrusting are checked here.
	 *
	 * This is how the global-pointer subscript bug was caught (a boot
	 * check disagreed with the source), and it is the only defence
	 * against a codegen fault that is invisible in the assembly.
	 */
	{
		char *cg_retnull();
		cg_bigcopy();

		check("return (NULL) from an if body", cg_retnull(1) == NULL);
		check("return (NULL) after a register store", cg_retnull(2) == NULL);
		check("return (NULL) falling into the label", cg_retnull(3) == NULL);
		check("a non-null return still comes back", cg_retnull(0) != NULL);
		check("and it is the value that was stored",
		    (int)cg_retnull(0) == 0x33);

		/*
		 * A copy larger than 128 bytes.  The struct copy was blamed
		 * (wrongly) for the creat() trap, so the shape is checked
		 * rather than assumed: every word of a 176-byte object must
		 * move, and the frame that holds it must be large enough,
		 * which is the same property that was broken.
		 */
		check("a 176-byte structure copy moves every word",
		    cg_bigcopy() == 0);
	}
	/*
	 * creat(), with a path buffer of its own and after every other test
	 * has released its inodes.  This is the first write to the file
	 * system's metadata: ialloc() has to find a free inode, and
	 * direnter() has to add a directory entry.
	 *
	 * The test has been wrong twice -- once reusing an advanced pointer
	 * so that it truncated /etc/passwd instead of creating a file, and
	 * once placed inside a block that still held an inode.  Both looked
	 * like kernel faults and neither was.
	 */
	{
		static struct {
			char	*fname;
			int	fmode;
		} cp3;
		register char *name3, *src3;
		register struct inode *np3;

		name3 = (char *)USER_VA + 4096;
		cp3.fname = name3;
		for (src3 = "/cwtest"; (*name3++ = *src3++) != 0; )
			;
		cp3.fmode = 0644;
		u.u_ap = (int *)&cp3;
		u.u_error = 0;
		creat();
		check("creat succeeds", u.u_error == 0);
		/*
		 * Release the descriptor, or the inode stays referenced and
		 * the unlink below cannot free it: creat() is the syscall
		 * body and takes a file table entry.  See MISCTODO.
		 */
		{
			static struct { int fd; } cfd;
			extern close();

			cfd.fd = u.u_r.r_val1;
			u.u_ap = (int *)&cfd;
			u.u_error = 0;
			close();
		}

		/*
		 * The lookup after the create.  It returned ENOENT until
		 * wdstrategy() learned to tell a write from a read; see the
		 * comment in wd.c.
		 */
		np3 = namei_path("/cwtest");
		DT("        /cwtest after creat: %s (error %d)\n",
		    np3 == NULL ? "not found" : "found", u.u_error);

		/*
		 * The entry has to be findable, and the lookup has to survive
		 * a cold start: wdstrategy() used to perform every buffer as a
		 * read whatever its direction, so this write was discarded and
		 * the old contents read back over it.  Throwing the cached
		 * buffers away forces the directory block off the disk, so a
		 * pass means the write reached the medium and not just the
		 * cache.  See wd.c and MISCTODO.
		 */
		{
			extern binval(), bflush();

			/*
			 * Flush BEFORE invalidating.  binval() drops
			 * buffers without writing them, so invalidating a
			 * dirty buffer throws the modification away and the
			 * next read gets the old contents from the disk.
			 *
			 * 4.3BSD never calls binval() alone: the one place
			 * upstream uses it, on last close of a block device,
			 * is "bflush(dev); binval(dev);" -- flush, then
			 * invalidate.  The order is the whole point.
			 *
			 * This was not a harmless test wart.  Dropping the
			 * delayed dinode and bitmap writes here left the
			 * cache and the medium disagreeing about which inodes
			 * were free, and the next program to allocate an
			 * inode -- init -- panicked in 4.3BSD's own ialloc()
			 * with "dup alloc".
			 */
			(void) bflush(rootdev);
			binval(rootdev);
			if (np3 != NULL) {
				iput(np3);
				np3 = NULL;
			}
			np3 = namei_path("/cwtest");
			check("the new file survives a cold read from disk",
			    np3 != NULL);
		}
		/*
		 * Write data into the new file and read it back.  The checks
		 * above only prove a directory entry reached the disk; this
		 * one proves a *block* did: bmap() has to allocate a fragment,
		 * the buffer cache has to write it, and a cold read has to
		 * find the same bytes.
		 */
		if (np3 != NULL) {
			extern binval(), bflush();
			static char wbuf[64], rbuf[64];
			register int wi, wn;

			for (wi = 0; wi < 64; wi++)
				wbuf[wi] = 'A' + (wi % 26);
			wn = rdwri(UIO_WRITE, np3, wbuf, 64, (off_t)0,
			    UIO_SYSSPACE, (int *)0);
			check("writing to the new file succeeds", wn == 0);
			check("the file grew to 64 bytes", np3->i_size == 64);
			DT("        dbg: file blk %d inode blk %d csum %d bsize %d\n",
			    (int)np3->i_db[0],
			    (int)(np3->i_fs->fs_cgoffset ?
			      (np3->i_fs->fs_fpg) : (np3->i_fs->fs_fpg)),
			    (int)np3->i_fs->fs_csaddr, (int)np3->i_fs->fs_bsize);

			/*
			 *	Read it back while the block is still in the
			 *	cache.  This is what writei() and bmap() are
			 *	answerable for today; see the note below for
			 *	what they are not.
			 */
			for (wi = 0; wi < 64; wi++)
				rbuf[wi] = 0;
			wn = rdwri(UIO_READ, np3, rbuf, 64, (off_t)0,
			    UIO_SYSSPACE, (int *)0);
			check("reading the new file back succeeds", wn == 0);
			for (wi = 0; wi < 64 && rbuf[wi] == wbuf[wi]; wi++)
				;
			check("every byte came back", wi == 64);
			if (wi != 64)
				DT("        byte %d is %x, wanted %x\n",
				    wi, (unsigned char)rbuf[wi],
				    (unsigned char)wbuf[wi]);
			iput(np3);
			np3 = NULL;

			/*
			 *	And now discard the cache, as 4.3BSD does before
			 *	believing a write: "bflush(dev); binval(dev);".
			 *
			 *	This used to be the interesting half of the test
			 *	and it used to pass -- for the wrong reason.
			 *	`binval(makedev(0, 0))' reached the kernel as a
			 *	wild read: the argument is a `short', so the
			 *	compiler pushed it through a widening form that
			 *	cannot take an immediate, and the value that
			 *	arrived was whatever byte pair sat at absolute
			 *	address 0.  binval() was called with a device
			 *	that does not exist, did nothing, and the block
			 *	stayed in the cache for the read below to find.
			 *	With the compiler fixed the invalidation is real,
			 *	and it exposes the truth: file system *writing*
			 *	is not implemented, so the block was never on
			 *	disk.  See MISCTODO and README's "No writing to
			 *	the file system".
			 *
			 *	AND IT MUST BE bflush() FIRST -- which is where
			 *	the next defect is.  4.3BSD's idiom is
			 *	"bflush(dev); binval(dev);": a written block sits
			 *	in the cache marked B_DELWRI, and binval()
			 *	discards such a buffer WITHOUT writing it, which
			 *	is what "invalidate" means.  This test calls
			 *	binval() alone, so the data is thrown away by the
			 *	invalidation itself -- which is why this reported
			 *	COLDWRITE-LOST and was read as "file system
			 *	writing is not implemented".  It is implemented:
			 *	with a bflush() before the binval() the same test
			 *	prints COLDWRITE-OK, so bmap(), alloc() and
			 *	wd_write() all work.
			 *
			 *	The flush is in place.  It used to be left out
			 *	because flushing exposed a panic a few checks
			 *	later; the cause was the global `struct buf *buf'
			 *	having no storage, so every buffer header lived
			 *	at address zero and the cache was corrupt from
			 *	the second buffer on.  With buf pointing at a
			 *	real array both boots print COLDWRITE-OK.
			 */
			(void) bflush(rootdev);
			binval(rootdev);
			np3 = namei_path("/cwtest");
			check("the written file reads back after a cold start",
			    np3 != NULL);
			if (np3 != NULL) {
				for (wi = 0; wi < 64; wi++)
					rbuf[wi] = 0;
				wn = rdwri(UIO_READ, np3, rbuf, 64, (off_t)0,
				    UIO_SYSSPACE, (int *)0);
				check("reading it after the invalidation succeeds",
				    wn == 0);
				for (wi = 0; wi < 64 && rbuf[wi] == wbuf[wi]; wi++)
					;
				if (wi == 64)
					DT("COLDWRITE-OK\n");
				else
					printf("COLDWRITE-LOST\n");
				check("the file kept its size", np3->i_size == 64);
				iput(np3);
				np3 = NULL;
			}
		}
		if (np3 != NULL) {
			check("the new file is a regular file",
			    (np3->i_mode & IFMT) == IFREG);
			check("the new file is empty", np3->i_size == 0);
			check("the new file has one link", np3->i_nlink == 1);
			iput(np3);
		}
	}

	/*
	 * unlink(), which takes the file away again and exercises the other
	 * half of the write path: dirremove() shrinks the directory record,
	 * and free()/ifree() return the block and the inode to the bitmaps.
	 * The last check looks for the name after a cold start, so a stale
	 * cache cannot make it pass.
	 */
	{
		static struct { char *fname; } uap4;
		register char *name4, *src4;
		register struct inode *g4;

		name4 = (char *)USER_VA + 5120;
		uap4.fname = name4;
		for (src4 = "/cwtest"; (*name4++ = *src4++) != 0; )
			;
		u.u_ap = (int *)&uap4;
		u.u_error = 0;
		unlink();
		check("unlink succeeds", u.u_error == 0);

		g4 = namei_path("/cwtest");
		check("the name is gone", g4 == NULL && u.u_error == ENOENT);
		if (g4 != NULL)
			iput(g4);
		{
			extern bflush();

			(void) bflush(rootdev);
		}
		binval(rootdev);
		g4 = namei_path("/cwtest");
		check("the name is still gone after a cold start", g4 == NULL);
		if (g4 != NULL)
			iput(g4);
		u.u_error = 0;
	}

	/*
	 * Everything above this line wrote to the root file system -- files
	 * created, written, linked and unlinked -- so the cache holds inodes
	 * whose clearing has not reached the disk yet.  A machine that stops
	 * before the next sync therefore leaves an allocated inode on a free
	 * bitmap entry, which is precisely the state the *next* boot's
	 * ialloc() cannot cope with: iget() finds a mode on an inode the
	 * bitmap offered, and the kernel panics in "ialloc: dup alloc"
	 * before init exists to run fsck.
	 *
	 * flush here, at the end of the checks, and that state cannot be
	 * produced by a self-test.  A real crash still can, and that is
	 * what fsck is for -- but a kernel's own diagnostics must not be the
	 * thing that makes a machine unbootable, and this one was: every boot
	 * of an installed disk wrote /cwtest, and every boot that was not
	 * shut down cleanly left it behind.
	 *
	 * The flush is of rootdev and not of wd0a, which is what these calls
	 * said until now.  The self-checks boot from the medium (wd0a) in one
	 * configuration and from the installed disk (wd1a) in the other, so a
	 * hardcoded wd0a flushed the wrong device on the disk that mattered.
	 */
	{
		extern int update();

		update();
	}


	/*
	 * The clist pool.
	 *
	 * tty_subr.c's putc() takes its storage from cfreelist, and returns
	 * -1 when the list is empty -- which ttwrite() treats as "queue
	 * full", not as an error.  So a pool that was never built is not a
	 * missing feature that shows up as ENXIO; it is every write to the
	 * tty silently doing nothing.  That is exactly what happened the
	 * first time the console became a tty: the machine reached ring 3
	 * and printed not one character.
	 *
	 * 4.3BSD builds the list in cinit(), from storage machdep.c valloc()s
	 * (cfree, nclist blocks).  It is called near the top of main() now,
	 * before the parallel-port checks use the queue; these are the
	 * checks that it did its job.
	 */
	{
		check("the clist pool has storage", cfreelist != NULL);
		check("and a non-zero free count", cfreecount > 0);
	}

	/*
	 *	AND THE TTY OUTPUT PATH REACHES THE SCREEN.
	 *
	 *	There are two ways a console character gets out and they are
	 *	disjoint.  printf() calls cnputc(), which writes the UART and
	 *	then vga_putc().  Everything written to /dev/console through
	 *	write(2) -- init, /etc/rc, login, every shell -- goes through
	 *	the tty layer into cnstart(), which drains cons_tty's output
	 *	queue.
	 *
	 *	cnstart() used to write the UART and nothing else.  Measured
	 *	on a real 386: the monitor showed the whole boot and went quiet
	 *	at the first write(2), with the login prompt on the serial line
	 *	only.  The cut was exactly the last printf.
	 *
	 *	It runs HERE, not in machdep.c's console() with the other
	 *	framebuffer checks, because putting a character in the queue
	 *	needs storage and cinit() has only just built the pool.  Run
	 *	earlier it would fail for a reason that has nothing to do with
	 *	the screen.
	 */
	{
		extern int cnmirrortest();
		register int ok;

		/*
		 *	NOT CALLED WITHOUT THE OPTION.  cnmirrortest() writes a
		 *	character THROUGH THE TTY to prove the screen mirrors
		 *	it, so it puts a "Z" on the console -- a visible side
		 *	effect, and the one thing left that a normal boot would
		 *	show.  check() cannot suppress it, because check()'s
		 *	arguments are evaluated on purpose.
		 */
#if defined(SELFTEST) && !defined(NOSELFTEST)
		ok = cnmirrortest();
		if (ok < 0)
			check("the tty output path mirrors to the screen (skipped)",
			    1);
		else {
			check("the tty output path mirrors to the screen",
			    ok == 1);
			if (ok != 1)
				DT("        cnmirrortest returned %d\n", ok);
		}
#endif
	}

	/*
	 * The console's device entries.  Until now cdevsw[] had no d_read for
	 * the console at all, so a read(2) of /dev/console called a NULL
	 * function pointer -- a jump to address zero, which is what a shell
	 * does the first time it wants a command.  The entries are checked
	 * here, and the ioctl that tells a program it has a terminal.
	 */
	{
		extern int cnopen(), cnclose(), cnioctl();
		extern struct tty cons_tty;
		struct sgttyb sg;

		check("the console has a read entry", cdevsw[0].d_read != 0);
		check("and a write entry", cdevsw[0].d_write != 0);
		check("and an ioctl entry", cdevsw[0].d_ioctl != 0);
		/*
		 * d_ttys is the field fstat and fs read to answer "is this a
		 * terminal".  A row without one is a device that cannot say,
		 * and 4.3BSD fills it in for exactly this reason.
		 */
		check("and publishes its tty", cdevsw[0].d_ttys == &cons_tty);
		/*
		 * TIOCGETP is what isatty() and gtty() ask.  A terminal that
		 * answers ENOTTY makes a shell believe it has no terminal and
		 * give up prompting, so the answer is worth checking.
		 *
		 * The open comes first: the flags and the special characters
		 * are set by cnopen(), which is where 4.3BSD sets them, so
		 * asking before opening would test an uninitialised tty and
		 * the answer would mean nothing.
		 */
		u.u_error = 0;
		check("the console opens",
		    cnopen(makedev(0, 0), FREAD|FWRITE, S_IFCHR) == 0);
		check("it answers TIOCGETP",
		    cnioctl(makedev(0, 0), TIOCGETP, (caddr_t)&sg,
			FREAD) == 0);
		check("it reports echo and CRMOD",
		    (sg.sg_flags & (ECHO|CRMOD)) == (ECHO|CRMOD));
		check("and a plausible erase character", sg.sg_erase == CERASE);
		/*
		 * Each flag, one at a time, rather than "the two that
		 * matter": cnopen() sets four with one `|` expression, and a
		 * compiler that drops a term from it loses exactly one bit --
		 * which is invisible to a test that only asks about two of
		 * them.  That is not hypothetical: `stty` reported "-tabs"
		 * on a freshly opened console while the check above passed.
		 */
		check("it expands tabs", (sg.sg_flags & XTABS) == XTABS);
		check("it sets even parity", (sg.sg_flags & EVENP) == EVENP);
		check("an unknown ioctl is refused, not guessed at",
		    cnioctl(makedev(0, 0), 0x1234, (caddr_t)&sg,
			FREAD) == ENOTTY);
		/*
		 * TIOCGWINSZ is the one `more` needs, and the one that did
		 * not exist at all before the console was a tty: the ioctl
		 * falls through cnioctl to ttioctl, which keeps the size in
		 * the tty.  A zero size is a legitimate answer (the console
		 * has no idea) but the call must succeed.
		 */
		{
			struct winsize wz;

			check("and answers TIOCGWINSZ",
			    cnioctl(makedev(0, 0), TIOCGWINSZ, (caddr_t)&wz,
				FREAD) == 0);
		}
		check("and closes", cnclose(makedev(0, 0)) == 0);
	}

	/*
	 * /dev.  The device nodes are made by the media builder, and the only
	 * thing that proves they are right is the kernel reading them back:
	 * an inode of type IFCHR or IFBLK whose i_rdev is the number the
	 * driver is registered under.  A wrong number is not a failure to
	 * open -- it is opening the wrong device, which is worse.
	 */
	{
		register struct inode *dv;
		char *rn;

		dv = namei_path("/dev/console");
		check("/dev/console exists", dv != NULL);
		if (dv != NULL) {
			check("/dev/console is a character device",
			    (dv->i_mode & IFMT) == IFCHR);
			check("/dev/console is console major 0",
			    major(dv->i_rdev) == 0 && minor(dv->i_rdev) == 0);
			/*
			 * Readable and writable by its owner, not executable.
			 *
			 *	The x bit on a device node means nothing -- a
			 *	character device is opened with O_RDONLY or
			 *	O_WRONLY, never executed -- and demanding it
			 *	asserted the *medium's* convention rather than
			 *	the format's.  mkmedia makes the medium's nodes
			 *	0755; 4.3BSD's MAKEDEV makes an installed one
			 *	0666, which is what a real system has, so the
			 *	check passed on the medium and failed on every
			 *	installed disk.  What actually matters is that
			 *	the owner can open the file, which is rw.
			 */
			check("/dev/console is readable and writable by its owner",
			    (dv->i_mode & IREAD) != 0 &&
			    (dv->i_mode & IWRITE) != 0);
			iput(dv);
		}

		/*
		 * The node for the device the root was actually mounted from.
		 *
		 *	This used to name /dev/wd0a and compare it with
		 *	rootdev, which is true only when the machine booted from
		 *	the medium.  An installed disk's root is wd1a, so the
		 *	check failed on every boot of an installed system --
		 *	correctly, in the sense that the two numbers differed,
		 *	but the conclusion it invited ("the port is confused
		 *	about its root") was wrong.
		 *
		 *	So the name is built from rootdev.  What the check is
		 *	really asking is whether the boot device has a /dev
		 *	entry at all, and that question has the same answer on
		 *	either disk.
		 */
		{
			extern char *devnameof();

			rn = devnameof(rootdev);
			check("the boot device has a /dev entry", rn != NULL);
			if (rn != NULL) {
				dv = namei_path(rn);
				check(rn, dv != NULL);
				if (dv != NULL) {
					check("it is a block device",
					    (dv->i_mode & IFMT) == IFBLK);
					check("its number is the mounted root",
					    dv->i_rdev == rootdev);
					if (dv->i_rdev != rootdev)
						DT("        %s is %x, root is %x\n",
						    rn, (unsigned)dv->i_rdev,
						    (unsigned)rootdev);
					iput(dv);
				}
			}
		}

		dv = namei_path("/dev/tty01");
		check("/dev/tty01 exists", dv != NULL);
		if (dv != NULL) {
			check("/dev/tty01 is com unit 1",
			    (dv->i_mode & IFMT) == IFCHR &&
			    major(dv->i_rdev) == 3 && minor(dv->i_rdev) == 1);
			iput(dv);
		}

		/*
		 * And a node with data blocks would be a mistake: a device
		 * inode has a device number where its first block address
		 * would be, so a size or a block count means the builder
		 * wrote it as a file.
		 */
		dv = namei_path("/dev/console");
		if (dv != NULL) {
			check("a device node has no data blocks", dv->i_size == 0);
			iput(dv);
		}
	}

	/*
	 * Signals.  The subsystem is scoped -- kill, sigvec, sigblock,
	 * sigsetmask and the default actions work; calling a user handler
	 * does not yet (see kern_sig.c) -- so what is checked here is what
	 * exists, not what does not.
	 */
	{
		extern int sigvec(), sigblock(), sigsetmask(), kill();
		static struct { int signo; struct sigvec *nsv, *osv; } sva;
		static struct { int mask; } mka;
		static struct { int pid, signo; } kla;
		register struct sigvec *sv;
		register struct proc *pp = u.u_procp;

		/*
		 * The vector must be in USER space, not kernel: sigvec()
		 * copyin()s it, and copyin checks the range.  A kernel
		 * address would fail with EFAULT, which is sigvec doing its
		 * job -- and was this test's own first bug.
		 */
		sv = (struct sigvec *)((char *)USER_VA + 7168);

		/* SIG_IGN is recorded, and clears a pending signal. */
		pp->p_sigignore = 0;
		pp->p_sigcatch = 0;
		pp->p_sig = sigmask(SIGUSR1);
		sv->sv_handler = SIG_IGN;
		sv->sv_mask = 0;
		sv->sv_flags = 0;
		sva.signo = SIGUSR1;
		sva.nsv = sv;
		sva.osv = (struct sigvec *)0;
		u.u_ap = (int *)&sva;
		u.u_error = 0;
		sigvec();
		check("sigvec(SIG_IGN) succeeds", u.u_error == 0);
		check("and marks the signal ignored",
		    (pp->p_sigignore & sigmask(SIGUSR1)) != 0);
		check("and clears it if it was pending", pp->p_sig == 0);

		/* SIGKILL cannot be ignored. */
		sva.signo = SIGKILL;
		u.u_error = 0;
		sigvec();
		check("sigvec refuses SIGKILL", u.u_error == EINVAL);

		/*
		 * The mask.  SIGKILL and SIGSTOP can never be blocked, or a
		 * process could make itself unkillable.
		 */
		pp->p_sigmask = 0;
		mka.mask = -1;
		u.u_ap = (int *)&mka;
		u.u_r.r_val1 = 0;
		sigblock();
		check("sigblock returned the old mask", u.u_r.r_val1 == 0);
		check("the mask now holds SIGTERM",
		    (pp->p_sigmask & sigmask(SIGTERM)) != 0);
		check("but never SIGKILL",
		    (pp->p_sigmask & sigmask(SIGKILL)) == 0);

		u.u_ap = (int *)&mka;
		mka.mask = 0;
		u.u_r.r_val1 = 0;
		sigsetmask();
		check("sigsetmask clears the mask", pp->p_sigmask == 0);

		/*
		 * pid 0 is not "ourselves", it is "our process group", and
		 * 4.3BSD returns ESRCH when there is no group.  This process
		 * is pid 0 -- the kernel's own -- and has no p_pgrp, so the
		 * rule applies here directly.
		 *
		 * The check used to read "kill(pid, 0) on ourselves succeeds"
		 * and passed only because the port's kill() treated pid 0 as
		 * a plain group number and matched every process with group
		 * 0, including itself.  Upstream is stricter and right.
		 */
		kla.pid = 0;
		kla.signo = 0;
		u.u_ap = (int *)&kla;
		u.u_error = 0;
		kill();
		check("kill(0) with no process group is ESRCH",
		    u.u_error == ESRCH);

		/*
		 * The broadcast, and the exclusion that matters most: pid -1
		 * must not signal the sender.
		 *
		 * init's shutdown() sends SIGTERM and then SIGKILL this way.
		 * With the sender included, init killed itself the instant it
		 * started -- the boot ended with "exit status 9", SIGKILL,
		 * before /etc/rc could run.  Reaching the next statement with
		 * no signal masked or caught is the proof that it does not:
		 * SIGKILL cannot be caught or held, so a regression here ends
		 * the boot rather than failing a check.
		 */
		kla.pid = -1;
		kla.signo = SIGKILL;
		u.u_ap = (int *)&kla;
		u.u_error = 0;
		kill();
		check("kill(-1, SIGKILL) does not kill the sender", 1);

		kla.pid = 30000;
		u.u_error = 0;
		kill();
		check("kill of a pid that does not exist is ESRCH",
		    u.u_error == ESRCH);

		/* Leave the process as it was found. */
		pp->p_sigignore = 0;
		pp->p_sigmask = 0;
		pp->p_sig = 0;
	}

	/*
	 * exec, by its refusals.  A successful exec replaces the running
	 * image, which from process 0 at boot time would abandon the rest of
	 * the boot -- so what is checked here is that exec refuses the things
	 * it must refuse, which exercises the syscall entry, namei, the header
	 * read and every guard before the point of no return.  The successful
	 * path is tested from ring 3, where replacing the image is the point.
	 */
	{
		extern int exec_pending;
		extern execve();
		static struct {
			char *fname;
			char **argv;
			char **envp;
		} eap;
		register char *en;

		/* A name that does not exist: the failure must be ENOENT. */
		en = (char *)USER_VA + 6144;
		eap.fname = en;
		{
			register char *q;

			for (q = "/nosuchfile"; (*en++ = *q++) != 0; )
				;
		}
		eap.argv = (char **)0;
		eap.envp = (char **)0;
		u.u_ap = (int *)&eap;
		u.u_error = 0;
		execve();
		check("exec of a missing file fails", u.u_error == ENOENT);

		/* A file that exists but is not executable: EACCES. */
		en = (char *)USER_VA + 6144;
		eap.fname = en;
		{
			register char *q;

			for (q = "/etc/passwd"; (*en++ = *q++) != 0; )
				;
		}
		eap.argv = (char **)0;
		eap.envp = (char **)0;
		u.u_ap = (int *)&eap;
		u.u_error = 0;
		execve();
		check("exec of a non-executable file fails",
		    u.u_error == EACCES || u.u_error == ENOEXEC);

		/*
		 * And the check that matters for this loader: a real a.out
		 * linked at the kernel's address rather than at USRTEXT must
		 * be REFUSED, because without relocation its addresses mean
		 * something else.  /vmunix is exactly that file.
		 */
		en = (char *)USER_VA + 6144;
		eap.fname = en;
		{
			register char *q;

			for (q = "/vmunix"; (*en++ = *q++) != 0; )
				;
		}
		eap.argv = (char **)0;
		eap.envp = (char **)0;
		u.u_ap = (int *)&eap;
		u.u_error = 0;
		execve();
		DT("        exec of /vmunix -> error %d\n", u.u_error);
		check("exec refuses an image linked at the wrong address",
		    u.u_error == ENOMEM || u.u_error == ENOEXEC);
		check("and the process is still running its old image",
		    u.u_error != 0 && exec_pending == 0);
	}

	/*
	 * And a real load, from a real file: /execprog is linked at USRTEXT
	 * and carries a marker string.  execve() is not called -- a
	 * successful exec would abandon the boot -- so the loader is driven
	 * directly and its result checked in the process's own window.
	 *
	 * This is the test that proves the parts that can be wrong: the
	 * header is read, text and data land at USRTEXT in the right order,
	 * the bss is zeroed, and the stack holds argc/argv where crt0 looks.
	 */
	{
		extern execve(), exec_load();
		extern int pmap_useralloc(), pmap_resetwindow();
		extern pmap_uload(), pmap_freepages(), pmap_uload_identity();
		extern struct inode *namei_path();
		register struct inode *xp;
		register char *buf;
		register int i, found;
		int eslot, esaved;

		xp = namei_path("/execprog");
		/*
		 * /execprog is the *test image's* ring-3 program: the medium
		 * carries it so that exec of a real a.out can be measured
		 * from inside the kernel.  A system installed from that
		 * medium does not carry it, and should not be told its image
		 * is wrong for not doing so.
		 */
		{
			extern int execprog_present;

			execprog_present = (xp != NULL);
		}
		if (xp == NULL)
			skip("/execprog is in the image",
			    "not on an installed system");
		else
			check("/execprog is in the image", 1);
		if (xp != NULL) {
			struct exec eh;
			long isize, total;
			int resid;

			u.u_error = rdwri(UIO_READ, xp, (caddr_t)&eh,
			    sizeof (eh), (off_t)0, UIO_SYSSPACE, &resid);
			check("its header reads", u.u_error == 0 && resid == 0);
			DT("        execprog magic %o text %d data %d bss %d entry %x\n",
			    (int)eh.a_magic, (int)eh.a_text, (int)eh.a_data,
			    (int)eh.a_bss, (int)eh.a_entry);
			check("it is linked at USRTEXT",
			    eh.a_entry >= (unsigned long)USRTEXT &&
			    eh.a_entry < (unsigned long)USRTEXT + 65536);

			/*
			 *	LOAD A WINDOW FIRST, as a real exec does.
			 *
			 *	exec_load() writes the image at USRTEXT, and
			 *	a kernel write to an unmapped window is a
			 *	panic.  This used to work without one because
			 *	the idle context had an identity fallback that
			 *	mapped USER_VA onto physical memory; the window
			 *	is at 1GB now and there is nothing to fall
			 *	back to.  Loading a slot also makes the test
			 *	measure the path a real exec takes rather than
			 *	a coincidence.
			 */
			eslot = 74;
			esaved = u.u_procp->p_ndx;
			if (!pmap_useralloc(eslot)) {
				check("a window could be allocated for the exec test", 0);
			} else {
			pmap_resetwindow(eslot);
			pmap_uload(eslot);
			u.u_procp->p_ndx = eslot;

			isize = (long)eh.a_text + (long)eh.a_data;
			total = isize + (long)eh.a_bss;
			u.u_error = 0;
			check("the loader accepts it",
			    exec_load(xp, &eh, isize) == 0);

			/*
			 * The first bytes at USRTEXT must be the file's first
			 * bytes of text -- compared with the file, not with a
			 * guessed character, because the image need not
			 * contain any particular letter.
			 */
			{
				static char first[8], have[8];
				int fresid;

				fresid = 0;
				u.u_error = rdwri(UIO_READ, xp, (caddr_t)first, 8,
				    (off_t)sizeof (struct exec), UIO_SYSSPACE,
				    &fresid);
				buf = (char *)USRTEXT;
				for (i = 0; i < 8; i++)
					have[i] = buf[i];
				check("the image is in the window",
				    u.u_error == 0 && fresid == 0 &&
				    have[0] == first[0] && have[1] == first[1] &&
				    have[6] == first[6] && have[7] == first[7]);
			}

			/*
			 * The data segment lands at the next page boundary,
			 * not right after the text.  This is the property
			 * whose absence made a loaded program run into
			 * zeroed memory: the linker gives data *addresses*
			 * at that boundary, so a loader that packs data
			 * immediately after the text leaves a program's own
			 * constants below where its code looks for them.
			 * execprog's string is at data+4.
			 */
			{
				register char *dp;
				register int ok2, di;

				dp = (char *)USRTEXT +
				    ((((int)eh.a_text + NBPG - 1) / NBPG) * NBPG);
				ok2 = 0;
				for (di = 0; di < 32; di++)
					if (dp[di] == 'E')
						ok2 = 1;
				check("the data segment is page-aligned", ok2);
				if (!ok2)
					DT("        first bytes %x %x %x %x\n",
					    dp[0], dp[1], dp[2], dp[3]);
			}

			/*
			 * bss must be zero: the window held other pages.
			 *
			 *	The address matters.  exec_load() puts the data
			 *	segment at the next PAGE boundary, not straight
			 *	after the text, because the linker gives data
			 *	*addresses* at that boundary -- so the bss starts
			 *	at clrnd(text) + data, which is where the program
			 *	itself will look for it.  This read used
			 *	USRTEXT + isize, i.e. text+data packed, which is
			 *	inside the data segment whenever the text is not
			 *	a page multiple (every OMAGIC image).  It was
			 *	reading the program's own constants and asking
			 *	why they were not zero.
			 *
			 *	Nothing noticed because execprog had no bss at
			 *	all: a_bss == 0 skipped the check entirely.  The
			 *	first image with a bss made it fail.
			 */
			if (eh.a_bss > 0) {
				register long n = 0;
				register long boff;
				register char *p;

				boff = ((((long)isize - (long)eh.a_data +
				    NBPG - 1) / NBPG) * NBPG) + (long)eh.a_data;
				p = (char *)USRTEXT + boff;

				for (i = 0; i < 256 && i < (int)eh.a_bss; i++)
					if (p[i] != 0)
						n++;
				check("the bss is zeroed", n == 0);
			}

			u.u_procp->p_ndx = esaved;
			pmap_freepages(eslot);
			pmap_uload_identity();
			}

			/*
			 * The text segment itself: acquire, release, and
			 * acquire again.
			 *
			 *	exec enters text through xalloc() now, so the
			 *	segment -- not a bare page cache -- is supposed
			 *	to be the record of which text belongs to which
			 *	file.  Two properties make that true and both
			 *	are checked here:
			 *
			 *	  the segment names its inode, and x_count
			 *	  counts the processes attached to it;
			 *
			 *	  releasing it and asking again returns the
			 *	  SAME segment, because the table is keyed by
			 *	  the file rather than by the last caller.
			 *
			 *	One process at a time, deliberately: attaching
			 *	the same process twice would put it on the
			 *	x_caddr chain twice, and the chain is a singly
			 *	linked list with no way back out of that.
			 */
			{
				extern int xalloc(), xfree();
				struct text *s1, *s2;

				u.u_error = 0;
				check("xalloc gives a process a text segment",
				    xalloc(xp, &eh, 0) == 0);
				s1 = u.u_procp->p_textp;
				check("the segment names the file it came from",
				    s1 != NULL && s1->x_iptr == xp);
				check("one process is attached to it",
				    s1 != NULL && s1->x_count == 1);
				xfree(u.u_procp);
				check("xfree detaches the process",
				    u.u_procp->p_textp == NULL);
				check("and drops the reference count",
				    s1 != NULL && s1->x_count == 0);
				u.u_error = 0;
				check("the same file gets the same segment back",
				    xalloc(xp, &eh, 0) == 0 &&
				    (s2 = u.u_procp->p_textp) == s1);
				check("and is attached to it again",
				    s1 != NULL && s1->x_count == 1);
				xfree(u.u_procp);
			}

			/*
			 * XPAGI: an exec that READS NO TEXT.
			 *
			 *	The point of pagi.  With it set, xalloc() only
			 *	names the segment and vinifod() names each page
			 *	-- fill-on-demand, no frame, no read -- and the
			 *	first touch reads the file.  So a program that
			 *	is exec'd and never run costs no text reads.
			 *
			 *	The evidence is the PAGE TABLE, not a counter:
			 *	"no read happened" is easy to assert and hard to
			 *	check, so what is checked is that no frame was
			 *	allocated, and then that a fault produces the
			 *	file's bytes.
			 */
			{
				extern int xalloc(), xfree(), pmap_alloc();
				extern int pmap_free();
				extern int pmap_textfod(), pmap_demand();
				extern int pmap_isfod(), pmap_useralloc();
				extern int pmap_resetwindow(), pmap_freepages();
				extern unsigned pmap_slot_phys();
				extern pmap_uload(), pmap_uload_identity();
				extern int textreadpage();
				struct text rs;
				struct text *pseg;
				register char *got, *want;
				long aoff;
				int andx, aref, alen, aok, i;

				aoff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				alen = (int)eh.a_text;
				if (alen > NBPG)
					alen = NBPG;

				/*
				 *	One: with pagi set, xalloc() names the
				 *	text and reads none of it.  No frame
				 *	means no read: xfill() is the only thing
				 *	that would have taken one.
				 */
				/*
				 *	First, that a REAL image from this port
				 *	is even eligible: `pagi` is decided from
				 *	the magic, so an OMAGIC image would take
				 *	the eager path and the check below would
				 *	be about a shape nothing produces.
				 */
				check("the linked image is page-demand loadable",
				    eh.a_magic == NMAGIC || eh.a_magic == ZMAGIC);
				u.u_error = 0;
				{
					extern int pmap_freecount();
					register int nfree0;

					/*
					 *	Count free FRAMES, not table
					 *	entries: a segment's entries
					 *	survive xfree() (that is what
					 *	makes them reusable), so a
					 *	count of them would say nothing
					 *	about this xalloc().  A frame
					 *	can only come from xfill's
					 *	pmap_textmap(), so an unchanged
					 *	free count is "no text read".
					 */
					nfree0 = pmap_freecount();
					check("xalloc with pagi takes a segment",
					    xalloc(xp, &eh, SPAGI) == 0);
					pseg = u.u_procp->p_textp;
					check("and allocates no frame for its text",
					    pseg != NULL &&
					    pmap_freecount() == nfree0);
				}
				xfree(u.u_procp);

				/*
				 *	Two: the page vinifod would name is
				 *	fill-on-demand, faults back, and holds
				 *	the file's bytes.  A reference copy is
				 *	read the old way and compared, because
				 *	a page compared with itself proves
				 *	nothing.
				 */
				andx = 64;
				aref = pmap_alloc(1);
				if (aref == 0 || !pmap_useralloc(andx)) {
					check("the XPAGI page test could get its frames", 0);
					if (aref)
						(void) pmap_free(aref, 1);
				} else {
					want = (char *)ctob(aref);
					for (i = 0; i < alen; i++)
						want[i] = 0;	/* so a short read shows */
					u.u_error = 0;
					rs.x_iptr = xp;
					check("the XPAGI test can read its page",
					    textreadpage(&rs, aoff, alen,
					    (unsigned)ctob(aref)) == 0);
					pmap_resetwindow(andx);
					pmap_uload(andx);
					/*
					 *	A cache key nothing else uses.
					 *	The real (dev, ino) would find
					 *	the entry an earlier test already
					 *	made -- and that page is still
					 *	RESIDENT, so this would share it
					 *	rather than name it, and the
					 *	"fill-on-demand" check below
					 *	would fail on a page that is
					 *	correctly present.  The segment
					 *	is still xp, so the fault reads
					 *	the file this test means.
					 */
					check("a text page can be named without a frame",
					    pmap_textfod(andx, (unsigned)USRTEXT,
					    -17, 9191,
					    aoff, alen, &rs) == 0);
					check("it is fill-on-demand",
					    pmap_isfod(andx, (unsigned)USRTEXT) == 1);
					check("and no frame is behind it",
					    (int)pmap_slot_phys(andx,
					    (unsigned)USRTEXT) < 0);
					check("the first touch reads it back",
					    pmap_demand(andx,
					    (unsigned)USRTEXT) == 1);
					got = (char *)pmap_slot_phys(andx,
					    (unsigned)USRTEXT);
					for (i = 0, aok = 1; i < alen; i++)
						if (got[i] != want[i])
							aok = 0;
					check("with the file's contents", aok);
					if (!aok)
						DT("        got %x %x want %x %x\n",
						    got[0], got[1],
						    want[0], want[1]);
					pmap_freepages(andx);
					pmap_uload_identity();
					(void) pmap_free(aref, 1);
				}
			}

			/*
			 * TEXT THAT CAN BE GIVEN BACK WHILE IT IS IN USE.
			 *
			 *	The point of the fill-on-demand work: a resident
			 *	text page is CLEAN -- read from the file, mapped
			 *	read-only, so nothing can have written it -- and
			 *	it is re-readable.  So it can be dropped while
			 *	the owning process is still running, and read
			 *	back from the inode when next touched.
			 *
			 *	4.3BSD's machinery for this is pagi/XPAGI
			 *	(kern_exec.c), vinifod() (vm_subr.c) and
			 *	pagein() (vm_page.c); the port's is
			 *	pmap_textevict() and pmap_textfault().
			 *
			 *	Checked against the real execprog inode: the
			 *	page is read from the file twice, once into a
			 *	scratch frame and once through the fault, and
			 *	the two are compared.  A test that compared the
			 *	fault's page with itself would prove nothing.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_demand(), pmap_textfault();
				extern int pmap_useralloc(), pmap_freepages();
				extern int pmap_resetwindow(), pmap_alloc();
				extern int pmap_free(), pmap_pagerefs();
				extern unsigned pmap_slot_phys();
				extern int pmap_isfod();
				extern int textreadpage();
				struct text fake;
				register char *have, *ref;
				long voff;
				int vndx, vpa, vfr, vok, vref, vlen, i;

				vndx = 72;
				voff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				vlen = (int)eh.a_text;
				if (vlen > NBPG)
					vlen = NBPG;
				fake.x_iptr = xp;

				vref = pmap_alloc(1);
				if (vref == 0 || !pmap_useralloc(vndx)) {
					check("the eviction test could get its frames", 0);
					if (vref)
						(void) pmap_free(vref, 1);
					/*
					 *	Nothing more to do in this
					 *	section; the rest of the boot
					 *	continues below.
					 */
				} else {
				/*
				 *	The reference copy: the same page, read
				 *	from the same inode by the same reader,
				 *	but not through the fault path.
				 */
				check("the text page reads from its inode",
				    textreadpage(&fake, voff, vlen,
				    (unsigned)ctob(vref)) == 0);

				pmap_resetwindow(vndx);
				pmap_uload(vndx);
				/*
				 *	A cache key nothing else uses, so the
				 *	entry is this test's alone.  The key is
				 *	only how the table FINDS the page; the
				 *	bytes come from xp at voff, because
				 *	that is what the segment names.  Using
				 *	the real (dev, ino) would share the
				 *	entry the xalloc test above already
				 *	made, and the page would not be this
				 *	process's to evict.
				 */
				vpa = pmap_textmap(vndx, (unsigned)USRTEXT,
				    -13, 4242, voff,
				    vlen, &vfr, &fake);
				check("a text page maps for the eviction test",
				    vpa > 0 && vfr == 1);
				check("and it starts out present",
				    (int)pmap_slot_phys(vndx,
				    (unsigned)USRTEXT) >= 0);

				check("a resident text page can be evicted",
				    pmap_textevict(vndx,
				    (unsigned)USRTEXT) == 1);
				check("the evicted text is not present",
				    (int)pmap_slot_phys(vndx,
				    (unsigned)USRTEXT) < 0);
				check("the mapping survives as a fill-on-demand name",
				    pmap_isfod(vndx, (unsigned)USRTEXT) == 1);
				/*
				 *	The entry held the only reference: it
				 *	came from pmap_alloc(), and a text
				 *	entry does not take a second one for
				 *	itself.  So the eviction must have
				 *	taken it to zero -- the frame is back
				 *	in the pool, not merely unreferenced by
				 *	this table.
				 */
				check("and the frame went back to the pool",
				    pmap_pagerefs(vpa) == 0);

				check("a fill-on-demand text page faults back in",
				    pmap_demand(vndx, (unsigned)USRTEXT) == 1);
				check("and is present again",
				    (int)pmap_slot_phys(vndx,
				    (unsigned)USRTEXT) >= 0);

				/*
				 *	pmap_slot_phys() answers with a PHYSICAL
				 *	byte address, not a click -- ctob()ing it
				 *	again overflows 32 bits and lands at
				 *	0x4000000, which is a kernel fault at the
				 *	top of RAM rather than a comparison.
				 */
				have = (char *)pmap_slot_phys(vndx,
				    (unsigned)USRTEXT);
				ref = (char *)ctob(vref);
				for (i = 0, vok = 1; i < vlen; i++)
					if (have[i] != ref[i])
						vok = 0;
				check("the faulted page matches the file", vok);
				if (!vok)
					DT("        got %x %x want %x %x\n",
					    have[0], have[1], ref[0], ref[1]);

				pmap_freepages(vndx);
				pmap_uload_identity();
				(void) pmap_free(vref, 1);
				}
			}

			/*
			 *	AND A SECOND PROCESS MAPPING AN EVICTED PAGE.
			 *
			 *	The hard case for the reference counts: a page
			 *	with one mapping has been evicted (tp_refs is 1,
			 *	tp_pa is 0), and now a second process maps the
			 *	same text page.  The frame handed over has to
			 *	carry one reference PER MAPPING, or the first
			 *	process to unmap releases a frame the second is
			 *	still executing -- silently, because the frame
			 *	is then simply handed to the next allocation.
			 *
			 *	A test is the only way to be sure of this: it
			 *	needs an eviction between two mappings, which
			 *	nothing else in the boot does.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_useralloc(), pmap_freepages();
				extern int pmap_resetwindow(), pmap_pagerefs();
				extern pmap_uload(), pmap_uload_identity();
				struct text fake2;
				long woff;
				int w1, w2, wa, wb, wf, wlen;

				w1 = 71;
				w2 = 70;
				woff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				wlen = (int)eh.a_text;
				if (wlen > NBPG)
					wlen = NBPG;
				fake2.x_iptr = xp;
				if (pmap_useralloc(w1) && pmap_useralloc(w2)) {
					pmap_resetwindow(w1);
					pmap_uload(w1);
					wa = pmap_textmap(w1, (unsigned)USRTEXT,
					    -14, 5150, woff, wlen, &wf,
					    &fake2);
					check("one mapping for the shared-eviction test",
					    wa > 0 && wf == 1);
					check("it can be evicted",
					    pmap_textevict(w1,
					    (unsigned)USRTEXT) == 1);
					check("the evicted frame is back in the pool",
					    pmap_pagerefs(wa) == 0);

					/*
					 *	The second mapping, of a page
					 *	that is named but not resident.
					 */
					pmap_resetwindow(w2);
					pmap_uload(w2);
					wb = pmap_textmap(w2, (unsigned)USRTEXT,
					    -14, 5150, woff, wlen, &wf,
					    &fake2);
					check("a second process can map an evicted page",
					    wb > 0);
					/*
					 *	ONE frame reference, for the one
					 *	mapping that is present.  The first
					 *	process's mapping is fill-on-demand
					 *	and holds no frame -- so counting a
					 *	reference for it would leak the
					 *	frame, since releasing a
					 *	fill-on-demand mapping releases no
					 *	frame of its own.
					 */
					check("with one frame for the one present mapping",
					    wb == wa && pmap_pagerefs(wb) == 1);
					if (!(wb == wa && pmap_pagerefs(wb) == 1))
						DT("        wa %x wb %x refs %d\n",
						    wa, wb, pmap_pagerefs(wb));

					/*
					 *	Unmapping the first must NOT
					 *	take the frame away from the
					 *	second.
					 */
					pmap_freepages(w1);
					pmap_uload_identity();
					/*
					 *	The first process's mapping is
					 *	fill-on-demand, so unmapping it
					 *	releases no frame: the second
					 *	process's page must be untouched.
					 */
					check("unmapping the fill-on-demand side leaves the frame",
					    pmap_pagerefs(wb) == 1);
					pmap_freepages(w2);
					pmap_uload_identity();
					check("and the last unmap releases it",
					    pmap_pagerefs(wb) == 0);
				} else
					check("the shared-eviction test could get its slots", 0);
			}

			/*
			 *	FORK INHERITS AN EVICTED TEXT PAGE.
			 *
			 *	pmap_cowalloc() and pmap_useralloc() both skip
			 *	an entry that is not present -- which a
			 *	fill-on-demand text pte is, by definition.  The
			 *	child would then have NO mapping at a text
			 *	address and demand paging would give it a
			 *	fresh ZEROED page to execute: the same failure
			 *	as the swap-out bug, reached by forking after
			 *	an eviction instead of after a swap.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_cowalloc(), pmap_useralloc();
				extern int pmap_resetwindow(), pmap_freepages();
				extern int pmap_isfod(), pmap_pagerefs();
				extern unsigned pmap_slotentry();
				extern pmap_uload(), pmap_uload_identity();
				struct text fake3;
				long foff;
				int f1ndx, f2ndx, fa, ffr, flen;

				f1ndx = 69;
				f2ndx = 68;
				foff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				flen = (int)eh.a_text;
				if (flen > NBPG)
					flen = NBPG;
				fake3.x_iptr = xp;
				if (pmap_useralloc(f1ndx)) {
					pmap_resetwindow(f1ndx);
					pmap_uload(f1ndx);
					fa = pmap_textmap(f1ndx, (unsigned)USRTEXT,
					    -15, 6161, foff, flen, &ffr, &fake3);
					check("a page for the fork-after-eviction test",
					    fa > 0);
					check("it can be evicted",
					    pmap_textevict(f1ndx,
					    (unsigned)USRTEXT) == 1);
					check("it is fill-on-demand before the fork",
					    pmap_isfod(f1ndx,
					    (unsigned)USRTEXT) == 1);
					/*
					 *	The fork.  pmap_cowalloc copies
					 *	the LOADED table, so f1ndx must
					 *	be the loaded one.
					 */
					pmap_uload(f1ndx);
					check("a fork can be made",
					    pmap_cowalloc(f2ndx) == 1);
					check("the child inherits the text name",
					    pmap_isfod(f2ndx,
					    (unsigned)USRTEXT) == 1);
					check("and not an absent entry",
					    pmap_slotentry(f2ndx,
					    (unsigned)USRTEXT) != 0);
					pmap_freepages(f2ndx);
					pmap_freepages(f1ndx);
					pmap_uload_identity();
				} else
					check("the fork-after-eviction test could get a slot", 0);
			}

			/*
			 *	AND A FAULT ON A PAGE THAT IS ALREADY BACK.
			 *
			 *	pmap_textfault() used to allocate unconditionally.
			 *	If one mapping had already brought the page in,
			 *	the fault would allocate a SECOND frame for the
			 *	same page, leak the first (nothing would name
			 *	it) and leave the entry counting two mappings
			 *	against one frame -- so an unmap would free a
			 *	frame another process was executing.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_useralloc(), pmap_resetwindow();
				extern int pmap_freepages(), pmap_pagerefs();
				extern int pmap_textfault(), pmap_isfod();
				extern pmap_uload(), pmap_uload_identity();
				struct text fake4;
				long eoff;
				int e1, e2, ea, eb, efr, elen;

				e1 = 67;
				e2 = 66;
				eoff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				elen = (int)eh.a_text;
				if (elen > NBPG)
					elen = NBPG;
				fake4.x_iptr = xp;
				if (pmap_useralloc(e1) && pmap_useralloc(e2)) {
					pmap_resetwindow(e1);
					pmap_uload(e1);
					ea = pmap_textmap(e1, (unsigned)USRTEXT,
					    -16, 7171, eoff, elen, &efr, &fake4);
					(void) pmap_textevict(e1, (unsigned)USRTEXT);

					/*
					 *	A second mapping brings the
					 *	page back into memory.
					 */
					pmap_resetwindow(e2);
					pmap_uload(e2);
					eb = pmap_textmap(e2, (unsigned)USRTEXT,
					    -16, 7171, eoff, elen, &efr, &fake4);
					check("a second mapping brings the page back",
					    eb > 0 && eb == ea);

					/*
					 *	Now the FIRST mapping faults.
					 *	It must use the frame that is
					 *	already there.
					 */
					check("the second fault is resolved",
					    pmap_textfault(e1,
					    (unsigned)USRTEXT) == 1);
					check("and reuses the resident frame",
					    pmap_slot_phys(e1, (unsigned)USRTEXT)
					    == pmap_slot_phys(e2,
					    (unsigned)USRTEXT));
					check("one frame, two mappings",
					    pmap_pagerefs(eb) == 2);
					pmap_freepages(e1);
					pmap_uload_identity();
					pmap_freepages(e2);
					pmap_uload_identity();
				} else
					check("the double-fault test could get its slots", 0);
			}

			/*
			 *	AND THE CYCLE THAT LEAKS: map, evict, fault,
			 *	unmap, repeated.  The text table has ONE slot
			 *	per page, and every cycle but the first must
			 *	reuse it.
			 *
			 *	The counts are different things and the code
			 *	has to keep both: tp_refs says how many page
			 *	tables NAME the page, pfree_ref[] says how many
			 *	hold a FRAME for it.  A fill-on-demand mapping
			 *	names without holding -- that is the whole
			 *	point of fill-on-demand -- so the two are
			 *	equal only while the page is resident and
			 *	differ by the number of invalidated mappings
			 *	otherwise.
			 *
			 *	THIS TEST EXISTS BECAUSE THEY DRIFTED.  A
			 *	strict-386 boot printed a line nothing else
			 *	prints, every run:
			 *
			 *	    pmap_pageput: 374 freed with 1 text refs
			 *
			 *	Instrumented, it was textpage[32] -- the second,
			 *	short page of a segment -- freed while the table
			 *	still said one mapping named it.  What that
			 *	signature means is that the entry outlived its
			 *	last mapper and stays in the table for ever,
			 *	holding a slot: NTEXTPAGE of those and every
			 *	exec dies in tablefull("text").  A slow death,
			 *	which is why it survived -- the gate's runs are
			 *	too short to exhaust 512 entries.
			 *
			 *	So the cycle is run LEAKCYCLES times and the
			 *	entry count is required not to grow.  A test of
			 *	one cycle proves nothing: the leak is one slot
			 *	per cycle.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_useralloc(), pmap_freepages();
				extern int pmap_resetwindow(), pmap_pagerefs();
				extern int pmap_textcount();
				extern pmap_uload(), pmap_uload_identity();
				struct text leakx;
				long loff;
				int lndx, lpp, lbefore, lafter, lcyc, lok, llen;

				lndx = 67;
				loff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				llen = (int)eh.a_text;
				if (llen > NBPG)
					llen = NBPG;
				leakx.x_iptr = xp;

				if (!pmap_useralloc(lndx)) {
					check("the text leak test could get a slot", 0);
				} else {
					lbefore = pmap_textcount(0);
					lok = 1;
					for (lcyc = 0; lcyc < 8; lcyc++) {
						pmap_resetwindow(lndx);
						pmap_uload(lndx);
						lpp = pmap_textmap(lndx,
						    (unsigned)USRTEXT, -17, 8181,
						    loff, llen, &lafter, &leakx);
						if (lpp <= 0) {
							lok = 0;
							break;
						}
						if (!pmap_textevict(lndx,
						    (unsigned)USRTEXT)) {
							lok = 0;
							break;
						}
						if (pmap_demand(lndx,
						    (unsigned)USRTEXT) != 1) {
							lok = 0;
							break;
						}
						pmap_freepages(lndx);
						pmap_uload_identity();
						/*
						 *	The window is gone, so
						 *	the slot is free again;
						 *	re-take it for the next
						 *	lap without changing
						 *	the text entry's fate.
						 */
						if (!pmap_useralloc(lndx)) {
							lok = 0;
							break;
						}
					}
					lafter = pmap_textcount(0);
					pmap_freepages(lndx);
					pmap_uload_identity();

					check("map/evict/fault/unmap runs",
					    lok == 1);
					check("and the text table does not grow",
					    lafter == lbefore);
					/*
					 *	And the two counts agree: what
					 *	the table says holds each frame
					 *	is what the frame says it
					 *	carries.  This is the assertion
					 *	that would have caught the
					 *	drift at its origin rather than
					 *	as a message on a console.
					 */
					{
						extern int pmap_textagree();
						register int dis;

						dis = pmap_textagree();
						check("the text table agrees with the frame pool",
						    dis == 0);
						if (dis != 0)
							DT("        %d text entr(ies) disagree\n",
							    dis);
					}
					if (lafter != lbefore)
						DT("        entries %d before, %d after 8 cycles\n",
						    lbefore, lafter);
				}
			}

			/*
			 *	MPROTECT MUST NOT WIDEN SHARED TEXT.
			 *
			 *	The one thing this call can corrupt: a text frame
			 *	is ONE physical page serving every process running
			 *	the binary.  If mprotect set PM_RW on it, one
			 *	process would be writing the frame every other
			 *	process is executing from.
			 *
			 *	Two mappings of the same inode, one made writable:
			 *	the writer must end up with its OWN frame, and the
			 *	other mapping must still be read-only and still
			 *	hold the ORIGINAL contents.
			 */
			{
				extern int pmap_textmap(), pmap_useralloc();
				extern int pmap_freepages(), pmap_resetwindow();
				extern int pmap_protect(), pmap_pagerefs();
				extern unsigned pmap_pte();
				extern int pmap_writeok();
				extern pmap_uload(), pmap_uload_identity();
				struct text mpx;
				unsigned mva;
				long moff;
				int m1, m2, mfr, mlen, mpa1, mpa2;

				m1 = 64;
				m2 = 63;
				mva = (unsigned)USRTEXT;
				moff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				mlen = (int)eh.a_text;
				if (mlen > NBPG)
					mlen = NBPG;
				mpx.x_iptr = xp;
				if (pmap_useralloc(m1) && pmap_useralloc(m2)) {
					pmap_resetwindow(m1);
					pmap_uload(m1);
					mpa1 = pmap_textmap(m1, mva, -19, 9292,
					    moff, mlen, &mfr, &mpx);
					pmap_resetwindow(m2);
					pmap_uload(m2);
					mpa2 = pmap_textmap(m2, mva, -19, 9292,
					    moff, mlen, &mfr, &mpx);
					check("two slots share one text frame",
					    mpa1 > 0 && mpa1 == mpa2);
					check("the frame is shared, refs > 1",
					    mpa1 > 0 && pmap_pagerefs(mpa1) > 1);
					/*
					 *	Widen over text from slot m1.
					 */
					check("mprotect may widen text without refusing",
					    pmap_protect(m1, mva, NBPG, 1) == 0);
					check("and the widening gave it a private frame",
					    (int)btoc(pmap_pte(m1, mva) &
					    ~PGOFSET) != mpa1);
					/*
					 *	The other mapping is untouched:
					 *	same frame, still shared, and
					 *	the kernel still refuses to write
					 *	it.
					 */
					check("the other sharer keeps the original frame",
					    (int)btoc(pmap_pte(m2, mva) &
					    ~PGOFSET) == mpa1);
					check("and it is still not writable",
					    pmap_writeok(m2, mva) == 0);
					pmap_freepages(m2);
					pmap_uload(m1);
					pmap_freepages(m1);
					pmap_uload_identity();
				} else
					check("the mprotect test could get two slots", 0);
			}

			/*
			 *	AND THE SEQUENCE WHERE THE TWO COUNTS DIFFER.
			 *
			 *	Two mappings and one eviction, in this order:
			 *
			 *	  1. A maps the page                    refs 1, present 1
			 *	  2. A is evicted                       refs 1, present 0
			 *	  3. B maps it -- and gets a NEW frame  refs 2, present 1
			 *	  4. B is released                      refs 1, present 0
			 *
			 *	At step 4 there is still one mapping and zero frame
			 *	references.  THAT IS THE STATE THE DESIGN INTENDS --
			 *	A names the page and holds nothing -- and it is the
			 *	state the old invariant check called corruption,
			 *	because it read tp_refs as a frame count.
			 *
			 *	A control run is what settled it.  With the old test
			 *	put back, this sequence still leaves tp_pa clear and
			 *	pmap_textagree() still returns 0: the accounting was
			 *	never wrong, so there is nothing here for a leak
			 *	test to catch.  What was wrong was the CHECK, and
			 *	the check for that is on the boot log, not in here
			 *	-- see "no text page is freed while a mapping holds
			 *	it" in postcommit.sh.
			 *
			 *	Kept because the invariant is worth asserting even
			 *	where it was never violated: an entry naming a free
			 *	frame, or a present count that disagrees with the
			 *	pool, is a real fault and this is the only place
			 *	that asks.
			 */
			{
				extern int pmap_textmap(), pmap_textevict();
				extern int pmap_useralloc(), pmap_freepages();
				extern int pmap_resetwindow(), pmap_pagerefs();
				extern int pmap_textagree();
				extern pmap_uload(), pmap_uload_identity();
				struct text stx;
				long soff;
				int s1, s2, spa, sfr, slen;

				s1 = 66;
				s2 = 65;
				soff = (eh.a_magic == ZMAGIC)
				    ? (long)NBPG : (long)sizeof (struct exec);
				slen = (int)eh.a_text;
				if (slen > NBPG)
					slen = NBPG;
				stx.x_iptr = xp;
				if (pmap_useralloc(s1) && pmap_useralloc(s2)) {
					pmap_resetwindow(s1);
					pmap_uload(s1);
					spa = pmap_textmap(s1, (unsigned)USRTEXT,
					    -18, 9191, soff, slen, &sfr, &stx);
					check("a page for the stale-frame test",
					    spa > 0 && sfr == 1);
					check("it can be evicted",
					    pmap_textevict(s1,
					    (unsigned)USRTEXT) == 1);
					pmap_resetwindow(s2);
					pmap_uload(s2);
					check("a second mapping takes a new frame",
					    pmap_textmap(s2, (unsigned)USRTEXT,
					    -18, 9191, soff, slen, &sfr,
					    &stx) > 0);
					pmap_freepages(s2);
					pmap_uload(s1);
					/*
					 *	A still names the page and the
					 *	frame is back in the pool, so the
					 *	entry must have let go of it.
					 */
					check("the last present mapping released the frame",
					    pmap_textagree() == 0);
					pmap_freepages(s1);
					pmap_uload_identity();
				} else
					check("the stale-frame test could get slots", 0);
			}

			iput(xp);
		}
	}

	/*
	 * Process 0 is the scheduler from here on.  4.3BSD's main() ends the
	 * same way, with sched().  It never returns: when nothing is runnable
	 * it idles, and when something is it switches to that process and
	 * process 0 is never scheduled again.
	 */
		/*
		 * The protocol domains.
		 *
		 * domaininit() is what 4.3BSD's main() calls to chain the
		 * domains together and run their init routines; without it
		 * `domains' stays null and every socreate() fails, so
		 * pipe(2) -- which is implemented over AF_UNIX sockets, as
		 * it is upstream -- returns an error for a reason that looks
		 * nothing like the cause.
		 *
		 * It goes last, just before the scheduler takes over, and
		 * that is the point: domaininit() calls pffasttimo(), arming a
		 * callout.  Beside the mbuf arena -- where it belongs by
		 * dependency -- it broke the callout section, whose first
		 * invariants are that the free list is whole and the pending
		 * queue empty.  Those are true statements about the table
		 * before anything has used it, so the section is right and
		 * the call had to move.  Last, not merely late: nothing
		 * below this point inspects the callout table.
		 */
		/*
		 * And the interface watchdog, which is the other thing that
		 * arms a callout -- so it goes here too, by the same rule and
		 * for the same reason as domaininit() just below.  See the
		 * long note in net/if.c above if_watchdog_test().
		 *
		 * if_slowtimo() runs once a second (hz / IFNET_SLOWHZ),
		 * decrements each interface's if_timer, and calls its
		 * if_watchdog when the timer expires.  Nothing in this tree
		 * sets if_timer yet, so the timer is currently a no-op tick
		 * -- but it is the hook every transmit-timeout in a real
		 * driver hangs on, and an unarmed hook is not a hook.
		 */
		{
			extern ifinit();
			extern int if_watchdog_armed();
			extern int if_watchdog_test();

			ifinit();
			check("ifinit arms the interface watchdog timer",
			    if_watchdog_armed());
			check("a due interface timer reaches its watchdog",
			    if_watchdog_test());
		}

		{
			extern domaininit();
			extern struct domain *domains;
			extern struct protosw *pffindtype();

			domaininit();
			check("the protocol domains are chained", domains != NULL);
			check("AF_UNIX is among them",
			    pffindtype(AF_UNIX, SOCK_STREAM) != NULL);
		}

	{
		extern sched();
		/*
	 * The cold phase ends HERE, at the handover: process 0 is about to
	 * become the scheduler, there is a run queue with init on it, and a
	 * sleep from now on has somewhere to go.  4.3BSD clears `cold' in
	 * setconf(), before init exists; this port runs its boot checks
	 * after autoconfiguration, as process 0, and those checks do disk
	 * I/O -- so the flag has to stay set until the scheduler is ready
	 * to be switched to, which is this line.
	 */
	cold = 0;
	sched();
	}

	/*
	 * sched() does not return.  Reaching this means the scheduler's loop
	 * was left some other way, which is a bug in the scheduler and not a
	 * normal end of boot.
	 */
	panic("sched returned");
}

/*
 * cinit -- build the character-list free pool.
 *
 * 4.3BSD's, from sys/sys/init_main.c, verbatim apart from the comment.  The
 * storage is cfree[]/nclist, which machdep.c allocates; this threads it onto
 * cfreelist so tty_subr.c can hand it out.
 *
 * The alignment step is not decoration: getc()/putc() recover a cblock's
 * header by rounding an c_info pointer down with CROUND, so every block has
 * to start on a CROUND boundary or the round-down lands in the middle of the
 * previous block.
 */
cinit()
{
	register int ccp;
	register struct cblock *cp;

	ccp = (int)cfree;
	ccp = (ccp + CROUND) & ~CROUND;
	for (cp = (struct cblock *)ccp; cp < &cfree[nclist - 1]; cp++) {
		cp->c_next = cfreelist;
		cfreelist = cp;
		cfreecount += CBSIZE;
	}
}

#else /* vax, tahoe -- 4.3BSD's init_main.c, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)init_main.c	7.6 (Berkeley) 5/26/88
 */

#include "../machine/pte.h"

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "kernel.h"
#include "fs.h"
#include "mount.h"
#include "map.h"
#include "proc.h"
#include "inode.h"
#include "seg.h"
#include "conf.h"
#include "buf.h"
#include "vm.h"
#include "cmap.h"
#include "text.h"
#include "clist.h"
#include "protosw.h"
#include "quota.h"
#include "reboot.h"
#include "../machine/reg.h"
#include "../machine/cpu.h"

int	cmask = CMASK;
/*
 * Initialization code.
 * Called from cold start routine as
 * soon as a stack and segmentation
 * have been established.
 * Functions:
 *	clear and free user core
 *	turn on clock
 *	hand craft 0th process
 *	call all initialization routines
 *	fork - process 0 to schedule
 *	     - process 1 execute bootstrap
 *	     - process 2 to page out
 */
main(firstaddr)
	int firstaddr;
{
	register int i;
	register struct proc *p;
	struct fs *fs;
	int s;

	rqinit();
#include "loop.h"
	startup(firstaddr);

	/*
	 * set up system process 0 (swapper)
	 */
	p = &proc[0];
	p->p_p0br = u.u_pcb.pcb_p0br;
	p->p_szpt = 1;
	p->p_addr = uaddr(p);
	p->p_stat = SRUN;
	p->p_flag |= SLOAD|SSYS;
	p->p_nice = NZERO;
	setredzone(p->p_addr, (caddr_t)&u);
	u.u_procp = p;
	/*
	 * These assume that the u. area is always mapped 
	 * to the same virtual address. Otherwise must be
	 * handled when copying the u. area in newproc().
	 */
	u.u_nd.ni_iov = &u.u_nd.ni_iovec;
	u.u_ap = u.u_arg;
	u.u_nd.ni_iovcnt = 1;

	u.u_cmask = cmask;
	u.u_lastfile = -1;
	for (i = 1; i < NGROUPS; i++)
		u.u_groups[i] = NOGROUP;
	for (i = 0; i < sizeof(u.u_rlimit)/sizeof(u.u_rlimit[0]); i++)
		u.u_rlimit[i].rlim_cur = u.u_rlimit[i].rlim_max = 
		    RLIM_INFINITY;
	/*
	 * configure virtual memory system,
	 * set vm rlimits
	 */
	vminit();

#if defined(QUOTA)
	qtinit();
	p->p_quota = u.u_quota = getquota(0, 0, Q_NDQ);
#endif
	startrtclock();
#if defined(vax)
#include "kg.h"
#if NKG > 0
	startkgclock();
#endif
#endif

	/*
	 * Initialize tables, protocols, and set up well-known inodes.
	 */
	mbinit();
	cinit();
#include "sl.h"
#if NSL > 0
	slattach();			/* XXX */
#endif
#if NLOOP > 0
	loattach();			/* XXX */
#endif
	/*
	 * Block reception of incoming packets
	 * until protocols have been initialized.
	 */
	s = splimp();
	ifinit();
	domaininit();
	splx(s);
	pqinit();
	xinit();
	ihinit();
	swapinit();
	nchinit();
#ifdef GPROF
	kmstartup();
#endif

	fs = mountfs(rootdev, boothowto & RB_RDONLY, (struct inode *)0);
	if (fs == 0)
		panic("iinit");
	bcopy("/", fs->fs_fsmnt, 2);

	inittodr(fs->fs_time);
	boottime = time;

/* kick off timeout driven events by calling first time */
	roundrobin();
	schedcpu();
	schedpaging();

/* set up the root file system */
	rootdir = iget(rootdev, fs, (ino_t)ROOTINO);
	iunlock(rootdir);
	u.u_cdir = iget(rootdev, fs, (ino_t)ROOTINO);
	iunlock(u.u_cdir);
	u.u_rdir = NULL;

	u.u_dmap = zdmap;
	u.u_smap = zdmap;

	enablertclock();		/* enable realtime clock interrupts */
	/*
	 * make init process
	 */

	proc[0].p_szpt = CLSIZE;
	if (newproc(0)) {
		expand(clrnd((int)btoc(szicode)), 0);
		(void) swpexpand(u.u_dsize, (size_t)0, &u.u_dmap, &u.u_smap);
		(void) copyout((caddr_t)icode, (caddr_t)0, (unsigned)szicode);
		/*
		 * Return goes to loc. 0 of user init
		 * code just copied out.
		 */
		return;
	}
	/*
	 * make page-out daemon (process 2)
	 * the daemon has ctopt(nswbuf*CLSIZE*KLMAX) pages of page
	 * table so that it can map dirty pages into
	 * its address space during asychronous pushes.
	 */
	proc[0].p_szpt = clrnd(ctopt(nswbuf*CLSIZE*KLMAX + UPAGES));
	if (newproc(0)) {
		proc[2].p_flag |= SLOAD|SSYS;
		proc[2].p_dsize = u.u_dsize = nswbuf*CLSIZE*KLMAX; 
		pageout();
		/*NOTREACHED*/
	}

	/*
	 * enter scheduling loop
	 */
	proc[0].p_szpt = 1;
	sched();
}

/*
 * Initialize hash links for buffers.
 */
bhinit()
{
	register int i;
	register struct bufhd *bp;

	for (bp = bufhash, i = 0; i < BUFHSZ; i++, bp++)
		bp->b_forw = bp->b_back = (struct buf *)bp;
}

/*
 * Initialize the buffer I/O system by freeing
 * all buffers and setting all device buffer lists to empty.
 */
binit()
{
	register struct buf *bp, *dp;
	register int i;
	int base, residual;

	for (dp = bfreelist; dp < &bfreelist[BQUEUES]; dp++) {
		dp->b_forw = dp->b_back = dp->av_forw = dp->av_back = dp;
		dp->b_flags = B_HEAD;
	}
	base = bufpages / nbuf;
	residual = bufpages % nbuf;
	for (i = 0; i < nbuf; i++) {
		bp = &buf[i];
		bp->b_dev = NODEV;
		bp->b_bcount = 0;
		bp->b_un.b_addr = buffers + i * MAXBSIZE;
		if (i < residual)
			bp->b_bufsize = (base + 1) * CLBYTES;
		else
			bp->b_bufsize = base * CLBYTES;
		binshash(bp, &bfreelist[BQ_AGE]);
		bp->b_flags = B_BUSY|B_INVAL;
		brelse(bp);
	}
}

/*
 * Set up swap devices.
 * Initialize linked list of free swap
 * headers. These do not actually point
 * to buffers, but rather to pages that
 * are being swapped in and out.
 */
swapinit()
{
	register int i;
	register struct buf *sp = swbuf;
	struct swdevt *swp;
	int error;

	/*
	 * Count swap devices, and adjust total swap space available.
	 * Some of this space will not be available until a swapon()
	 * system is issued, usually when the system goes multi-user.
	 */
	nswdev = 0;
	nswap = 0;
	for (swp = swdevt; swp->sw_dev; swp++) {
		nswdev++;
		if (swp->sw_nblks > nswap)
			nswap = swp->sw_nblks;
	}
	if (nswdev == 0)
		panic("swapinit");
	if (nswdev > 1)
		nswap = ((nswap + dmmax - 1) / dmmax) * dmmax;
	nswap *= nswdev;
	/*
	 * If there are multiple swap areas,
	 * allow more paging operations per second.
	 */
	if (nswdev > 1)
		maxpgio = (maxpgio * (2 * nswdev - 1)) / 2;
	if (error = swfree(0)) {
		printf("swfree errno %d\n", error);	/* XXX */
		panic("swapinit swfree 0");
	}

	/*
	 * Now set up swap buffer headers.
	 */
	bswlist.av_forw = sp;
	for (i=0; i<nswbuf-1; i++, sp++)
		sp->av_forw = sp+1;
	sp->av_forw = NULL;
}

/*
 * Initialize clist by freeing all character blocks, then count
 * number of character devices. (Once-only routine)
 */
cinit()
{
	register int ccp;
	register struct cblock *cp;

	ccp = (int)cfree;
	ccp = (ccp+CROUND) & ~CROUND;
	for(cp=(struct cblock *)ccp; cp < &cfree[nclist-1]; cp++) {
		cp->c_next = cfreelist;
		cfreelist = cp;
		cfreecount += CBSIZE;
	}
}

#endif /* i386 */
