/*
 * Copyright (c) 1983 Regents of the University of California.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms are permitted
 * provided that the above copyright notice and this paragraph are
 * duplicated in all such forms and that any documentation,
 * advertising materials, and other materials related to such
 * distribution and use acknowledge that the software was developed
 * by the University of California, Berkeley.  The name of the
 * University may not be used to endorse or promote products derived
 * from this software without specific prior written permission.
 * THIS SOFTWARE IS PROVIDED ``AS IS'' AND WITHOUT ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, WITHOUT LIMITATION, THE IMPLIED
 * WARRANTIES OF MERCHANTIBILITY AND FITNESS FOR A PARTICULAR PURPOSE.
 */

#if defined(LIBC_SCCS) && !defined(lint)
static char sccsid[] = "@(#)gethostent.c	5.5 (Berkeley) 6/27/88";
#endif /* LIBC_SCCS and not lint */

#include <sys/types.h>
#include <netdb.h>

/*
 * gethostent -- sequential access to the host table.
 *
 *	4.3BSD ships TWO host-lookup configurations and lib/libc/Makefile
 *	picks one with
 *
 *		HOSTLOOKUP=	hosttable
 *	or	HOSTLOOKUP=	named
 *
 *	and only net/${HOSTLOOKUP} reaches the library.  The hosttable
 *	variant supplies gethostent.c, which defines gethostent() as well
 *	as sethostent()/endhostent()/sethostfile(); the named variant
 *	supplies sethostent.c, which defines only the last three, and its
 *	gethostnamadr.c carries the host-file reader as _gethtent().
 *
 *	So in the named configuration -- the one this port builds -- the
 *	header still DECLARES gethostent() (netdb.h:60) and the library
 *	does not DEFINE it.  Measured: etc/mkhosts.c, which reads /etc/hosts
 *	through sethostfile()/sethostent()/gethostent() and writes the ndbm
 *	database, fails to link with `Undefined: _gethostent'.  4.3BSD's own
 *	etc/Makefile marks mkhosts OPTIONAL with the note "If gethosts() is
 *	not in libc, mkhosts isn't installed", so the release knew; what it
 *	did not do is give the named configuration the entry point anyway.
 *
 *	It costs one function.  _gethtent() already opens the host file,
 *	reads a line, and fills in the static struct hostent; it is the
 *	body of gethostent() with a different name, because the hosttable
 *	configuration also calls it from gethostbyname()'s fallback path.
 *	Wrapping it restores the declared API and lets mkhosts build.
 *
 *	WHAT THIS DOES NOT DO.  It does not make this machine resolve
 *	through the database mkhosts writes.  The named configuration's
 *	gethostbyname() asks the name server and falls back to reading
 *	/etc/hosts as TEXT (_gethtbyname, HOSTDB); the ndbm database is
 *	read only by net/hosttable's gethostnamadr.c, which is not built
 *	here.  A host that wants the database consulted switches HOSTLOOKUP
 *	to hosttable, and then gethostent comes from that directory and
 *	this file is not built.  Meanwhile mkhosts still builds and runs,
 *	and gethostent() is usable by anything that walks the host file --
 *	which is what the header has always promised.
 */

extern struct hostent *_gethtent();

struct hostent *
gethostent()
{
	return (_gethtent());
}
