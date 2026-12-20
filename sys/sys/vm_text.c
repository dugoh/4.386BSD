/*
 * vm_text.c -- 4.3BSD's text, and this machine's.
 *
 *	usr/src is one source tree for two machines, so a file they need
 *	differently holds BOTH, and the machine chooses.  That is not an
 *	invention: 4.3BSD does it in this very directory -- subr_xxx.c wraps
 *	its whole body in `#if !defined(vax) && !defined(tahoe)'.
 *
 *	The #else branch is the release's file VERBATIM, so a VAX build
 *	compiles exactly what Berkeley shipped.  Measured for vm_mem.c: the
 *	object is byte-identical to compiling the release's file on its own
 *	(ROADMAP 3.8).
 *
 *	The #if branch is this port's, unchanged from what the i386 kernel
 *	compiled before this file grew a second half -- which is why the
 *	i386 build is unaffected by the change.
 */

#if defined(i386)

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_text.c	7.3 (Berkeley) 3/25/87
 */

#include "param.h"
#include "systm.h"
#include "map.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "inode.h"
#include "buf.h"
#include "seg.h"
#include "vm.h"
#include "cmap.h"
#include "uio.h"
#include "exec.h"
#include "errno.h"		/* ENOEXEC, from xfill's read */

#include "../machine/pte.h"
#include "../machine/cpu.h"
#include "../machine/vmparam.h"	/* USRTEXT, and NBPG via machparam.h */

#define X_LOCK(xp) { \
	while ((xp)->x_flag & XLOCK) { \
		(xp)->x_flag |= XWANT; \
		sleep((caddr_t)(xp), PSWP); \
	} \
	(xp)->x_flag |= XLOCK; \
}
#define	XUNLOCK(xp) { \
	if ((xp)->x_flag & XWANT) \
		wakeup((caddr_t)(xp)); \
	(xp)->x_flag &= ~(XLOCK|XWANT); \
}
#define FREE_AT_HEAD(xp) { \
	(xp)->x_forw = xhead; \
	xhead = (xp); \
	(xp)->x_back = &xhead; \
	if (xtail == &xhead) \
		xtail = &(xp)->x_forw; \
	else \
		(xp)->x_forw->x_back = &(xp)->x_forw; \
}
#define FREE_AT_TAIL(xp) { \
	(xp)->x_back = xtail; \
	*xtail = (xp); \
	xtail = &(xp)->x_forw; \
	/* x_forw is NULL */ \
}
#define	ALLOC(xp) { \
	*((xp)->x_back) = (xp)->x_forw; \
	if ((xp)->x_forw) \
		(xp)->x_forw->x_back = (xp)->x_back; \
	else \
		xtail = (xp)->x_back; \
	(xp)->x_forw = NULL; \
	(xp)->x_back = NULL; \
}

/*
 * We place free text table entries on a free list.
 * All text images are treated as "sticky,"
 * and are placed on the free list (as an LRU cache) when unused.
 * They may be reclaimed from the free list until reused.
 * Files marked sticky are locked into the table, and are never freed.
 * For machines with limited swap space, this may result
 * in filling up swap, and thus we allow a limit
 * to be placed on the number of text images to cache.
 * (In that case, really should change the algorithm
 * for freeing a text when the cache is full;
 * should free least-recently-used text rather than current one.)
 */
struct	text *xhead, **xtail;		/* text table free list */
int	xcache;				/* number of "sticky" texts retained */
int	maxtextcache = -1;		/* maximum number of "sticky" texts */
struct	xstats xstats;			/* cache statistics */

/*
 * initialize text table
 */
xinit()
{
	register struct text *xp;

	xtail = &xhead;
	for (xp = text; xp < textNTEXT; xp++)
		FREE_AT_TAIL(xp);
	if (maxtextcache == -1)
		maxtextcache = ntext;
}

/*
 * relinquish use of the shared text segment of a process.
 *
 *	Takes the process, where upstream takes none and uses u.u_procp.
 *	That is a deviation forced by a structural difference: 4.3BSD's
 *	text is gone the moment the process exits, because its page table
 *	is gone; here a zombie keeps its window until the slot is reaped, so
 *	the segment is released at reap time and the process being released
 *	is not the one running the call.  Passing u.u_procp there released
 *	the REAPER's text segment -- the same mistake that made vrelvm()
 *	free the reaper's address space, and it would have been invisible
 *	until the text table filled.
 */
