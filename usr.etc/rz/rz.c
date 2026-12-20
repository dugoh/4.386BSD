/*
 * rz.c -- omen ZMODEM receive, configured for this port.
 *
 *	The program itself is Chuck Forsberg's, unmodified, and lives at
 *	/usr/new/src/rzsz/rz.c.  This file exists only because the source is
 *	selected by preprocessor macros on the compiler command line, and the
 *	port's build loop has no per-program flag mechanism:
 *
 *	    make bsd
 *		cc -DMD=2 -Dstrchr=index -DV7 -O rz.c -o rz
 *
 *	so the same four definitions are made here instead.  Nothing else is
 *	added: if a change is ever needed to the program itself, it belongs in
 *	the source at /usr/new/src/rzsz/ where it can be seen and diffed
 *	against the release, not here.
 *
 *	V7 is what selects the sgtty(4) terminal handling and the BSD system
 *	calls, which is what this machine is.  Without it rbsb.c takes its
 *	#ifndef USG branch and includes <termio.h>, which is System V.
 *
 *	MD=2 selects the directory-creating code (John Gilmore's, from tar).
 *	4.3BSD has mkdir(2), so a received path with directories in it can be
 *	created as it arrives.
 *
 *	strchr=index because the vendor's Makefile does it for BSD: this libc
 *	has both, and the release was written against index().
 *
 *	rb and rx are links to rz; see userland.list.
 */

#define V7
#define MD 2
#define strchr index

/*
 *	4.3BSD's <errno.h> carries the error codes and nothing else; programs
 *	that use errno declare it themselves, which is how the release's own
 *	programs do it (ucb/ftp/ruserpass.c, ucb/vacation.c).  rz.c comes from
 *	the System V side of the world, where the header declares it, so the
 *	declaration it expects is supplied here rather than by editing the
 *	source.
 */
extern int errno;

#include "/usr/new/src/rzsz/rz.c"
