/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)systm.h	7.6 (Berkeley) 5/26/88
 */

/*
 * Random set of variables
 * used by more than one
 * routine.
 */
extern	char version[];		/* system version */

/*
 * Nblkdev is the number of entries (rows) in the block switch.
 * Used in bounds checking on major device numbers.
 */
int	nblkdev;

/*
 * Number of character switch entries.
 */
int	nchrdev;

int	nswdev;			/* number of swap devices */
int	mpid;			/* generic for unique process id's */
char	runin;			/* scheduling flag */
char	runout;			/* scheduling flag */
int	runrun;			/* scheduling flag */
char	kmapwnt;		/* kernel map want flag */
char	curpri;			/* more scheduling */

int	maxmem;			/* actual max memory per process */
int	physmem;		/* physical memory on this CPU */

int	nswap;			/* size of swap space */
int	updlock;		/* lock for sync */
daddr_t	rablock;		/* block to be read ahead */
int	rasize;			/* size of block in rablock */
extern	int intstack[];		/* stack for interrupts */
dev_t	rootdev;		/* device of the root */
dev_t	dumpdev;		/* device to take dumps on */
long	dumplo;			/* offset into dumpdev */
int	dumpsize;		/* pages actually written, for the report */
dev_t	swapdev;		/* swapping device */
dev_t	argdev;			/* device for argument lists */

#if defined(vax) || defined(tahoe)
extern	int icode[];		/* user init code */
extern	int szicode;		/* its size */
#endif

daddr_t	bmap();
int	memall();
int	vmemall();
int	dumpsys();		/* machdep.c: memory to the dump device */
int	doadump();		/* machdep.c: panic()'s way in, as on the VAX */
int	dumppages();		/* machdep.c: the pages the area holds */
swblk_t	vtod();

/*
 * Structure of the system-entry table
 */
extern struct sysent
{
	int	sy_narg;		/* total number of arguments */
	int	(*sy_call)();		/* handler */
} sysent[];

int	noproc;			/* no one is running just now */
int	cold;			/* cold start: no scheduler yet, do not sleep */
int	proc0_running();	/* kern_synch.c: is process 0 the current one? */
char	*panicstr;
int	wantin;
int	boothowto;		/* reboot flags, from console subsystem */
#ifdef	KADB
char	*bootesym;		/* end of symbol info from boot */
#endif
int	selwait;

extern	char vmmap[];		/* poor name! */

/* casts to keep lint happy */
#define	insque(q,p)	_insque((caddr_t)q,(caddr_t)p)
#define	remque(q)	_remque((caddr_t)q)

/*
 * The boot self-test is an i386 artefact, so its symbols are i386 symbols.
 *
 *	`check' is a macro here, and 4.3BSD's own sys/vm_swap.c uses `check' as
 *	a LABEL -- `goto check;' ... `check:'.  With the macro visible a VAX
 *	compile of that file dies with "check: argument mismatch" and three
 *	syntax errors, which is how this was found.  The harness lives in
 *	i386/machdep.c and is compiled only into this machine's kernel, so it
 *	has no business defining names in a header every machine reads.
 */
#if defined(i386)

/*
 * DT -- a diagnostic DETAIL line that belongs to the boot self-test.
 *
 *	A check's evidence is the check itself; the lines that accompany it
 *	("        frames: sys 2, data 2") are for whoever is reading a
 *	failure.  With the self-test compiled out they are noise on a
 *	console that should look like 4.3BSD's: the memory, the devices, and
 *	the shell.
 *
 *	kx_dt() is a no-op with the same shape as printf().  The name is
 *	prefixed because `dt' is a local variable in machdep.c's clock test,
 *	and a macro called dt replaced its declaration with "illegal
 *	function".  Extra arguments are
 *	already passed to printf() beyond its two declared parameters --
 *	subr_prf.c's printf(fmt, x1) has always been called that way -- so a
 *	callee that ignores them is the same contract this kernel already
 *	relies on, not a new liberty.
 */
#if defined(SELFTEST) && !defined(NOSELFTEST)
#define	DT	printf
#else
#define	DT	kx_dt
#endif

/*
 * CHECK -- a boot check, and where its NAME goes when there is no self-test.
 *
 *	Making check() a no-op function was not enough.  The check's name is a
 *	string literal argument, and a call whose arguments are still evaluated
 *	keeps its literals in .data: 709 call sites, 23396 bytes, all of them
 *	present in the silenced kernel.  The kernel was 4KB smaller and 23KB of
 *	it was still the names.
 *
 *	As a macro that discards its first argument, the literal never reaches
 *	the compiler at all, so it is not emitted.  The second argument is still
 *	EVALUATED and cast to void -- `check("...", pmap_evict(ndx) == 1)' must
 *	still evict, or the boot's own progress changes.
 *
 *	With the option on, check() is the real function and the macro is not
 *	defined, so the two cannot disagree.
 */
#if !defined(SELFTEST) || defined(NOSELFTEST)
#define	check(name, ok)	((void)(ok))
#endif

#endif /* i386 -- the boot self-test harness */
