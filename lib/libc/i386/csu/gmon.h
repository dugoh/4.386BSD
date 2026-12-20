/*
 * gmon.h -- the profile file format, for this machine.
 *
 *	The release carries this file per machine -- lib/libc/vax/csu/gmon.h
 *	and lib/libc/tahoe/csu/gmon.h -- and the two differ ONLY IN A
 *	COMMENT: the paragraph explaining how HASHFRACTION is derived names
 *	the machine whose call sequence it is talking about.  The structs,
 *	the HISTCOUNTER type and the constants are identical.
 *
 *	So this is a copy of the VAX file with the derivation redone for
 *	i386.  Nothing else changed, and nothing else needed to.
 *
 *	WHY IT IS NEEDED AT ALL: ucb/gprof's Makefile has
 *
 *		gcrt0.h: FRC
 *			cp ../../lib/libc/${MACHINE}/csu/gmon.h gcrt0.h
 *
 *	and gprof.o, arcs.o, lookup.o, dfn.o and vax.o all include gcrt0.h.
 *	Without the file, `make' in ucb/gprof printed
 *
 *		cp: ../../lib/libc/i386/csu/gmon.h: No such file or directory
 *		./gprof.h: 25: Can't find include file gcrt0.h
 *
 *	twelve times, and gprof -- the profiler -- was not built.
 *
 *	THE HISTOGRAM CONTRACT.  The kernel's profil(2) fills an array of
 *	HISTCOUNTER (unsigned short) covering [lpc, hpc), and monstartup()
 *	hands it `lowpc' and `textsiz/2'.  Nothing here is a pointer-sized
 *	question, which is why one file serves every 32-bit machine: the
 *	fields are char * and unsigned long, both four bytes.
 */

struct phdr {
    char	*lpc;
    char	*hpc;
    int		ncnt;
};

    /*
     *	histogram counters are unsigned shorts (according to the kernel).
     */
#define	HISTCOUNTER	unsigned short

    /*
     *	fraction of text space to allocate for histogram counters
     *	here, 1/2
     */
#define	HISTFRACTION	2

    /*
     *	Fraction of text space to allocate for from hash buckets.
     *	The value of HASHFRACTION is based on the minimum number of bytes
     *	of separation between two subroutine call points in the object code.
     *	Given MIN_SUBR_SEPARATION bytes of separation the value of
     *	HASHFRACTION is calculated as:
     *
     *		HASHFRACTION = MIN_SUBR_SEPARATION / (2 * sizeof(short) - 1);
     *
     *	For the i386, the shortest two call sequence is:
     *
     *		call	sb
     *		call	sb
     *
     *	which is separated by two bytes of opcode plus a rel32 per call,
     *	so the nearest two call points are four bytes apart at the least:
     *
     *		HASHFRACTION = 4 / (2 * 2 - 1) = 1
     *
     *	Note that the division above rounds down, thus if MIN_SUBR_FRACTION
     *	is less than three, this may result in an effective separation of
     *	1 and no hash table.
     */

#define	HASHFRACTION	1

    /*
     *	percent of text space to allocate for tostructs with a minimum.
     *	This is a heuristic; we will fail with a warning when this happens
     *	(and more importantly, what the effect is).
     */
#define ARCDENSITY	2
#define MINARCS		50

struct tostruct {
    char		*selfpc;
    long		count;
    unsigned short	link;
};

    /*
     *	a raw arc, with pointers to the calling site and
     *	the called site and a count.
     */
struct rawarc {
    unsigned long	raw_frompc;
    unsigned long	raw_selfpc;
    long		raw_count;
};

    /*
     *	general rounding functions.
     */
#define ROUNDDOWN(x,y)	(((x)/(y))*(y))
#define ROUNDUP(x,y)	((((x)+(y)-1)/(y))*(y))
