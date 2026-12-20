/*
 * strcmpn.c -- compare at most n bytes.
 *
 * 4.3BSD keeps this in lib/libc/compat-sys5/, the System V compatibility
 * half of the old libc, and this port's libc did not carry that directory.
 * w(1) calls it, so the link failed on _strcmpn -- and the port's own
 * include/string.h has declared all three of strcatn/strcmpn/strcpyn since
 * it was written, so the declarations were here and the code was not.
 *
 * Provenance: 4.3BSD-Quasijarus/lib/libc/compat-sys5/strcmpn.c, verbatim
 * below this note.  It is portable C with nothing machine-dependent in it;
 * only the directory it lived in kept it off this machine.
 */
/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#if defined(LIBC_SCCS) && !defined(lint)
static char sccsid[] = "@(#)strcmpn.c	4.3 (Berkeley) 3/9/86";
#endif LIBC_SCCS and not lint

/*
 * Compare strings (at most n bytes):  s1>s2: >0  s1==s2: 0  s1<s2: <0
 */

strcmpn(s1, s2, n)
register char *s1, *s2;
register n;
{

	while (--n >= 0 && *s1 == *s2++)
		if (*s1++ == '\0')
			return(0);
	return(n<0 ? 0 : *s1 - *--s2);
}