xfree(p)
	register struct proc *p;
{
	register struct text *xp;

	if (p == NULL)
		p = u.u_procp;
	if (p == NULL || (xp = p->p_textp) == NULL)
		return;
	xstats.free++;
	X_LOCK(xp);
	if (--xp->x_count == 0 && (xp->x_iptr->i_mode & ISVTX) == 0) {
		if (xcache >= maxtextcache || xp->x_flag & XTRC ||
		    xp->x_iptr->i_nlink == 0) {			/* XXX */
			xp->x_rssize -= vmemfree(tptopte(p, 0),
				(int)p->p_tsize);
			if (xp->x_rssize != 0)
				panic("xfree rssize");
			while (xp->x_poip)
				sleep((caddr_t)&xp->x_poip, PSWP+1);
			xp->x_flag &= ~XLOCK;
			xuntext(xp);
			FREE_AT_HEAD(xp);
		} else {
			xcache++;
			xstats.free_cache++;
			xccdec(xp, p);
#if defined(tahoe)	
			xp->x_ckey = 0;
#endif
			FREE_AT_TAIL(xp);
		}
	} else {
#if defined(tahoe)
		if (xp->x_count == 0)
			xp->x_ckey = 0;
#endif
		xccdec(xp, p);
		xstats.free_inuse++;
	}
	xunlink(p);
	XUNLOCK(xp);
	p->p_textp = NULL;
}

/*
 * xfill -- map a text segment's pages into the current process and read
 * whatever the table did not already have.
 *
 *	This is the port's replacement for upstream's
 *
 *		rdwri(UIO_READ, ip, (caddr_t)ctob(tptov(u.u_procp, 0)),
 *		    (int)ep->a_text, (off_t)sizeof (struct exec), 2, 0);
 *
 *	On a VAX the text is at a fixed virtual address in every process, so
 *	one read into P0 fills the segment for everybody.  Here each process
 *	has its own page table, the pages are shared frames, and only a page
 *	the table has never seen needs the file -- so the loop is per page,
 *	and *fresh says which.
 *
 *	The file offset comes from the magic.  Upstream can hardcode
 *	sizeof(struct exec) because no VAX file is ZMAGIC; this port's linker
 *	writes them, and reading a ZMAGIC text from offset 32 loads 4064 bytes
 *	of padding as the program's first instructions.
 *
 *	Returns 0, or -1 if a page could not be mapped or read.
 */
static int
xfill(xp, ep)
	register struct text *xp;
	register struct exec *ep;
{
	extern int pmap_textmap();
	register int ndx, pa;
	long off, txoff;
	int fresh, resid;
	unsigned len;

	if (u.u_procp == NULL || xp->x_iptr == NULL)
		return (-1);
	ndx = u.u_procp->p_ndx;
	txoff = (ep->a_magic == ZMAGIC) ? (long)NBPG : (long)sizeof (struct exec);

	for (off = 0; off < (long)ep->a_text; off += NBPG) {
		len = (unsigned)((long)ep->a_text - off);
		if (len > (unsigned)NBPG)
			len = (unsigned)NBPG;
		pa = pmap_textmap(ndx, (unsigned)(USRTEXT + off),
		    xp->x_iptr->i_dev, (long)xp->x_iptr->i_number,
		    txoff + off, (int)len, &fresh, xp);
		if (pa < 0) {
			/*
			 *	No window: process 0 and the boot self-test
			 *	call exec_load() directly, and USER_VA is their
			 *	identity mapping.  They run no programs, so
			 *	there is no segment to share -- read straight
			 *	in, as exec_load() always did for them.
			 */
			resid = 0;
			u.u_error = rdwri(UIO_READ, xp->x_iptr,
			    (caddr_t)(USRTEXT + off), (int)len,
			    (off_t)(txoff + off), UIO_SYSSPACE, &resid);
			if (u.u_error)
				return (-1);
			if (resid != 0) {
				u.u_error = ENOEXEC;
				return (-1);
			}
			continue;
		}
		if (!fresh)
			continue;
		resid = 0;
		u.u_error = rdwri(UIO_READ, xp->x_iptr, (caddr_t)ctob(pa),
		    (int)len, (off_t)(txoff + off), UIO_SYSSPACE, &resid);
		if (u.u_error)
			return (-1);
		if (resid != 0) {
			u.u_error = ENOEXEC;
			return (-1);
		}
	}
	return (0);
}

