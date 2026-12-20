/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)getpwuid.c
 */

/*
 * getpwuid, getpwnam -- look a user up in /etc/passwd.
 *
 * 4.3BSD-Quasijarus's libc keeps these in getpwnamuid.c, which reads a
 * *dbm* database (`/etc/passwd.db') and has no fallback: every entry goes
 * through dbm_fetch(), and dbm is not here.  This medium carries a plain
 * /etc/passwd and no database, so that version cannot work on it at all.
 *
 * This is the same shape as 4.3BSD's own getgrgid.c, next to getgrent.c:
 * walk the file with the sequential reader and stop at the match.  It is the
 * form UNIX V7's getpwnam() uses (reference/v7x86-0.8a-all), and it is what
 * getpwuid() did before the database existed.
 *
 * It is slow -- one pass per lookup -- and that is honest for a machine with
 * four users in its password file.  Replacing it with the dbm version is a
 * question for when dbm is ported, and both can then live side by side.
 */
#include <pwd.h>

struct passwd *
getpwuid(uid)
	register uid;
{
	register struct passwd *p;
	struct passwd *getpwent();

	setpwent();
	while ((p = getpwent()) && p->pw_uid != uid)
		;
	endpwent();
	return (p);
}

struct passwd *
getpwnam(name)
	char *name;
{
	register struct passwd *p;
	struct passwd *getpwent();
	extern int strcmp();

	setpwent();
	while ((p = getpwent()) && strcmp(name, p->pw_name))
		;
	endpwent();
	return (p);
}
