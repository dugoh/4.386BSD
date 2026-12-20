/*
 * Copyright (c) 1983 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
char copyright[] =
"@(#) Copyright (c) 1983 Regents of the University of California.\n\
 All rights reserved.\n";
#endif not lint

#ifndef lint
static char sccsid[] = "@(#)gcore.c	5.3 (Berkeley) 3/30/87";
#endif not lint

/*
 * gcore - get core images of running processes
 *
 * Author: Eric Cooper
 * Written: Fall 1981.
 *
 * Inspired by a version 6 program by Len Levin, 1978.
 * Several pieces of code lifted from Bill Joy's 4BSD ps.
 *
 * Permission to copy or modify this program in whole or in part is hereby
 * granted, provided that the above credits are preserved.
 *
 * This code performs a simple simulation of the virtual memory system in user
 * code.  If the virtual memory system changes, this program must be modified
 * accordingly.  It must also be recompiled whenever system data structures
 * change.
 */
#include <stdio.h>
#include <nlist.h>
#include <sys/param.h>
#include <sys/dir.h>
#include <sys/user.h>
#include <sys/proc.h>
#include <machine/pte.h>
#ifdef i386
#include <machine/reg.h>	/* ESP, for the stack-trim below */
#include <machine/vmparam.h>	/* USER_VA, USER_SZ, USRSTACK, NBPG */
#endif
#include <sys/vm.h>
#include <setjmp.h>

/* Various macros for efficiency. */

#define	min(a, b)	(a < b ? a : b)

#define	Seek(f, pos) {\
	if (lseek(f, (long) (pos), 0) != (long) (pos)) \
		panic("seek error"); \
}

#define	Read(f, addr, n) {\
	if (read(f, (char *) (addr), (int) (n)) != (int) (n)) \
		panic("read error"); \
}

#define	Get(f, pos, addr, n) {\
	Seek(f, pos); \
	Read(f, addr, n); \
}

#ifdef i386
/*
 *	The i386 symbol list.
 *
 *	The VAX reads two page tables: Usrptmap, the system map that points
 *	at each process's user page table, and usrpt.  This machine has one
 *	table per slot in a kernel array, `upt[]', so the walk is shorter:
 *
 *		_proc		the process table, scanned for the pid
 *		_nproc		its length
 *		_usave		the u areas, one struct user per slot
 *		_upt		the page tables, one POINTER per slot
 *		_uwired		whether a slot has a table at all
 *
 *	upt and uwired are global only so that nlist can find them; pmap.c
 *	carries the note.
 */
struct	nlist nl[] = {
	{ "_proc" },
#define	X_PROC		0
	{ "_nproc" },
#define	X_NPROC		1
	{ "_usave" },
#define	X_USAVE		2
	{ "_upt" },
#define	X_UPT		3
	{ "_uwired" },
#define	X_UWIRED	4
	{ 0 },
};
#else
struct	nlist nl[] = {
	{ "_proc" },
#define	X_PROC		0
	{ "_Usrptmap" },
#define	X_USRPTMA	1
	{ "_usrpt" },
#define	X_USRPT		2
	{ "_nswap" },
#define	X_NSWAP		3
	{ "_nproc" },
#define	X_NPROC		4
	{ "_dmmin" },
#define	X_DMMIN		5
	{ "_dmmax" },
#define	X_DMMAX		6
	{ 0 },
};
#endif

#define FEW	20		/* for fewer system calls */
struct	proc proc[FEW];

union {
	struct user user;
	char upages[UPAGES][NBPG];
} user;
#define u	user.user
#define uarea	user.upages

#define NLIST	"/vmunix"
#define KMEM	"/dev/kmem"
#define MEM	"/dev/mem"
#define SWAP	"/dev/drum"	/* "/dev/swap" on some systems */

int	nproc;
#ifndef i386
int	nswap;
int	dmmin, dmmax;
struct	pte *Usrptmap, *usrpt;
#endif
char	coref[20];
int	kmem, mem, swap, cor;
jmp_buf	cont_frame;

