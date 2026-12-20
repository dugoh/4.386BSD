/*
 * sz.c -- omen ZMODEM send, configured for this port.
 *
 *	The program itself is Chuck Forsberg's, unmodified, and lives at
 *	/usr/new/src/rzsz/sz.c.  This file only supplies the definitions the
 *	vendor's Makefile passes on the command line, for the reason given in
 *	rz.c: this build loop has no per-program flag mechanism.
 *
 *	    make bsd
 *		cc -DV7 -O -DNFGVMIN sz.c -o sz
 *
 *	V7 selects the sgtty(4) terminal handling.
 *
 *	NFGVMIN is the vendor's own workaround for systems where c_cc[VMIN]
 *	"doesn't work properly (even though it compiles without error!)" --
 *	their words, from the release notes in sz.c.  It makes the reader
 *	wait for one character at a time rather than trusting VMIN, which is
 *	the safe choice on a terminal path this port has not exercised.
 *
 *	sb and sx are links to sz; see userland.list.
 */

#define V7
#define NFGVMIN

#include "/usr/new/src/rzsz/sz.c"