/*
 * textreadpage -- read one text page of a segment from its file.
 *
 *	The read half of the port's fill-on-demand: pmap_textfault() has a
 *	frame and a (segment, offset) pair and needs the bytes, and reading
 *	files is not pmap.c's business.  Upstream splits the same way --
 *	pagein() has the pte and calls into the pager for the data.
 *
 *	The inode is held by the SEGMENT (xalloc took a reference), so there
 *	is no namei and no iget here: x_iptr is valid for as long as the
 *	segment is, which is exactly as long as any of its ptes can exist.
 *
 *	`len' is the valid byte count, which is a page except for the last
 *	page of a text whose size is not a page multiple.  Anything past it in
 *	the frame is not part of the program and is deliberately not
 *	initialised -- it can never be executed.
 */
int
textreadpage(xp, off, len, phys)
	register struct text *xp;
	long off;
	int len;
	unsigned phys;
{
	int resid;

	if (xp == 0 || xp->x_iptr == 0 || len <= 0)
		return (-1);
	if (len > NBPG)
		len = NBPG;
	resid = 0;
	u.u_error = rdwri(UIO_READ, xp->x_iptr, (caddr_t)phys, len,
	    (off_t)off, UIO_SYSSPACE, &resid);
	if (u.u_error)
		return (-1);
	if (resid != 0) {
		/*
		 *	Short read: the file does not have the page the text
		 *	segment claims.  That is a corrupt or truncated
		 *	binary, and a page of zeros would execute as
		 *	nonsense -- which is worse than refusing.
		 */
		u.u_error = ENOEXEC;
		return (-1);
	}
	return (0);
}

/*
 * vinifod -- name a segment's text pages without reading them.
 *
 *	4.3BSD's vinifod() (vm_subr.c) walks the text pte's and turns each into
 *	a fill-on-demand entry carrying pg_fod, pg_fileno and pg_blkno, with
 *	the block resolved through bmap() at exec time.  pagein() fills it on
 *	the first touch.
 *
 *	Same idea, different mechanism, and the difference is worth stating:
 *	this port's pte carries an INDEX into the text page table rather than a
 *	block number, and the block is resolved when the page is actually read
 *	(textreadpage(), through rdwri() -> bmap()).  Resolving at fault time
 *	costs one bmap per fault that upstream avoids; it also means a program
 *	whose text is never run pays for no bmap at all, which is the point of
 *	the whole exercise.
 *
 *	Upstream's call also covers the DATA pages from the inode (PG_FTEXT
 *	with the count extending past the text), and that half is now done
 *	elsewhere: exec_load() NAMES the data pages with pmap_datafod() and
 *	they are read on first touch in pmap_datafault(), with an eager
 *	fallback for an image that is not demand-loadable.  So this function
 *	handles the text alone because the data has its own path, not because
 *	the data is still eager.
 *
 *	Returns 0, or -1 if a page could not be named.
 */
int
vinifod(xp, ep)
	register struct text *xp;
	register struct exec *ep;
{
	extern int pmap_textfod();
	register int ndx;
	long off, txoff;
	unsigned len;

	if (u.u_procp == NULL || xp == NULL || xp->x_iptr == NULL)
		return (-1);
	ndx = u.u_procp->p_ndx;
	txoff = (ep->a_magic == ZMAGIC) ? (long)NBPG : (long)sizeof (struct exec);

	for (off = 0; off < (long)ep->a_text; off += NBPG) {
		len = (unsigned)((long)ep->a_text - off);
		if (len > (unsigned)NBPG)
			len = (unsigned)NBPG;
		if (pmap_textfod(ndx, (unsigned)(USRTEXT + off),
		    xp->x_iptr->i_dev, (long)xp->x_iptr->i_number,
		    txoff + off, (int)len, xp) < 0)
			return (-1);
	}
	return (0);
}

/*
 * Attach to a shared text segment.
 * If there is no shared text, just return.
 * If there is, hook up to it:
 * if it is not currently being used, it has to be read
 * in from the inode (ip); the written bit is set to force it
 * to be written out as appropriate.
 * If it is being used, but is not currently in core,
 * a swap has to be done to get it back.
 */