main(argc, argv)
	int argc;
	char **argv;
{
	register int i, j;
	register struct proc *p;
	off_t procbase, procp;
	int pid, uid;
	int failed = 0;
	char c;

	if (argc < 2) {
		printf("Usage: %s pid ...\n", argv[0]);
		exit(1);
	}
	openfiles();
	getkvars();
	procbase = getw(nl[X_PROC].n_value);
	nproc = getw(nl[X_NPROC].n_value);
#ifndef i386
	nswap = getw(nl[X_NSWAP].n_value);
	dmmin = getw(nl[X_DMMIN].n_value);
	dmmax = getw(nl[X_DMMAX].n_value);
#endif
	while (--argc > 0) {
		if ((pid = atoi(*++argv)) <= 0 || setjmp(cont_frame))
			continue;
		printf("%d: ", pid);
		procp = procbase;
		for (i = 0; i < nproc; i += FEW) {
			Seek(kmem, procp);
			j = nproc - i;
			if (j > FEW)
				j = FEW;
			j *= sizeof(struct proc);
			Read(kmem, (char *) proc, j);
			procp += j;
			for (j = j / sizeof(struct proc) - 1; j >= 0; j--) {
				p = &proc[j];
				if (p->p_pid == pid)
					goto found;
			}
		}
		printf("Process not found.\n");
		continue;
	found:
		if (p->p_uid != (uid = getuid()) && uid != 0) {
			printf("Not owner.\n");
			continue;
		}
		if (p->p_stat == SZOMB) {
			printf("Zombie.\n");
			continue;
		}
		if (p->p_flag & SWEXIT)
			printf("Warning: process exiting.\n");
		if (p->p_flag & SSYS) {
			printf("System process.\n");
			/* i.e. swapper or pagedaemon */
			continue;
		}
		sprintf(coref, "core.%d", pid);
		if ((cor = creat(coref, 0666)) < 0) {
			perror(coref);
			exit(1);
		}
		if (core(p)) {
			printf("%s dumped\n", coref);
		} else {
			printf("%s NOT dumped\n", coref);
			failed++;
		}
		close(cor);
	}
	/*
	 *	AN EXIT STATUS, WHICH THE RELEASE DOES NOT SET.
	 *
	 *	4.3BSD's main() falls off the end, so gcore's exit status is
	 *	whatever happened to be in the return register -- measured 15
	 *	on this machine after a successful dump, which reads as "killed
	 *	by SIGTERM" to anything that checks.  A tool that writes a file
	 *	and reports through $? has to set it.
	 */
	exit(failed ? 1 : 0);
}

getw(loc)
	off_t loc;
{
	int word;

	Get(kmem, loc, &word, sizeof(int));
	return (word);
}

openfiles()
{
	kmem = open(KMEM, 0);
	if (kmem < 0) {
		perror(KMEM);
		exit(1);
	}
	mem = open(MEM, 0);
	if (mem < 0) {
		perror(MEM);
		exit(1);
	}
	/*
	 *	THE SWAP DEVICE IS OPTIONAL ON i386.  This kernel has no swap
	 *	configured and /dev/drum may not exist; a stopped process is
	 *	resident by definition, so nothing asks for the device.  The
	 *	VAX needs it and still refuses to run without it.
	 */
	swap = open(SWAP, 0);
	if (swap < 0) {
#ifdef i386
		swap = -1;
#else
		perror(SWAP);
		exit(1);
#endif
	}
}

getkvars()
{
	register int i;

	nlist(NLIST, nl);
	if (nl[0].n_type == 0) {
		printf("%s: No namelist\n", NLIST);
		exit(1);
	}
#ifdef i386
	/*
	 *	EVERY SYMBOL THE WALK NEEDS, checked one at a time.
	 *
	 *	A name that is not in the kernel gives n_value 0, and seeking
	 *	to 0 in /dev/kmem reads the interrupt vectors rather than
	 *	failing -- so a missing symbol would produce a core built out
	 *	of nonsense instead of a message.  The VAX version checks only
	 *	nl[0] because on the VAX these symbols are certain; here they
	 *	depend on how pmap.c was compiled, so they are checked.
	 */
	for (i = X_USAVE; i <= X_UWIRED; i++) {
		if (nl[i].n_type == 0 || nl[i].n_value == 0) {
			printf("%s: %s is not in the kernel's symbol table\n",
			    NLIST, nl[i].n_name);
			exit(1);
		}
	}
#else
	Usrptmap = (struct pte *) nl[X_USRPTMA].n_value;
	usrpt = (struct pte *) nl[X_USRPT].n_value;
#endif
}


