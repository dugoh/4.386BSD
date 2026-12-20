/*
 * strcpyn.c -- copy at most n bytes, truncating or null-padding to n.
 *
 * 4.3BSD keeps this in lib/libc/compat-sys5/, the System V compatibility
 * half of the old libc, and this port's libc did not carry that directory.
 * The port's own include/string.h declares all three of strcatn/strcmpn/
 * strcpyn, so the declarations were here and the code was not; w(1) needed
 * strcatn and strcmpn, and this is the third of the set rather than a
 * partial one.
 *
 * Provenance: 4.3BSD-Quasijarus/lib/libc/compat-sys5/strcpyn.c, verbatim
 * below this note.  It is portable C with nothing machine-dependent in it;
 * only the directory it lived in kept it off this machine.
 */
/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#if defined(LIBC_SCCS) && !defined(lint)
static char sccsid[] = "@(#)strcpyn.c	4.3 (Berkeley) 3/9/86";
#endif LIBC_SCCS and not lint

/*
 * Copy s2 to s1, truncating or null-padding to always copy n bytes
 * return s1
 */

char *
strcpyn(s1, s2, n)
register char *s1, *s2;
{
	register i;
	register char *os1;

	os1 = s1;
	for (i = 0; i < n; i++)
		if ((*s1++ = *s2++) == '\0') {
			while (++i < n)
				*s1++ = '\0';
			return(os1);
		}
	return(os1);
}