xalloc(ip, ep, pagi)
	struct exec *ep;
	register struct inode *ip;
{
	register struct text *xp;
	register size_t ts;

	if (ep->a_text == 0)
		return (0);
	xstats.alloc++;
	while ((xp = ip->i_text) != NULL) {
		if (xp->x_flag&XLOCK) {
			/*
			 * Wait for text to be unlocked,
			 * then start over (may have changed state).
			 */
			xwait(xp);
			continue;
		}
		X_LOCK(xp);
		if (xp->x_back) {
			xstats.alloc_cachehit++;
			ALLOC(xp);
			xcache--;
		} else
			xstats.alloc_inuse++;
		xp->x_count++;
		u.u_procp->p_textp = xp;
		xlink(u.u_procp);
		XUNLOCK(xp);
#if defined(tahoe)
		ckeyrelease(u.u_procp->p_ckey);
		if (ckey_cnt[xp->x_ckey])
			ckey_cnt[xp->x_ckey]++;
		else		/* dead key */
			xp->x_ckey = getcodekey();
		u.u_procp->p_ckey = xp->x_ckey;
#endif
		/*
		 *	And the pages, into THIS process's window.
		 *
		 *	Upstream does not do this here because on a VAX the
		 *	text is at the same virtual address in every process,
		 *	so the segment's pages are already where the new
		 *	process expects them once its pte's are pointed at
		 *	them.  Here every process has its own page table, and
		 *	exec has just reset this one -- so the mappings have
		 *	to be made again, even though the frames are shared
		 *	and no file is read.
		 */
		if (xfill(xp, ep) < 0)
			return (-1);
		return (0);
	}
	xp = xhead;
	if (xp == NULL) {
		/*
		 *	No segment available.  Upstream kills the process,
		 *	and so does this -- exec has already reset the window,
		 *	so there is no old image to go back to and this
		 *	process cannot continue as anything.
		 */
		tablefull("text");
		psignal(u.u_procp, SIGKILL);
		return (-1);
	}
	ALLOC(xp);
	if (xp->x_iptr) {
		xstats.alloc_cacheflush++;
		xuntext(xp);
		xcache--;
	}
	xp->x_flag = XLOAD|XLOCK;
	if (pagi)
		xp->x_flag |= XPAGI;
	ts = clrnd(btoc(ep->a_text));
	xp->x_size = ts;
	if (vsxalloc(xp) == NULL) {
		swkill(u.u_procp, "xalloc: no swap space");
		return (-1);
	}
	xp->x_count = 1;
	xp->x_ccount = 0;
	xp->x_rssize = 0;
	xp->x_iptr = ip;
	ip->i_flag |= ITEXT;
	ip->i_text = xp;
	ip->i_count++;
	u.u_procp->p_textp = xp;
	xlink(u.u_procp);
	if (pagi == 0) {
		settprot(RW);
		u.u_procp->p_flag |= SKEEP;
		/*
		 *	Upstream reads the text into tptov(p, 0) -- the
		 *	process's own P0 text region -- because on a VAX that
		 *	is where the text lives and the read can go straight
		 *	there.  The port's equivalent is xfill(), which maps
		 *	each page through the text table and reads the file
		 *	into the frame.
		 *
		 *	The offset is derived from the magic rather than
		 *	being sizeof(struct exec): a ZMAGIC file page-aligns
		 *	its text, and reading one from offset 32 loads padding
		 *	as the program's first instructions.  Upstream never
		 *	sees a ZMAGIC file on the VAX and hardcodes 32; this
		 *	port's linker writes them.
		 */
		if (xfill(xp, ep) < 0) {
			u.u_procp->p_flag &= ~SKEEP;
			settprot(RO);
			XUNLOCK(xp);
			xp->x_flag &= ~XLOAD;
			return (-1);
		}
		u.u_procp->p_flag &= ~SKEEP;
	}
	settprot(RO);
#if defined(tahoe)
	ckeyrelease(u.u_procp->p_ckey);
	xp->x_ckey = getcodekey();
	u.u_procp->p_ckey = xp->x_ckey;
#endif
	xp->x_flag &= ~XLOAD;
	XUNLOCK(xp);
	return (0);
}

