/*
 * vm_subr.c -- 4.3BSD's text, and this machine's.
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
 *	@(#)vm_subr.c	7.3 (Berkeley) 4/2/87
 */

/*
 * VM subroutines, after 4.3BSD's sys/vm_subr.c.
 *
 *	THE HEADER HERE USED TO LIE.  It said memory was identity mapped, that
 *	there was one address space, and that a page table did not describe
 *	it.  That was true when the file was written and had not been true for
 *	several stages: there are per-process page tables, demand paging,
 *	copy-on-write and a swapper.  Everything that gives a process an
 *	address space now lives in vm_proc.c, where upstream keeps it.
 *
 *	What is left here is what upstream's vm_subr.c actually contains --
 *	the u-area accessor -- plus vsexpand(), which upstream keeps in
 *	vm_drum.c beside swpexpand() and which will move there when the drum's
 *	account is settled.
 *
 *	Upstream's other three, vmaccess(), ptetov() and vinifod(), work on VAX
 *	pages: they read a page's protection field, turn a pte index into a
 *	virtual address, and fill a pte from an inode.  None of that has an
 *	i386 meaning -- the pte layout is different, and a file page is filled
 *	by exec reading it, not by a pte constructor -- so they are absent
 *	rather than present and useless.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include "vm.h"
#include <machine/pte.h>

/*
 * uaccess -- make another process's u area readable.
 *
 *	Upstream builds a kernel map over process p's u-area pages and
 *	validates it with vmaccess(), so that the caller can read another
 *	process's u area as an ordinary structure.  Here a u area is a static
 *	array indexed by process slot, so another process's u area is already
 *	readable; there is no map to build and no window to open.
 *
 *	WHAT IS DELIBERATELY NOT DONE is copying it.  The one caller is the
 *	vfork return path, which reads the result through vpassvm() -- and
 *	that is a no-op here because the child never borrowed the parent's
 *	address space (see vm_proc.c).  Copying a kilobyte of u area into a
 *	buffer nothing reads, from a slot whose process may have exec'd or
 *	exited, would cost time and prove nothing.
 */
uaccess(p, map, utl)
	struct proc *p;
	struct pte *map;
	struct user *utl;
{

	(void)p;
	(void)map;
	(void)utl;
}

/*
 * vsexpand -- grow or shrink a swap allocation map.
 *
 *	Upstream resizes the map that records which swap segments a process
 *	owns.  This port does not have one: a page's swap slot is stored in
 *	the page-table entry that names the page (see pmap_swapoutslot), so
 *	there is no separate map to grow and freeing the entries frees the
 *	slots.  Returning 0 -- "could not", in upstream's convention for this
 *	call -- is the truth, and both callers treat it as advisory.
 */
int
vsexpand(size, map, grow)
	size_t size;
	struct map *map;
	int grow;
{

	(void)size;
	(void)map;
	(void)grow;
	return (0);
}

#else /* vax, tahoe -- 4.3BSD's file, verbatim */

/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_subr.c	7.3 (Berkeley) 4/2/87
 */

#include "../machine/pte.h"
#include "../machine/mtpr.h"

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "vm.h"
#include "proc.h"
#include "cmap.h"
#include "inode.h"
#include "buf.h"
#include "text.h"
#include "fs.h"

/*
 * Make uarea of process p addressible at kernel virtual
 * address uarea through sysmap locations starting at map.
 */
uaccess(p, map, uarea)
	register struct proc *p;
	struct pte *map;
	register struct user *uarea;
{
	register int i;
	register struct pte *mp = map;

	for (i = 0; i < UPAGES; i++) {
		*(int *)mp = 0;
		mp->pg_pfnum = p->p_addr[i].pg_pfnum;
		mp++;
	}
	vmaccess(map, (caddr_t)uarea, UPAGES);
}

/*
 * Validate the kernel map for size ptes which
 * start at ppte in the sysmap, and which map
 * kernel virtual addresses starting with vaddr.
 */
vmaccess(ppte0, vaddr, size0)
	struct pte *ppte0;
	register caddr_t vaddr;
	int size0;
{
	register struct pte *ppte = ppte0;
	register int size = size0;

	while (size != 0) {
		mapin(ppte, (u_int)vaddr, ppte->pg_pfnum, (int)(PG_V|PG_KW));
#if defined(tahoe)
		mtpr(P1DC, vaddr);
#endif
		ppte++;
		vaddr += NBPG;
		--size;
	}
}

/* 
 * Convert a pte pointer to
 * a virtual page number.
 */
ptetov(p, pte)
	register struct proc *p;
	struct pte *pte;
{
	register int j;

	j = pte - p->p_p0br;
	if (j < p->p_tsize + p->p_dsize)
		return (j);
	return ((BTOPUSRSTACK + UPAGES) - p->p_szpt * NPTEPG + j);
}

/*
 * Initialize the page tables for paging from an inode,
 * by scouring up the indirect blocks in order.
 * Corresponding area of memory should have been vmemfree()d
 * first or just created.
 */
vinifod(pte, fileno, ip, bfirst, count)
	register struct fpte *pte;
	int fileno;
	register struct inode *ip;
	daddr_t bfirst;
	size_t count;
{
	int blast = bfirst + howmany(count, CLSIZE);
	register int i, j;
	int bn;
	register struct fs *fs = ip->i_fs;
	int nclpbsize = fs->fs_bsize / CLBYTES;

	while (bfirst < blast) {
		i = bfirst % nclpbsize;
		bn = fsbtodb(fs, bmap(ip, bfirst / nclpbsize, B_READ, 0));
		for ( ; i < nclpbsize; i++) {
			pte->pg_fod = 1;
			pte->pg_fileno = fileno;
			if (u.u_error || bn < 0) {
				pte->pg_blkno = 0;
				pte->pg_fileno = PG_FZERO;
				cnt.v_nzfod += CLSIZE;
			} else {
				pte->pg_blkno = bn + btodb(i * CLBYTES);
				cnt.v_nexfod += CLSIZE;
			}
			for (j = 1; j < CLSIZE; j++)
				pte[j] = pte[0];
			pte += CLSIZE;
			bfirst++;
			if (bfirst == blast)
				break;
		}
	}
}

#endif /* i386 */
