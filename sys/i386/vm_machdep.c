/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)vm_machdep.c	7.3 (Berkeley) 5/7/88
 */

/*
 * Per-page protection.
 *
 *	4.3BSD's settprot() walks the process's text page-table entries and
 *	puts tprot in each, so that text is read-only while it is shared and
 *	writable only while it is being loaded.
 *
 *	The port used to say this could not be done -- "memory is identity
 *	mapped, user text is loaded into memory that has no page attributes of
 *	its own, so a program can write its own text today".  That stopped
 *	being true when per-process page tables landed: a text page is now
 *	entered without PM_RW, so the hardware refuses the write.  The claim
 *	in this file's header had gone stale by four stages.
 *
 *	What was NOT true, and is the reason this is worth more than a
 *	comment: a write to that page did not abort the program, it HUNG the
 *	machine.  The trap handler asked pmap_demand(), which answers
 *	"present" for a present page, so the write was re-run for ever.  The
 *	decision lives in pmap_fault() now and this call is what gives it
 *	something to decide about.
 */

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "proc.h"
#include "text.h"
#include <machine/pte.h>
#include "seg.h"		/* RO and RW -- what vm_text.c passes to settprot */

/*
 * settprot -- set the current process's text protection.
 *
 *	tprot is RO or RW from seg.h, the VAX's protection values: the
 *	machine-independent callers (vm_text.c's xalloc) use those names and
 *	have no idea what an i386 pte looks like.  Comparing against RW is
 *	how the intent is recovered without teaching those callers anything.
 */
settprot(tprot)
	long tprot;
{
	extern int pmap_textprotect();

	if (u.u_procp == 0)
		return;
	pmap_textprotect(u.u_procp->p_ndx, tprot != RW);
}