/*
 * Lock and unlock a text segment from swapping
 */
xlock(xp)
	register struct text *xp;
{

	X_LOCK(xp);
}

/*
 * Wait for xp to be unlocked if it is currently locked.
 */
xwait(xp)
	register struct text *xp;
{

	X_LOCK(xp);
	XUNLOCK(xp);
}

xunlock(xp)
	register struct text *xp;
{

	XUNLOCK(xp);
}

/*
 * Decrement the in-core usage count of a shared text segment,
 * which must be locked.  When the count drops to zero,
 * free the core space.
 */
xccdec(xp, p)
	register struct text *xp;
	register struct proc *p;
{

	if (--xp->x_ccount == 0) {
		/*
		 *	THERE IS NOTHING TO SWAP OUT FIRST, and the branch
		 *	that wrote it is gone.
		 *
		 *	Upstream had two cases here: a text segment that had
		 *	been written to (XWRIT) was pushed to the drum as a
		 *	page-table image before its frames were released, and
		 *	one that had not was simply dropped.  This port's text
		 *	is inode-backed: a reclaimed page is dropped and read
		 *	back from the file on the next touch (PM_FOD), so
		 *	neither case has anything to write.
		 *
		 *	The old code called it anyway, and the call was wrong
		 *	in a way that only worked by accident.  It reached
		 *	upstream's eight-argument swap() through this port's
		 *	three-argument one, so K&R bound the arguments
		 *	positionally:
		 *
		 *	    swap(p, xp->x_ptdaddr, (caddr_t)tptopte(p, 0),
		 *	        len, B_WRITE, B_PAGET, swapdev, 0);
		 *
		 *	became swap(block=p, addr=0, rdflg=tptopte(...)) -- a
		 *	kernel pointer as a block number, physical address 0
		 *	as the destination, and a non-null rdflg, which means
		 *	READ.  It did not corrupt because the block number was
		 *	out of range, the device error stopped the transfer,
		 *	and swap() skips the copy when the read failed.  The
		 *	port was saved by its own error handling.
		 *
		 *	Measured before removal: reached with swapdev 1 in
		 *	real userland, not just in the boot self-test.
		 *	HISTORY has the instrumented run.
		 */
		xp->x_rssize -= vmemfree(tptopte(p, 0), (int)xp->x_size);
		if (xp->x_rssize != 0)
			panic("text rssize");
	}
}

/*
 * Detach a process from the in-core text.
 * External interface to xccdec, used when swapping out a process.
 */
xdetach(xp, p)
	register struct text *xp;
	struct proc *p;
{

	if (xp && xp->x_ccount != 0) {
		X_LOCK(xp);
		xccdec(xp, p);
		xunlink(p);
		XUNLOCK(xp);
	}
}

/*
 * Free the swap image of all unused saved-text text segments
 * which are from device dev (used by umount system call).
 * If dev is NODEV, do all devices (used when rebooting).
 */
xumount(dev)
	register dev_t dev;
{
	register struct text *xp;

	for (xp = text; xp < textNTEXT; xp++) 
		if (xp->x_iptr != NULL &&
		    (dev == xp->x_iptr->i_dev || dev == NODEV) &&
		    (xp->x_flag & XLOCK) == 0)
			xuntext(xp);
}

/*
 * remove a shared text segment from the text table, if possible.
 */
xrele(ip)
	register struct inode *ip;
{

	if (ip->i_flag & ITEXT)
		xuntext(ip->i_text);
}

/*
 * remove text image from the text table.
 * the use count must be zero.
 */
xuntext(xp)
	register struct text *xp;
{
	register struct inode *ip;

	X_LOCK(xp);
	if (xp->x_count == 0) {
		ip = xp->x_iptr;
		xp->x_iptr = NULL;
		vsxfree(xp, (long)xp->x_size);
		ip->i_flag &= ~ITEXT;
		ip->i_text = NULL;
		irele(ip);
	}
	XUNLOCK(xp);
}

/*
 * Add a process to those sharing a text segment by
 * getting the page tables and then linking to x_caddr.
 */
xlink(p)
	register struct proc *p;
{
	register struct text *xp = p->p_textp;

	if (xp == 0)
		return;
	vinitpt(p);
	p->p_xlink = xp->x_caddr;
	xp->x_caddr = p;
	xp->x_ccount++;
}

