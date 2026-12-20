/*
 * drivedefs.h
 *
 * Definitions for Fortran 77 Compiler driver
 * For the i386, running on the i386
 *
 * PORT: this is the VAX file with the paths and the library list changed for
 * this port, and nothing else.  Each difference is marked and says why.  The
 * release's usr.bin/f77/f77.vax/drivedefs.h is the original and is untouched:
 * it builds the ORACLE, which is the answer key for every question about this
 * port's Fortran, so it may never be edited to suit this tree.
 *
 * UCSD Chemistry modification history:
 *
 * $Log:	drivedefs.h,v $
 * Revision 1.4  85/02/12  19:25:05  donn
 * Added 'CATNAME' to define the name of the concatenation command.
 * 
 * Revision 1.3  85/01/14  06:42:01  donn
 * Changed to use c2 as the peephole optimizer.
 * 
 * Revision 1.2  84/04/11  19:02:16  donn
 * Added Dave Wasley's fix to load the Unix library (libU77.a) first.
 * 
 */

/*
 *	HERE is where the driver RUNS and TARGET is what it PRODUCES.  Both are
 *	I386 now: this port compiles on the machine and for the machine, and
 *	the guard was written for the VAX being both.
 */
#if HERE!=I386 || TARGET!=I386 || FAMILY!=PCC
	Wrong Definitions File!
#endif

/*
 *	The pass names.
 *
 *	The front end is installed in /usr/lib, which is where the release puts
 *	it and where it already lives on this port's medium.  The code
 *	generator is /lib/f1 -- and there is NO /lib/c2: PASS2OPT is not
 *	defined here, and f77.c compiles without the -DUCBPASS2 code that would
 *	run a peephole pass after f1 ("Revision 1.3: Changed to use c2 as the
 *	peephole optimizer").  This port's i386 back end does its own local
 *	optimisation inside f1; a separate c2 would be a fourth program to
 *	build, install and keep in step, for a pass nothing has needed.
 */
#define PASS1NAME	"/usr/lib/f77pass1"
#define PASS2NAME	"/lib/f1"

/*
 *	The assembler, the linker, and the command that joins pass 1's two
 *	halves to f1's output.
 *
 *	CATNAME is not decoration.  Pass 1 writes the routine text to one file
 *	and the initialised data to another; f1 writes the code to a third; the
 *	assembler takes ONE input.  The three are concatenated in a fixed order
 *	-- text, then initialised data, then code -- and f77.c does it with this
 *	name.  f77.c has the order and the reason.
 */
#define ASMNAME		"/bin/as"
#define LDNAME		"/bin/ld"
#define	CATNAME		"/bin/cat"
#define FOOTNAME	"/lib/crt0.o"
#define TEMPPREF	"fort"

/*
 *	PROFILING IS REFUSED, not emulated.
 *
 *	f77.c's -p and -pg set profileflag and then link a different crt0
 *	(mcrt0.o, or gcrt0.o for -pg) which calls monstartup().  Neither exists
 *	here: this port builds no profiled libc, no profiled libF77, and no
 *	monstartup -- so a -p link is an undefined symbol at best, and a
 *	crt0 invented for it would produce an unprofiled binary labelled as
 *	profiled.  f77.c therefore refuses -p and -pg with a message, before
 *	either can be set.
 *
 *	The macros must still be defined: the source names proffoot
 *	unconditionally when it builds the link's argv.  They name paths that
 *	do NOT exist on purpose, so that if the refusal is ever removed by
 *	mistake the link fails loudly rather than quietly linking the plain
 *	crt0 and calling it profiling.
 */
#define PROFFOOT	"/lib/mcrt0.o"
#define	GPRFFOOT	"/usr/lib/gcrt0.o"

/*
 *	The libraries a Fortran program links against, in the release's order:
 *	libF77, libI77, libm, libc.
 *
 *	-lU77 IS GONE, and the omission is not an oversight.  libU77 is 53 files
 *	of VAX-flavoured system-call bindings that this port has never compiled;
 *	AFORTPLAN1 keeps it out of liblist until F8, and the release's own
 *	Makefile builds it as a separate archive anyway.  A -lU77 row here would
 *	make EVERY link fail with "cannot open libU77.a", which reads as a
 *	broken driver rather than as a library that was never built.
 *
 *	The other four exist on the medium: libF77.a and libI77.a from F5a (130
 *	and 34 members), libm.a and libc.a already there for cc.
 */
static char *liblist [ ] =
		{ "-lF77", "-lI77", "-lm", "-lc", NULL };

/*
 *	The profiled list, kept because f77.c names it when profileflag is set.
 *	Unreachable -- -p is refused -- and deliberately naming archives that do
 *	not exist, so a mistake there is a loud link failure.
 */
static char *p_liblist [ ] =
		{ "-lF77_p", "-lI77_p", "-lm_p", "-lc_p", NULL };
