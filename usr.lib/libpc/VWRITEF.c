/* Copyright (c) 1979, 1989 Regents of the University of California */

static char sccsid[] = "@(#)VWRITEF.c	8.1 (Berkeley) 6/6/93";

/*
 *	Formatted write from the interpreter's stack, 4.4BSD-Lite's version.
 *
 *	The compiler leaves the format arguments in the interpreter's own
 *	stack; px cannot turn those into a varargs list the way the VAX's
 *	C stack let the older WRITEF do, so the interpreter passes a pointer
 *	to the argument area and this routine hands it to vfprintf.
 *	va_list in this libc is char * (varargs.h), which is why the
 *	pointer can be passed across the call unchanged.
 */

#include "h00vars.h"
#include <varargs.h>

VWRITEF(curfile, file, format, args)
	register struct iorec	*curfile;
	FILE			*file;
	char			*format;
	va_list			args;
{
	if (curfile->funit & FREAD) {
		ERROR("%s: Attempt to write, but open for reading\n",
			curfile->pfname);
		return;
	}
	vfprintf(file, format, args);
	if (ferror(curfile->fbuf)) {
		PERROR("Could not write to ", curfile->pfname);
		return;
	}
}