xunlink(p)
	register struct proc *p;
{
	register struct text *xp = p->p_textp;
	register struct proc *q;

	if (xp == 0)
		return;
	if (xp->x_caddr == p) {
		xp->x_caddr = p->p_xlink;
		p->p_xlink = 0;
		return;
	}
	for (q = xp->x_caddr; q->p_xlink; q = q->p_xlink)
		if (q->p_xlink == p) {
			q->p_xlink = p->p_xlink;
			p->p_xlink = 0;
			return;
		}
	panic("lost text");
}

/*
 * Replace p by q in a text incore linked list.
 * Used by vfork(), internally.
 */
xrepl(p, q)
	struct proc *p, *q;
{
	register struct text *xp = q->p_textp;

	if (xp == 0)
		return;
	xunlink(p);
	q->p_xlink = xp->x_caddr;
	xp->x_caddr = q;
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_text.c	7.3 (Berkeley) 3/25/87
 */

#include "param.h"
#include "systm.h"
#include "map.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "inode.h"
#include "buf.h"
#include "seg.h"
#include "vm.h"
#include "cmap.h"
#include "uio.h"
#include "exec.h"

#include "../machine/pte.h"
#include "../machine/cpu.h"

#define X_LOCK(xp) { \
	while ((xp)->x_flag & XLOCK) { \
		(xp)->x_flag |= XWANT; \
		sleep((caddr_t)(xp), PSWP); \
	} \
	(xp)->x_flag |= XLOCK; \
}
#define	XUNLOCK(xp) { \
	if ((xp)->x_flag & XWANT) \
		wakeup((caddr_t)(xp)); \
	(xp)->x_flag &= ~(XLOCK|XWANT); \
}
#define FREE_AT_HEAD(xp) { \
	(xp)->x_forw = xhead; \
	xhead = (xp); \
	(xp)->x_back = &xhead; \
	if (xtail == &xhead) \
		xtail = &(xp)->x_forw; \
	else \
		(xp)->x_forw->x_back = &(xp)->x_forw; \
}
#define FREE_AT_TAIL(xp) { \
	(xp)->x_back = xtail; \
	*xtail = (xp); \
	xtail = &(xp)->x_forw; \
	/* x_forw is NULL */ \
}
#define	ALLOC(xp) { \
	*((xp)->x_back) = (xp)->x_forw; \
	if ((xp)->x_forw) \
		(xp)->x_forw->x_back = (xp)->x_back; \
	else \
		xtail = (xp)->x_back; \
	(xp)->x_forw = NULL; \
	(xp)->x_back = NULL; \
}

/*
 * We place free text table entries on a free list.
 * All text images are treated as "sticky,"
 * and are placed on the free list (as an LRU cache) when unused.
 * They may be reclaimed from the free list until reused.
 * Files marked sticky are locked into the table, and are never freed.
 * For machines with limited swap space, this may result
 * in filling up swap, and thus we allow a limit
 * to be placed on the number of text images to cache.
 * (In that case, really should change the algorithm
 * for freeing a text when the cache is full;
 * should free least-recently-used text rather than current one.)
 */
struct	text *xhead, **xtail;		/* text table free list */
int	xcache;				/* number of "sticky" texts retained */
int	maxtextcache = -1;		/* maximum number of "sticky" texts */
struct	xstats xstats;			/* cache statistics */

/*
 * initialize text table
 */
xinit()
{
	register struct text *xp;

	xtail = &xhead;
	for (xp = text; xp < textNTEXT; xp++)
		FREE_AT_TAIL(xp);
	if (maxtextcache == -1)
		maxtextcache = ntext;
}

/*
 * relinquish use of the shared text segment
 * of a process.
 */