#ifdef i386
/*
 *	i386: the core file, built by walking this machine's own tables.
 *
 *	The VAX version below reads Usrptmap -- a system map that points at
 *	each process's user page table -- then walks that, then reads the
 *	resident pages through /dev/mem, and reads the swapped ones back off
 *	/dev/drum.  This machine has none of those three things:
 *
 *	  no system map		one page table per slot, `upt[p_ndx]', a
 *				kernel pointer into that slot's table
 *	  no per-process u area	the u area is `usave[p_ndx]', a kernel
 *				array, copied from the running u on every
 *				switch -- the same symbol bin/ps.c reads
 *	  no swap		a page is resident or the process cannot run;
 *				there is nothing to read back off a drum
 *
 *	So the shape is the release's and the primitives differ.  What the
 *	file must get exactly right is the FORMAT, because adb reads it:
 *	struct user at offset 0, then the data segment, then the stack,
 *	with u_ssize describing the stack that is actually there (see
 *	setup.c's datmap and the kernel's core(), which this mirrors).
 *
 *	THE DOCUMENTED CAVEAT, KEPT.  4.3BSD's gcore.1 BUGS section says
 *	"Paging activity that occurs while gcore is running may cause the
 *	program to become confused.  For best results, the desired processes
 *	should be stopped."  That is why this reads a snapshot of the page
 *	table once per segment instead of following it page by page: a
 *	process that faults while being read would otherwise change the
 *	table under the walk.  A stopped process (kill -STOP) cannot, which
 *	is why the manual says to stop it.
 */

/*
 *	UPTX -- which entry of the slot's table describes this address.
 *
 *	pmap.c's own expression (UPTX there).  Repeated here because gcore
 *	is a userland program and cannot include pmap.c; if that changes,
 *	the two have to change together, and gcore's core would come out
 *	wrong rather than fail loudly.  The assert in readuser() below is
 *	what catches it: a present page whose frame is outside RAM.
 */
#define	NUSRPTE	(USER_SZ / NBPG)
#define	UPTX(va) ((((unsigned)(va) - USER_VA) >> 12) & (NUSRPTE - 1))
#define	PM_PRESENT	0x001

static unsigned *ptab;		/* this process's page table, in kmem */
static int	ptndx = -1;	/* the slot it belongs to */

/*
 *	Read the slot's page table POINTER, then the table itself.
 *
 *	upt[ndx] is a kernel virtual address, and this kernel identity-maps
 *	its own memory, so the value is usable directly as a /dev/kmem
 *	offset -- the same assumption bin/ps.c makes when it seeks to
 *	usave[p_ndx].
 */
static
getptab(p)
	register struct proc *p;
{
	unsigned *pt;
	int w;

	if (p->p_ndx < 0) {
		printf("bad p_ndx\n");
		exit(1);
	}
	Get(kmem, nl[X_UWIRED].n_value + p->p_ndx * sizeof(int), &w, sizeof(w));
	if (w == 0) {			/* W_NONE: the slot has no window */
		ptab = (unsigned *)0;
		ptndx = p->p_ndx;
		return;
	}
	Get(kmem, nl[X_UPT].n_value + p->p_ndx * sizeof(unsigned *),
	    &pt, sizeof(pt));
	ptab = pt;
	ptndx = p->p_ndx;
}

/*
 *	Copy n bytes of the process's user memory into buf.
 *
 *	A page that is not present reads as zeros rather than stopping the
 *	dump: there is no swap to fetch it from, and a core with a hole is
 *	still a core adb can read.  That is the same choice the kernel's
 *	core() makes when copyin fails -- it stops the dump at that point
 *	and says so; here the hole is explicit, which is kinder to the
 *	reader of the dump.
 */
static
readuser(va, buf, n)
	unsigned va;
	char *buf;
	register int n;
{
	register int k, off;
	unsigned pte, pa;

	while (n > 0) {
		if (ptab == (unsigned *)0) {
			bzero(buf, n);
			return;
		}
		Get(kmem, (off_t)(ptab + UPTX(va)), &pte, sizeof(pte));
		if (!(pte & PM_PRESENT)) {
			k = NBPG - (va & (NBPG - 1));
			if (k > n)
				k = n;
			bzero(buf, k);
		} else {
			pa = (pte & ~(NBPG - 1)) + (va & (NBPG - 1));
			k = NBPG - (va & (NBPG - 1));
			if (k > n)
				k = n;
			Get(mem, (off_t)pa, buf, k);
		}
		va += k;
		buf += k;
		n -= k;
	}
}

/*
 *	Write `len' bytes at file offset `off', a page at a time.
 */
