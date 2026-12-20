#ifndef main_h
#define main_h
#ifndef lint
#endif not lint
#ifndef lint
#endif not lint

#define isterm(file)	(interactive or isatty(fileno(file)))

#ifdef IRIS
#   include <termio.h>

    typedef struct termio Ttyinfo;
#else
#   include <sgtty.h>
#   include <fcntl.h>

    typedef struct {
	struct sgttyb sg;		/* standard sgttyb structure */
	struct tchars tc;		/* terminal characters */
	struct ltchars ltc;		/* local special characters */
	integer ldisc;			/* line discipline */
	integer local;			/* TIOCLGET */
	integer fcflags;		/* fcntl(2) F_GETFL, F_SETFL */
    } Ttyinfo;
#endif

boolean coredump;		/* true if using a core dump */
boolean runfirst;		/* run program immediately */
boolean interactive;		/* standard input IS a terminal */
boolean lexdebug;		/* trace scanner return values */
boolean tracebpts;		/* trace create/delete breakpoints */
boolean traceexec;		/* trace execution */
boolean tracesyms;		/* print symbols are they are read */
boolean traceblocks;		/* trace blocks while reading symbols */
boolean vaddrs;			/* map addresses through page tables */
boolean quiet;			/* don't print heading */
boolean autostrip;		/* strip C++ prefixes */
File corefile;			/* File id of core dump */
integer versionNumber ;
printheading (/*  */);
init(/*  */);
reinit(/* argv, infile, outfile */);
erecover(/*  */);
#ifdef LEXDEBUG
#else
#endif
savetty(/* f, t */);
restoretty(/* f, t */);
quit(/* r */);
#endif