xfree()
{
	register struct text *xp;

	if ((xp = u.u_procp->p_textp) == NULL)
		return;
	xstats.free++;
	X_LOCK(xp);
	if (--xp->x_count == 0 && (xp->x_iptr->i_mode & ISVTX) == 0) {
		if (xcache >= maxtextcache || xp->x_flag & XTRC ||
		    xp->x_iptr->i_nlink == 0) {			/* XXX */
			xp->x_rssize -= vmemfree(tptopte(u.u_procp, 0),
				(int)u.u_tsize);
			if (xp->x_rssize != 0)
				panic("xfree rssize");
			while (xp->x_poip)
				sleep((caddr_t)&xp->x_poip, PSWP+1);
			xp->x_flag &= ~XLOCK;
			xuntext(xp);
			FREE_AT_HEAD(xp);
		} else {
			if (xp->x_flag & XWRIT) {
				xstats.free_cacheswap++;
				xp->x_flag |= XUNUSED;
			}
			xcache++;
			xstats.free_cache++;
			xccdec(xp, u.u_procp);
#if defined(tahoe)	
			xp->x_ckey = 0;
#endif
			FREE_AT_TAIL(xp);
		}
	} else {
#if defined(tahoe)
		if (xp->x_count == 0)
			xp->x_ckey = 0;
#endif
		xccdec(xp, u.u_procp);
		xstats.free_inuse++;
	}
	xunlink(u.u_procp);
	XUNLOCK(xp);
	u.u_procp->p_textp = NULL;
}

/*
 * Attach to a shared text segment.
 * If there is no shared text, just return.
 * If there is, hook up to it:
 * if it is not currently being used, it has to be read
 * in from the inode (ip); the written bit is set to force it
 * to be written out as appropriate.
 * If it is being used, but is not currently in core,
 * a swap has to be done to get it back.
 */
xalloc(ip, ep, pagi)
	struct exec *ep;
	register struct inode *ip;
{
	register struct text *xp;
	register size_t ts;

	if (ep->a_text == 0)
		return;
	xstats.alloc++;
	while ((xp = ip->i_text) != NULL) {
		if (xp->x_flag&XLOCK) {
			/*
			 * Wait for text to be unlocked,
			 * then start over (may have changed state).
			 */
			xwait(xp);
			continue;
		}
		X_LOCK(xp);
		if (xp->x_back) {
			xstats.alloc_cachehit++;
			ALLOC(xp);
			xp->x_flag &= ~XUNUSED;
			xcache--;
		} else
			xstats.alloc_inuse++;
		xp->x_count++;
		u.u_procp->p_textp = xp;
		xlink(u.u_procp);
		XUNLOCK(xp);
#if defined(tahoe)
		ckeyrelease(u.u_procp->p_ckey);
		if (ckey_cnt[xp->x_ckey])
			ckey_cnt[xp->x_ckey]++;
		else		/* dead key */
			xp->x_ckey = getcodekey();
		u.u_procp->p_ckey = xp->x_ckey;
#endif
		return;
	}
	xp = xhead;
	if (xp == NULL) {
		tablefull("text");
		psignal(u.u_procp, SIGKILL);
		return;
	}
	ALLOC(xp);
	if (xp->x_iptr) {
		xstats.alloc_cacheflush++;
		if (xp->x_flag & XUNUSED)
			xstats.alloc_unused++;
		xuntext(xp);
		xcache--;
	}
	xp->x_flag = XLOAD|XLOCK;
	if (pagi)
		xp->x_flag |= XPAGI;
	ts = clrnd(btoc(ep->a_text));
	xp->x_size = ts;
	if (vsxalloc(xp) == NULL) {
		swkill(u.u_procp, "xalloc: no swap space");
		return;
	}
	xp->x_count = 1;
	xp->x_ccount = 0;
	xp->x_rssize = 0;
	xp->x_iptr = ip;
	ip->i_flag |= ITEXT;
	ip->i_text = xp;
	ip->i_count++;
	u.u_procp->p_textp = xp;
	xlink(u.u_procp);
	if (pagi == 0) {
		settprot(RW);
		u.u_procp->p_flag |= SKEEP;
		(void) rdwri(UIO_READ, ip,
			(caddr_t)ctob(tptov(u.u_procp, 0)),
			(int)ep->a_text, (off_t)sizeof (struct exec),
			2, (int *)0);
		u.u_procp->p_flag &= ~SKEEP;
	}
	settprot(RO);
#if defined(tahoe)
	ckeyrelease(u.u_procp->p_ckey);
	xp->x_ckey = getcodekey();
	u.u_procp->p_ckey = xp->x_ckey;
#endif
	xp->x_flag |= XWRIT;
	xp->x_flag &= ~XLOAD;
	XUNLOCK(xp);
}

