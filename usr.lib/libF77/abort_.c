/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)abort_.c	5.2	11/3/86
 */

#include <stdio.h>

#if	pdp11
abort_()
{
	fprintf(stderr, "Fortran abort routine called\n");
	f_exit();
	_cleanup();
	abort();
}
#else	vax || tahoe
abort_(msg,len)
char *msg; int len;
{
	fprintf(stderr, "abort: ");
#ifdef i386
	/*
	 *	"was a message supplied?"  On the VAX nargs() answers it; here
	 *	the length is the same question asked of a value that was
	 *	actually passed, so nothing is guessed.  A zero-length message
	 *	reads as no message, which is what it prints as.
	 */
	if (len > 0) while (len-- > 0) fputc(*msg++, stderr);
#else
	if (nargs()) while (len-- > 0) fputc(*msg++, stderr);
#endif i386
	else fprintf(stderr, "called");
	fputc('\n', stderr);
#ifdef i386
	f77_abort(-2, 0, 0);
#else
	f77_abort();
#endif i386
}
#endif	vax || tahoe