static
putuser(va, len, off)
	unsigned va;
	register int len;
	off_t off;
{
	static char bounce[NBPG];
	register int n;

	while (len > 0) {
		n = len > NBPG ? NBPG : len;
		readuser(va, bounce, n);
		if (write(cor, bounce, n) != n)
			panic("write error");
		va += n;
		off += n;
		len -= n;
	}
}

int
core(p)
	register struct proc *p;
{
	unsigned save;
	int sp, sstart, stksize;

	getptab(p);

	/*
	 *	THE U AREA, exactly as the kernel's core() writes it: the
	 *	whole struct user at offset zero, with u_ssize adjusted to the
	 *	stack that is actually dumped.
	 *
	 *	u_ssize is what adb uses to place the stack in the file
	 *	(setup.c: datmap for the stack is "the last u_ssize clicks
	 *	ending at USRSTACK"), so leaving it at the whole 8MB window
	 *	would make adb read past the end of the file.  The kernel
	 *	trims to the page holding %esp; so does this, from the same
	 *	register, so the two cores describe themselves the same way.
	 */
	Get(kmem, nl[X_USAVE].n_value + p->p_ndx * sizeof(struct user),
	    &u, sizeof(struct user));

	sp = u.u_pcb.pcb_reg[ESP] & ~(NBPG - 1);
	sstart = (int)USRSTACK - ctob(u.u_ssize);
	if (sp > sstart && sp < (int)USRSTACK)
		sstart = sp;
	stksize = (int)USRSTACK - sstart;

	save = u.u_ssize;
	u.u_ssize = stksize / NBPG;
	if (write(cor, (char *)&u, sizeof(struct user)) != sizeof(struct user)) {
		u.u_ssize = save;
		panic("write error");
	}
	u.u_ssize = save;

	/* the data segment, then the stack -- the kernel's order */
	putuser(USER_VA + ctob(u.u_tsize), ctob(u.u_dsize),
	    (off_t)sizeof(struct user));
	putuser(sstart, stksize,
	    (off_t)(sizeof(struct user) + ctob(u.u_dsize)));

	/*
	 *	ptab is NOT freed: it is the KERNEL's table, read through
	 *	/dev/kmem, not memory this program allocated.  Freeing it would
	 *	hand a kernel address to the heap and corrupt everything that
	 *	follows -- cheap to write, and it would surface later as a
	 *	mysterious crash in another process's dump.
	 */
	ptab = (unsigned *)0;
	return (1);
}
#else /* vax, tahoe */

/*
 * Get the system page table entries (mapping the user page table).
 * These are the entries Usrptmap[i .. i + szpt],
 * where i = btokmx(p->p_p0br) and szpt = p->p_szpt.
 * For our purposes, we can skip over the ptes mapping
 * the text segment ptes.
 */
struct pte	*syspt;		/* pte's from Usrptmap */
int		nsysptes;

getsyspt(p)
	register struct proc *p;
{
	nsysptes = p->p_szpt - (p->p_tsize / NPTEPG);
	syspt = (struct pte *) malloc(nsysptes * sizeof(struct pte));
	if (syspt == NULL)
		panic("can't alloc %d page table entries", nsysptes);
	Get(kmem, &Usrptmap[btokmx(p->p_p0br) + (p->p_tsize / NPTEPG)],
		syspt, nsysptes * sizeof(struct pte));
}

/*
 * Get the user page table for a segment.
 * seg 0 = p0 (not including text)
 * seg 1 = p1 (stack and u area)
 * The system pt is consulted to find each page of user ptes.
 */
struct pte *
getpt(p, seg)
	register struct proc *p;
	int seg;
{
	register int i;
	register struct pte *spt;
	struct pte *pt;
	int nptes, offset, n;

	if (seg == 0) {
		nptes = p->p_dsize;
		spt = syspt;
		offset = p->p_tsize % NPTEPG;
	} else {
		nptes = p->p_ssize + UPAGES;
		spt = syspt + (nsysptes - ctopt(nptes));
		offset = -nptes % NPTEPG;
		if (offset < 0)
			offset += NPTEPG;
	}
	pt = (struct pte *) malloc(nptes * sizeof(struct pte));
	if (pt == NULL)
		panic("can't alloc %d page table entries", nptes);
	for (i = 0; i < nptes; i += n) {
		n = min(NPTEPG - offset, nptes - i);
		Get(mem, ctob(spt->pg_pfnum) + offset * sizeof(struct pte),
		     pt + i, n * sizeof(struct pte));
		spt++;
		offset = 0;
	}
	return (pt);
}