/*
 * Lock and unlock a text segment from swapping
 */
xlock(xp)
	register struct text *xp;
{

	X_LOCK(xp);
}

/*
 * Wait for xp to be unlocked if it is currently locked.
 */
xwait(xp)
	register struct text *xp;
{

	X_LOCK(xp);
	XUNLOCK(xp);
}

xunlock(xp)
	register struct text *xp;
{

	XUNLOCK(xp);
}

/*
 * Decrement the in-core usage count of a shared text segment,
 * which must be locked.  When the count drops to zero,
 * free the core space.
 */
xccdec(xp, p)
	register struct text *xp;
	register struct proc *p;
{

	if (--xp->x_ccount == 0) {
		if (xp->x_flag & XWRIT) {
			vsswap(p, tptopte(p, 0), CTEXT, 0, (int)xp->x_size,
			    (struct dmap *)0);
			if (xp->x_flag & XPAGI)
				(void) swap(p, xp->x_ptdaddr,
				    (caddr_t)tptopte(p, 0),
				    (int)xp->x_size * sizeof (struct pte),
				    B_WRITE, B_PAGET, swapdev, 0);
			xp->x_flag &= ~XWRIT;
		} else
			xp->x_rssize -= vmemfree(tptopte(p, 0),
			    (int)xp->x_size);
		if (xp->x_rssize != 0)
			panic("text rssize");
	}
}

/*
 * Detach a process from the in-core text.
 * External interface to xccdec, used when swapping out a process.
 */
xdetach(xp, p)
	register struct text *xp;
	struct proc *p;
{

	if (xp && xp->x_ccount != 0) {
		X_LOCK(xp);
		xccdec(xp, p);
		xunlink(p);
		XUNLOCK(xp);
	}
}

/*
 * Free the swap image of all unused saved-text text segments
 * which are from device dev (used by umount system call).
 * If dev is NODEV, do all devices (used when rebooting).
 */
xumount(dev)
	register dev_t dev;
{
	register struct text *xp;

	for (xp = text; xp < textNTEXT; xp++) 
		if (xp->x_iptr != NULL &&
		    (dev == xp->x_iptr->i_dev || dev == NODEV) &&
		    (xp->x_flag & XLOCK) == 0)
			xuntext(xp);
}

/*
 * remove a shared text segment from the text table, if possible.
 */
xrele(ip)
	register struct inode *ip;
{

	if (ip->i_flag & ITEXT)
		xuntext(ip->i_text);
}

/*
 * remove text image from the text table.
 * the use count must be zero.
 */
xuntext(xp)
	register struct text *xp;
{
	register struct inode *ip;

	X_LOCK(xp);
	if (xp->x_count == 0) {
		ip = xp->x_iptr;
		xp->x_iptr = NULL;
		vsxfree(xp, (long)xp->x_size);
		ip->i_flag &= ~ITEXT;
		ip->i_text = NULL;
		irele(ip);
	}
	XUNLOCK(xp);
}

/*
 * Add a process to those sharing a text segment by
 * getting the page tables and then linking to x_caddr.
 */
xlink(p)
	register struct proc *p;
{
	register struct text *xp = p->p_textp;

	if (xp == 0)
		return;
	vinitpt(p);
	p->p_xlink = xp->x_caddr;
	xp->x_caddr = p;
	xp->x_ccount++;
}

xunlink(p)
	register struct proc *p;
{
	register struct text *xp = p->p_textp;
	register struct proc *q;

	if (xp == 0)
		return;
	if (xp->x_caddr == p) {
		xp->x_caddr = p->p_xlink;
		p->p_xlink = 0;
		return;
	}
	for (q = xp->x_caddr; q->p_xlink; q = q->p_xlink)
		if (q->p_xlink == p) {
			q->p_xlink = p->p_xlink;
			p->p_xlink = 0;
			return;
		}
	panic("lost text");
}

/*
 * Replace p by q in a text incore linked list.
 * Used by vfork(), internally.
 */
xrepl(p, q)
	struct proc *p, *q;
{
	register struct text *xp = q->p_textp;

	if (xp == 0)
		return;
	xunlink(p);
	q->p_xlink = xp->x_caddr;
	xp->x_caddr = q;
}

#endif /* i386 */
