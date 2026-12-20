/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#if defined(LIBC_SCCS) && !defined(lint)
static char sccsid[] = "@(#)valloc.c	5.2 (Berkeley) 3/9/86";
#endif LIBC_SCCS and not lint

/*
 *	valloc -- malloc, aligned to a page.
 *
 *	Two things about this file are worth writing down, because both look
 *	like bugs and neither is.
 *
 *	When malloc fails, the alignment arithmetic is applied to NULL:
 *	(0 + (valsiz-1)) & ~(valsiz-1).  That is 0 for every page size --
 *	checked for 512 through 8192, and for a non-power-of-two 3000 as
 *	well, since the low bits of (valsiz-1) are cleared by the mask in
 *	each case.  So the failure path already returns NULL, and no check
 *	is needed here.  It is written down so the next reader does not add
 *	one and call it a fix.
 *
 *	The alignment is done by over-allocating and returning the first
 *	aligned address at or after the block, which loses the slack before
 *	it: 0 to pagesize-1 bytes per call, unrecoverable.  That is
 *	upstream's design and it stays.  Recovering it means storing a
 *	header under every allocation so free() can find the real block,
 *	which changes free() for every caller to save 4KB on a few.
 */
char	*malloc();
int	getpagesize();

char *
valloc(i)
	int i;
{
	int valsiz = getpagesize(), j;
	char *cp = malloc(i + (valsiz-1));

	j = ((int)cp + (valsiz-1)) &~ (valsiz-1);
	return ((char *)j);
}