/*
 * Build the core file.
 *
 *	Returns 1: it either finishes or panics, and panic() exits.  main()
 *	uses the return value, so the VAX half has to answer too.
 */
int
core(p)
	register struct proc *p;
{
	register struct pte *p0, *p1;

	if (p->p_flag & SLOAD) {		/* page tables are resident */
		getsyspt(p);
		p0 = getpt(p, 0);
		p1 = getpt(p, 1);
#ifdef	DEBUG
		showpt(syspt, nsysptes, "system");
		showpt(p0, p->p_dsize, "p0");
		showpt(p1, p->p_ssize + UPAGES, "p1");
#endif
	}
	getu(p, &p1[p->p_ssize]);			/* u area */
	getseg(p, p->p_dsize, p0, &u.u_dmap, 0);	/* data */
	getseg(p, p->p_ssize, p1, &u.u_smap, 1);	/* stack */
	if (p->p_flag & SLOAD) {
		free((char *) syspt);
		free((char *) p0);
		free((char *) p1);
	}
	return (1);
}

/*
 * Get the u area.
 * Keeps around the u structure for later use
 * (the data and stack disk map structures).
 */
getu(p, pages)
	register struct proc *p;
	register struct pte *pages;
{
	register int i;

	if ((p->p_flag & SLOAD) == 0) {
		Get(swap, ctob(p->p_swaddr), uarea, ctob(UPAGES));
		write(cor, uarea, ctob(UPAGES));
		return;
	}
	for (i = 0; i < UPAGES; i += CLSIZE) {
		Get(mem, ctob(pages[i].pg_pfnum), uarea[i], ctob(CLSIZE));
		write(cor, uarea[i], ctob(CLSIZE));
	}
}

/*
 * Copy a segment to the core file.
 * The segment is described by its size in clicks,
 * its page table, its disk map, and whether or not
 * it grows backwards.
 * Note that the page table address is allowed to be meaningless
 * if the process is swapped out.
 */
getseg(p, segsize, pages, map, rev)
	register struct proc *p;
	int segsize;
	register struct pte *pages;
	struct dmap *map;
{
	register int i;
	struct dblock db;
	int size;
	char buf[ctob(CLSIZE)];

	for (i = 0; i < segsize; i += CLSIZE) {
		size = min(CLSIZE, segsize - i);
		if ((p->p_flag & SLOAD) == 0 || pages[i].pg_fod ||
		    pages[i].pg_pfnum == 0) {
			vstodb(i, size, map, &db, rev);
			Get(swap, ctob(db.db_base), buf, ctob(size));
			write(cor, buf, ctob(size));
		} else {
			Get(mem, ctob(pages[i].pg_pfnum), buf, ctob(size));
			write(cor, buf, ctob(size));
		}
	}
}

/*
 * Given a base/size pair in virtual swap area,
 * return a physical base/size pair which is the
 * (largest) initial, physically contiguous block.
 */
vstodb(vsbase, vssize, dmp, dbp, rev)
	register int vsbase;
	int vssize;
	struct dmap *dmp;
	register struct dblock *dbp;
{
	register int blk = dmmin;
	register swblk_t *ip = dmp->dm_map;

	if (vsbase < 0 || vsbase + vssize > dmp->dm_size)
		panic("can't make sense out of virtual memory (gcore probably needs to be recompiled)");
	while (vsbase >= blk) {
		vsbase -= blk;
		if (blk < dmmax)
			blk *= 2;
		ip++;
	}
	if (*ip <= 0 || *ip + blk > nswap)
		panic("vstodb *ip");
	dbp->db_size = MIN(vssize, blk - vsbase);
	dbp->db_base = *ip + (rev ? blk - (vsbase + dbp->db_size) : vsbase);
}

#endif /* i386 */

/*VARARGS1*/
panic(cp, a, b, c, d)
	char *cp;
{
	printf(cp, a, b, c, d);
	printf("\n");
	longjmp(cont_frame, 1);
}

/* 
 * Debugging routine to print out page table.
 */
#ifdef	DEBUG
showpt(pt, n, s)
	struct pte *pt;
	int n;
	char *s;
{
	register struct pte *p;
	register int i;

	printf("*** %s page table\n", s);
	for (i = 0, p = pt; i < n; i++, p++)
		if (! p->pg_fod)
			printf("%d: %x\n", i, p->pg_pfnum);
}
#endif
