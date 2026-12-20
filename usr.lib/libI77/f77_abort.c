/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)f77_abort.c	5.2	7/12/85
 *
 *	all f77 aborts eventually call f77_abort.
 *	f77_abort cleans up open files and terminates with a dump if needed,
 *	with a message otherwise.	
 *
 */

#include <signal.h>
#include "fio.h"

char *getenv();
extern int errno;
int _lg_flag;	/* _lg_flag is non-zero if -lg was specified to ld */

#ifdef i386
/*
 *	i386 HAS NO ARGUMENT-COUNT WORD.
 *
 *	The two questions this function asks of nargs() are "was I called
 *	with two arguments?" and "was I called with any?"  On the VAX that is
 *	answerable: libc's nargs() (gen.vax/nargs.s) loads the argument-count
 *	word the caller's CALLS left at *8(fp).  Nothing in the i386 cdecl
 *	convention records it -- the callee sees pushed values, never a count
 *	-- so it cannot be recovered at run time, and a made-up answer would
 *	be a policy dressed as a fact.
 *
 *	So the count becomes a parameter, supplied by each caller from what it
 *	statically knows.  The body below is the release's, unchanged: defining
 *	nargs() as a macro over the parameter means every `nargs()' in it now
 *	reads the count, and the two expressions stay textually identical to
 *	the VAX's.
 *
 *	Callers and their counts, from enumerating the call sites:
 *	    0  abort_.c, s_rnge.c, subout.c
 *	    1  c_div.c, z_div.c, libI77 err.c
 *	    2  main.c (sigdie) -- the only caller that forces a dump
 *	For count 0 the two values are never read: `(0 != 2)' short-circuits
 *	the first expression true and `if (0)' takes the else branch.  They
 *	are passed as -2 and 0, and -2 is the value the else branch assigns
 *	to errno anyway.
 */
#define nargs()	nargsp
f77_abort( err_val, act_core, nargsp )
int err_val, act_core, nargsp;
#else
f77_abort( err_val, act_core )
#endif i386
{
	char first_char, *env_var;
	int core_dump;

	env_var = getenv("f77_dump_flag");
	first_char = (env_var == NULL) ? 0 : *env_var;

	signal(SIGILL, SIG_DFL);
	sigsetmask(0);			/* don't block */

	/* see if we want a core dump:
		first line checks for signals like hangup - don't dump then.
		second line checks if -lg specified to ld (e.g. by saying
			-g to f77) and checks the f77_dump_flag var. */
	core_dump = ((nargs() != 2) || act_core) &&
	    ( (_lg_flag && (first_char != 'n')) || first_char == 'y');

	if( !core_dump )
		fprintf(units[STDERR].ufd,"*** Execution terminated\n");

	f_exit();
	_cleanup();
	if( nargs() ) errno = err_val;
	else errno = -2;   /* prior value will be meaningless,
				so set it to undefined value */

	if( core_dump ) abort();
	else  exit( errno );
}
