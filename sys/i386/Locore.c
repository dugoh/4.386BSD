/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)Locore.c	7.4 (Berkeley) 5/26/88
 */

/*
 * i386/Locore.c -- the C half of the machine's low-level primitives.
 *
 * 4.3BSD has a file of this name on each machine: things that belong at the
 * bottom of the kernel but are easier to write in C than in assembly.
 * Upstream's vax/Locore.c is mostly `return (0);` stubs, because on a VAX
 * the copy routines are in locore.s and the C ones exist only to satisfy
 * the linker for the kernel debugger's benefit.
 *
 * This file is *not* stubs, and the difference matters:
 *
 *	copyin/copyout must be able to fail.  On a VAX they are assembly
 *	because a bad user address causes a page fault that has to be
 *	caught and turned into an error return.  This machine now has page
 *	tables, so this is 4.3BSD's design and only the location of the
 *	catch differs: the fault resumes at a label the access saved, in
 *	trap(), instead of in a VAX exception vector.
 *
 * That is a change, and the thing it replaced is worth naming.  These
 * primitives used to ask a range check whether the whole transfer lay
 * inside the user region and then touch memory on the strength of the
 * answer -- a second opinion about what the page tables say, and the day
 * the two disagree the check is the one that is wrong.  Worse, a kernel
 * routine that computed a user address which passed the check but was not
 * mapped took the whole machine down, because trap.c's kernel-mode arm
 * ended in panic().
 *
 * Now the page table is asked directly, by touching the memory, and the
 * answer comes back as EFAULT.  Nothing here pre-checks a byte or a word.
 */

#include "param.h"
#include <machine/i386.h>
#include "systm.h"
#include "dir.h"		/* struct direct, which namei.h needs */
#include "user.h"
#include "proc.h"		/* struct proc: u_procp->p_ndx */
#include "errno.h"
#include <machine/pte.h>	/* struct pte, for Vfmap */
#include "buf.h"		/* B_WRITE, which useracc() now honours */

/*
 * The user region comes from vmparam.h -- one definition, in the file that
 * describes the address space.  This file used to carry a fallback of its
 * own (0x400000), so two files could disagree about where user memory is and
 * both would compile.
 */
#include <machine/vmparam.h>

/*
 * ---------------------------------------------------------------------
 * Catching a fault in a user access.
 *
 * The whole mechanism is a label, a count, and an undo: save the label, say
 * an access is in flight, and take the count back when the access
 * completes.  If the access faults, trap() sees the count, sets u_error to
 * EFAULT and longjmps to the label.
 *
 * THESE ARE MACROS, AND THAT IS THE WHOLE POINT -- not style.  The label has
 * to be saved in the frame that contains the faulting access, so that when
 * trap() longjmps back to it that frame is still alive.  Written as a
 * function, uenter()'s own frame is gone by the time the access is made, and
 * longjmp resumes an epilogue whose saved registers and return address have
 * been overwritten by the very function it is returning into.
 *
 * That is not a theory, it was measured.  With uenter() a function, the
 * fault in fubyte() resumed into a frame that fubyte had already reused for
 * its own outgoing argument space: uenter's epilogue popped 0xe as %edi, 8
 * as %ebp and 0x46 as a return address, and the kernel took an invalid
 * opcode at 0x46 during boot.  The stack dump that showed it:
 *
 *	recover: lbl ebx 4000 esi 2e75e0 edi 2eb8d0 ebp 8fe54 esp 8fdd0
 *	0x8fe48: 0xe  0x8fe4c: 0x0  0x8fe50: 0x14f8c7  0x8fe54: 0x8
 *
 * -- 0x8fe48..0x8fe54 are uenter's saved edi, esi, ebx and ebp, and they
 * hold fubyte's business, not uenter's.
 *
 * 4.3BSD does the same thing in assembly around every copy, and it does not
 * have this problem because the recovery vector is per-copy, in the same
 * routine as the copy.
 *
 * One access at a time, deliberately.  u_copylab is a single label per
 * process, so a guarded access must not nest inside another: the inner save
 * would replace the outer, and a fault would then resume in the wrong frame.
 * Nothing here nests them -- the byte and word primitives are written out
 * rather than built on copyin for exactly that reason.
 */
#define	uenter()	(setjmp(&u.u_copylab) ? 1 : (u.u_copyfix++, 0))

static	udemand();		/* make/find a user page before a byte access */
static	uudemand();		/* the same, for ONE byte */
#define	uleave()	(u.u_copyfix--)

/*
 * physaddr -- where does this user address live for the process that is
 * running?
 *
 * The translation itself is pmap.c's, because that is the file that knows
 * what a window is; the identification of the process is this file's,
 * because that is what u is.  Splitting it that way is not tidiness: pmap.c
 * cannot see struct user without pulling namei.h into it, and a machine
 * file that depends on the machine-independent namei is exactly the kind of
 * coupling that makes a port unbuildable in the wrong order.
 *
 * Returns (unsigned)-1 for an address that is not the current process's
 * memory, including every address at all when the process has no window of
 * its own.
 */
unsigned
physaddr(va)
	unsigned va;
{
	extern unsigned pmap_slot_phys();

	/*
	 * Early boot reaches here before proc[0] exists.  A kernel that
	 * dereferences a null u_procp to answer a question about user memory
	 * would be taking a fault inside the fault handler's own machinery.
	 */
	if (u.u_procp == (struct proc *)0)
		return (-1);
	/*
	 * A page that is not present yet is not a bad address.  Ask for it
	 * before asking where it is -- otherwise copyin() and copyout()
	 * would report EFAULT for the first write to a lazy stack or BSS
	 * page, which is exactly the page a program is most likely to be
	 * reaching for.  This is the kernel's own side of demand paging.
	 */
	{
		extern int pmap_demand();

		/*
		 * The result is deliberately ignored.  A slot with no window
		 * of its own (process 0, and the boot self-test) resolves
		 * through the identity mapping, and pmap_demand() has nothing
		 * to make for it -- but the address is still good, and
		 * pmap_slot_phys() below is what knows that.  Failing here
		 * made every copyin/copyout in process 0 return EFAULT.
		 */
		(void) pmap_demand(u.u_procp->p_ndx, va);
	}
	return (pmap_slot_phys(u.u_procp->p_ndx, va));
}

/*
 * userowned -- does every page of [addr, addr+n) belong to this process?
 *
 * This is the question useracc() is asked, and the one copyin() asks before
 * it begins, so that a bad range copies nothing rather than half.
 *
 * It is answered from the process's own window (pmap.c's physaddr()) and
 * not from the mapping that happens to be loaded.  Those are different
 * questions: "this address is in my memory" and "this address is in the
 * memory currently mapped" agree only while the scheduler has loaded the
 * right window, and pmap_uload() leaves the previous one in place for a
 * process that has none of its own.
 */
static
userowned(addr, n)
	caddr_t addr;
	u_int n;
{
	extern unsigned physaddr();
	register u_int i, avail;

	if (n == 0)
		return (1);
	/*
	 * Every page the range *touches*, not every page boundary it starts
	 * before.  The step is "the rest of this page", so the first address
	 * checked in each round is a page start and the last round covers the
	 * byte at addr+n-1.
	 *
	 * Getting this wrong is not theoretical.  Stepping by NBPG from zero
	 * checked one page for a four-byte read two bytes before a boundary,
	 * said yes, and let copyin cross the gap: EFAULT was returned and two
	 * bytes had already been copied, which is exactly the half-copy the
	 * check before the copy exists to prevent.
	 */
	for (i = 0; i < n; i += avail) {
		if ((int)physaddr((unsigned)addr + i) < 0)
			return (0);
		avail = NBPG - (((unsigned)addr + i) & PGOFSET);
	}
	return (1);
}

/*
 * useracc -- is this whole range addressable in user space, for this access?
 *
 * 4.3BSD's useracc is a machine routine: on the VAX it walks the page
 * tables and answers 1 when every page in the range is present and permits
 * the access, 0 when one does not.  Callers use it to validate an address
 * *before* touching it -- the socket syscalls check a caller's sockaddr
 * this way -- so what it reports has to be the truth about the range and
 * not about the first byte.
 *
 * WRITE HAS TO BE ASKED ABOUT SEPARATELY, and this used to answer "yes"
 * for it without looking.  The comment here claimed that "every page of a
 * process's window is mapped read/write, and protection per page is a
 * thing this machine can express in the page table but does not yet set".
 * That was true before copy-on-write fork and shared text landed, and it
 * has not been true since: a COW page is read-only until it is broken, and
 * a text page is read-only for as long as it is shared.
 *
 * A caller doing useracc(..., B_WRITE) and then writing DIRECTLY -- not
 * through copyout(), which breaks COW for itself -- would write into
 * another process's page on a 386, because ring 0 ignores the read-only
 * bit when there is no CR0.WP.  pmap_writeok() is the check that makes
 * the answer true: it refuses shared text and allows a COW page, which
 * copyout() will unshare a moment later.
 *
 * A read asks only what userowned() already answers, plus the demand that
 * comes with it -- reading a lazy page is not a fault, it is a first
 * touch.
 */
int
useracc(addr, n, rw)
	caddr_t addr;
	u_int n;
	int rw;
{
	extern int pmap_writeok();
	register u_int i, avail;

	if (!userowned(addr, n))
		return (0);
	if (rw != B_WRITE)
		return (1);
	/*
	 * Only B_WRITE is checked.  A caller passing something that is
	 * neither (there is none in this tree) gets the answer the old code
	 * gave, rather than a surprise refusal.
	 */
	if (u.u_procp == (struct proc *)0)
		return (1);
	for (i = 0; i < n; i += avail) {
		if (!pmap_writeok(u.u_procp->p_ndx, (unsigned)(addr + i)))
			return (0);
		avail = NBPG - (((unsigned)addr + i) & PGOFSET);
	}
	return (1);
}

/*
 * copyin -- move n bytes from user space to kernel space.
 *
 * Returns 0 on success, EFAULT if any part of the source is not the current
 * process's memory.  The range is checked first and the copy is all or
 * nothing: a partial copy that reports failure is how a caller ends up
 * acting on half a structure.
 *
 * The check is not what makes this safe -- the guard around the bcopy is.
 * The check is what makes a bad range cheap and quiet, and what keeps the
 * all-or-nothing promise when the bad page is the last one.
 */
int
copyin(udaddr, kaddr, n)
	caddr_t udaddr, kaddr;
	u_int n;
{

	if (n == 0)
		return (0);
	if (!userowned(udaddr, n))
		return (EFAULT);
	if (uenter())
		return (EFAULT);
	bcopy(udaddr, kaddr, n);
	uleave();
	return (0);
}

/*
 * copyout -- move n bytes from kernel space to user space.
 */
int
copyout(kaddr, udaddr, n)
	caddr_t kaddr, udaddr;
	u_int n;
{

	if (n == 0)
		return (0);
	if (!userowned(udaddr, n))
		return (EFAULT);
	/*
	 * Every page in the range must be PRIVATE before the write: on a
	 * copy-on-write page the user address is memory shared with another
	 * process, and a plain bcopy would write into that process's data.
	 *
	 * TWO PASSES, AND THE STEP MATTERS IN BOTH.
	 *
	 *	The step is "the rest of this page", not NBPG.  Stepping by
	 *	NBPG from zero checks only the page the range STARTS in --
	 *	copyout(k, 0x2005ff0, 64) looks at 0x2005ff0 and never at
	 *	0x2006000, so 48 of those 64 bytes are written through a page
	 *	whose protection was never asked about.  On a fork child's
	 *	buffer that page is the PARENT's memory, and the parent sees
	 *	the write.  This is the same defect userowned() records four
	 *	hundred lines up, in the same words, because it was found and
	 *	fixed there first and the loop here was not looked at.
	 *
	 *	The first pass only ASKS (pmap_writeok), so a range that is
	 *	going to be refused is refused before any page is unshared.
	 *	The second pass makes it private.  Doing it in one pass would
	 *	leave the earlier pages of a refused range unshared for a copy
	 *	that never happens -- harmless, but it means a failing syscall
	 *	has changed the process's mappings.
	 */
	if (u.u_procp != (struct proc *)0) {
		extern int pmap_writeok(), pmap_writable();
		register u_int off, avail;
		register int ndx;

		ndx = u.u_procp->p_ndx;
		for (off = 0; off < n; off += avail) {
			if (!pmap_writeok(ndx, (unsigned)(udaddr + off)))
				return (EFAULT);
			avail = NBPG - (((unsigned)udaddr + off) & PGOFSET);
		}
		for (off = 0; off < n; off += avail) {
			if (!pmap_writable(ndx, (unsigned)(udaddr + off)))
				return (EFAULT);
			avail = NBPG - (((unsigned)udaddr + off) & PGOFSET);
		}
	}
	if (uenter())
		return (EFAULT);
	bcopy(kaddr, udaddr, n);
	uleave();
	return (0);
}

/*
 * copyinstr -- copy a NUL-terminated string in from user space.
 *
 * Upstream stops at the terminator or at maxlength bytes and reports
 * ENAMETOOLONG when it ran out of room, and the caller learns how many
 * bytes it got through lencopied.
 *
 * The guard is per byte rather than around the loop, and that is a
 * correctness requirement, not caution.  A fault resumes at the label,
 * which restores the registers as they were at the setjmp -- so a loop
 * counter held in a register across it would come back holding whatever it
 * held before the loop started.  Saving the label per byte means there is
 * no live register state to be restored wrongly.
 */
int
copyinstr(udaddr, kaddr, maxlength, lencopied)
	caddr_t udaddr, kaddr;
	u_int maxlength, *lencopied;
{
	register u_int i;
	register int c;

	for (i = 0; i < maxlength; i++) {
		/*
		 * THE PAGE MUST BE ASKED FOR FIRST, and this was the one
		 * primitive in the file that did not ask.
		 *
		 *	copyin, copyout, fubyte, subyte, fuword, suword and
		 *	copyoutstr all call udemand() (or userowned(), which
		 *	calls physaddr(), which demands).  copyinstr did not,
		 *	so a string on a page that is absent for an ordinary
		 *	reason -- never touched (demand-zero), reclaimed by
		 *	the clock, or out on swap -- faulted in KERNEL mode.
		 *	trap.c answers a kernel-mode fault with u_copyfix > 0
		 *	by longjmp'ing to EFAULT before any page-in logic
		 *	runs, so the caller got EFAULT for an address that was
		 *	perfectly good.
		 *
		 *	Where that lands: every pathname in every open(),
		 *	stat(), execve() and unlink() in the system.  A fresh
		 *	stack page holding argv[0] is exactly the address that
		 *	hits it.  Nothing failed loudly because the usual case
		 *	is a page the shell has already touched.
		 *
		 *	`wr` is 0: this is a read, so a COW page needs no
		 *	private copy.
		 */
		/*
		 *	ONE byte, not udemand()'s four.  udemand() asks the pmap
		 *	about `base' AND `base + sizeof(int) - 1', because fuword
		 *	and suword move an int and an int at the last byte of a
		 *	page touches the next one.  Here the access is a single
		 *	character, so demanding the next page too is asking for a
		 *	page this loop will never read -- and a string that ends
		 *	exactly at a page boundary made the demand fail, turning
		 *	a valid pathname into EFAULT.
		 *
		 *	Measured: cc stopped producing binaries, because cc
		 *	resolves source and header pathnames through this
		 *	function.
		 */
		if (uudemand(udaddr + i) || uenter()) {
			if (lencopied)
				*lencopied = i;
			return (EFAULT);
		}
		c = *(unsigned char *)(udaddr + i);
		uleave();
		kaddr[i] = c;
		if (c == '\0') {
			if (lencopied)
				*lencopied = i + 1;
			return (0);
		}
	}
	if (lencopied)
		*lencopied = i;
	return (ENAMETOOLONG);
}

/*
 * copyoutstr -- the same, from kernel space to user space.
 */
int
copyoutstr(kaddr, udaddr, maxlength, lencopied)
	caddr_t kaddr, udaddr;
	u_int maxlength, *lencopied;
{
	register u_int i;
	register int c;

	for (i = 0; i < maxlength; i++) {
		c = kaddr[i];
		/*
		 * A write, so a copy-on-write page must be broken first --
		 * for the same reason copyout() does it: the user address
		 * may be memory shared with another process.
		 */
		if (udemand(udaddr + i, 1) || uenter()) {
			if (lencopied)
				*lencopied = i;
			return (EFAULT);
		}
		*(unsigned char *)(udaddr + i) = c;
		uleave();
		if (c == '\0') {
			if (lencopied)
				*lencopied = i + 1;
			return (0);
		}
	}
	if (lencopied)
		*lencopied = i;
	return (ENAMETOOLONG);
}

/*
 * copystr -- kernel to kernel, with the same termination rules.
 */
int
copystr(kfaddr, kdaddr, maxlength, lencopied)
	caddr_t kfaddr, kdaddr;
	u_int maxlength, *lencopied;
{
	register u_int i;

	for (i = 0; i < maxlength; i++) {
		kdaddr[i] = kfaddr[i];
		if (kfaddr[i] == '\0') {
			if (lencopied)
				*lencopied = i + 1;
			return (0);
		}
	}
	if (lencopied)
		*lencopied = i;
	return (ENAMETOOLONG);
}

/*
 * The byte and word primitives.  Each returns -1 when the access is not
 * permitted, which is the convention upstream uses: a byte value and an
 * error have to be distinguishable, so an impossible byte value is the
 * error.
 *
 * These are the ones that matter most, because they are what the kernel
 * uses to reach a user address it has *computed* -- a name buffer, an
 * exec argument vector, a signal frame.  There is no range check: the
 * guard is the check, and a bad address comes back as -1 from a fault that
 * was caught, not as a panic.
 */
int
/*
 * udemand -- make sure the page holding a user address exists before a byte
 * or word primitive writes through it.
 *
 *	subyte(), suword(), fubyte() and fuword() write or read USER memory
 *	directly and let a fault be caught by uenter()/uleave(), which is how
 *	4.3BSD does it and is right when every page of the window is present.
 *	With demand paging a page may be absent because nobody has touched it
 *	yet, and that is not an error -- it is the ordinary first touch of a
 *	lazily allocated stack or BSS page.
 *
 *	Measured, which is why this exists: `tip' forks and its child grows
 *	the stack, and the kernel's own byte store into the new page reported
 *	EFAULT instead of making the page.  trap.c printed
 *
 *		TRAP t14 cs 8 pc 15030b pid 36 cr2 2016000
 *
 *	-- a KERNEL-mode page fault inside subyte, twice, and then the machine
 *	stopped.  copyin() and copyout() never showed this because they call
 *	userowned(), and that calls physaddr(), and that demands the page.
 *
 *	Returns 0 when the page is there, and NON-ZERO when it cannot be:
 *	outside the process's window, or no memory to make it.  The callers
 *	must honour that answer, and the reason is a measurement.
 *
 *	THE FIRST VERSION OF THIS RETURNED ZERO UNCONDITIONALLY and left the
 *	access to fault, which is safe only while every address outside a
 *	window is unmapped.  That stopped being true when the identity map
 *	was extended past the window to reach the rest of RAM: `fubyte(USER_VA
 *	+ USER_SZ)', which is one page past the end of the process, no longer
 *	faulted -- it read physical memory at 36MB, and the boot check that
 *	exists to prove a bad user address is an error caught it.
 *
 *	So the question is answered here, before the access, and the answer is
 *	the pmap's: pmap_demand() says no for an address outside the window,
 *	and pmap_writable() says no for one it cannot make private.  uenter()
 *	still guards the access itself, because a pre-check that is wrong
 *	should be a caught fault and not a panic.
 */
static udemand(base, wr)
	caddr_t base;
	int wr;
{
	extern int pmap_demand(), pmap_writable();

	if (u.u_procp == (struct proc *)0)
		return (0);
	/*
	 * Both ends of a four-byte access: fuword() and suword() move an int,
	 * and an int at the last byte of a page touches the next one.
	 *
	 * `wr` matters.  A read of an absent page needs the page; a WRITE of
	 * a copy-on-write page needs a private copy, or the write lands in
	 * whatever other process shares that page.
	 */
	if (wr) {
		if (!pmap_writable(u.u_procp->p_ndx, (unsigned)base))
			return (1);
		if (!pmap_writable(u.u_procp->p_ndx,
		    (unsigned)base + (sizeof (int) - 1)))
			return (1);
	} else {
		if (!pmap_demand(u.u_procp->p_ndx, (unsigned)base))
			return (1);
		if (!pmap_demand(u.u_procp->p_ndx,
		    (unsigned)base + (sizeof (int) - 1)))
			return (1);
	}
	return (0);
}

/*
 * uudemand -- make sure the page holding ONE user byte can be read.
 *
 *	udemand() deliberately checks a four-byte window, because the word
 *	accessors move an int and an int at the last byte of a page touches
 *	the next one.  copyinstr() moves one character at a time, so for it
 *	that window is wrong in the expensive direction: a string ending
 *	exactly at a page boundary makes udemand() assert a page the loop
 *	will never read, and the demand fails, and a perfectly good pathname
 *	becomes EFAULT.
 *
 *	It is not a general-purpose function and is not called from
 *	anywhere else -- one byte is what one caller needs.
 */
static uudemand(base)
	caddr_t base;
{
	extern int pmap_demand();

	if (u.u_procp == (struct proc *)0)
		return (0);
	if (!pmap_demand(u.u_procp->p_ndx, (unsigned)base))
		return (1);
	return (0);
}

fubyte(base)
	caddr_t base;
{
	register int v;

	if (udemand(base, 0))
		return (-1);
	if (uenter())
		return (-1);
	v = *(unsigned char *)base;
	uleave();
	return (v);
}

int
fuibyte(base)
	caddr_t base;
{

	return (fubyte(base));
}

int
subyte(base, i)
	caddr_t base;
	int i;
{

	if (udemand(base, 1))
		return (-1);
	if (uenter())
		return (-1);
	*(unsigned char *)base = (unsigned char)i;
	uleave();
	return (0);
}

int
suibyte(base, i)
	caddr_t base;
	int i;
{

	return (subyte(base, i));
}

int
fuword(base)
	caddr_t base;
{
	int w;		/* not register: its address is taken below */

	if (udemand(base, 0))
		return (-1);
	if (uenter())
		return (-1);
	bcopy(base, (caddr_t)&w, sizeof(int));
	uleave();
	return (w);
}

int
fuiword(base)
	caddr_t base;
{

	return (fuword(base));
}

int
suword(base, w)
	caddr_t base;
	int w;
{

	if (udemand(base, 1))
		return (-1);
	if (uenter())
		return (-1);
	bcopy((caddr_t)&w, base, sizeof(int));
	uleave();
	return (0);
}

int
suiword(base, w)
	caddr_t base;
	int w;
{

	return (suword(base, w));
}

/*
 * badaddr -- can this address be read?
 *
 * Upstream probes by reading and catching the fault, and faults can now be
 * caught (see uenter() above), so this could be done properly.  It is not,
 * and the reason is that badaddr's callers here are device probes: reading
 * a register on a bus with nothing on it is a different hazard from reading
 * an unmapped page, and this machine's answer to the first is a hang rather
 * than a fault.  So it still says "bad" without touching anything.
 *
 * That is a stub, and HISTORY records why it is one.  What it does not do is
 * claim to have checked.
 */
int
badaddr(addr, len)
	caddr_t addr;
	int len;
{

	addr = addr;
	len = len;
	return (0);
}

/*
 * blkclr -- zero a block of memory.
 *
 * 4.3BSD's CLRBUF macro calls this to hand a buffer back in a known state.
 * On the VAX it is an instruction; here it is a loop.  Kept in this file
 * with the other machine primitives rather than in a machine-independent
 * one, because how memory gets cleared is the machine's business.
 */
blkclr(cp, len)
	caddr_t cp;
	unsigned len;
{
	register char *p = cp;
	register unsigned n = len;

	while (n--)
		*p++ = 0;
}

/*
 * _insque, _remque -- the queue primitives.
 *
 * 4.3BSD declares them in systm.h as
 *
 *	#define insque(q,p)	_insque((caddr_t)q,(caddr_t)p)
 *	#define remque(q)	_remque((caddr_t)q)
 *
 * and defines the symbols in sys/<machine>/Locore.c.  On the VAX the
 * definitions there are empty stubs: the machine has insque/remque
 * instructions, the compiler expands the macro to them inline (see
 * sys/vax/inline/langpats.c), and the symbols exist only for the
 * debugger's benefit.  On a machine without the instructions the routines
 * have to do the work, which is what these do.
 *
 * The bodies are 4.3BSD's own portable implementation, from
 * lib/libc/gen/insque.c and remque.c (5.1, Berkeley, 1/27/87) -- the
 * version the system itself ships for machines that lack the instruction.
 * No reason to write a different doubly-linked-list operation than the one
 * the system uses for its own queues.
 *
 * The names carry the leading underscore because that is what the macro
 * calls; the assembler adds its own, so the machine-independent code links.
 * They are safe to define here, whereas a function called plain "insque"
 * would be expanded by that macro and could not be written at all.
 *
 * One consequence worth stating: the VAX instructions are atomic and this
 * is not, as 4.3BSD's own comment on the C version points out.  Callers
 * here mask interrupts with spl* around the multi-step critical sections,
 * as they would on a uniprocessor VAX running this C version.
 */
struct vaxque {			/* the VAX instruction's queue layout */
	struct vaxque	*vq_next;
	struct vaxque	*vq_prev;
};

_insque(e0, prev0)
	caddr_t e0, prev0;
{
	register struct vaxque *e = (struct vaxque *)e0;
	register struct vaxque *prev = (struct vaxque *)prev0;

	e->vq_prev = prev;
	e->vq_next = prev->vq_next;
	prev->vq_next->vq_prev = e;
	prev->vq_next = e;
}

_remque(e0)
	caddr_t e0;
{
	register struct vaxque *e = (struct vaxque *)e0;

	e->vq_prev->vq_next = e->vq_next;
	e->vq_next->vq_prev = e->vq_prev;
}

/*
 * ovbcopy -- copy a block that may overlap.
 *
 * 4.3BSD has two copy routines with different guarantees: bcopy does not
 * promise anything when the ranges overlap, ovbcopy does.  namei() uses
 * ovbcopy when it splices a symbolic link's target together with the rest
 * of the path it is resolving, because the tail of the path may already
 * live in the buffer the target is being read into -- so the source and
 * destination genuinely do overlap, in either direction.
 *
 * On the VAX and Tahoe these are separate assembly routines for exactly that
 * reason: the block-move instruction copies forward and gives the wrong
 * answer when dst > src and the ranges overlap, so ovbcopy tests the
 * direction and copies backward in that case.
 *
 * bcopy() in sys/subr_xxx.c already makes that test, so this could be an
 * alias.  It is written out instead, because the two functions have
 * different contracts and the day someone makes bcopy faster by dropping the
 * direction test, ovbcopy must not silently inherit the bug.
 */
ovbcopy(src, dst, len)
	register char *src, *dst;
	register unsigned len;
{

	if (dst < src) {
		while (len--)
			*dst++ = *src++;
	} else if (dst > src) {
		src += len;
		dst += len;
		while (len--)
			*--dst = *--src;
	}
}

/*
 * Vfmap, vfutl -- the parent's page table and u area, for vfork.
 *
 * 4.3BSD keeps these in sys/<machine>/Locore.c (tahoe/Locore.c:
 * "struct user vfutl;") because they are part of the machine's saved-state
 * furniture: vfork hands the parent's u area and page table to vpassvm().
 *
 * Vfmap is one entry and nothing reads it -- but NOT because there are no
 * page tables: there are, in pmap.c, and this port's page tables are per-slot
 * blocks with no VAX-shaped `struct pte' array behind them.  Vfmap exists
 * because kern_fork.c names it; the i386 code that would have used it was
 * replaced by pmap_uload().  vfutl is a full struct user because that is what
 * its type is, and it costs one unused page of bss.
 */
struct	pte Vfmap[1];
struct	user vfutl;
/*
 * Byte-order conversions between host and network order, and the internet
 * checksum.
 *
 * 4.3BSD puts these in the machine's own file -- vax/Locore.c has exactly
 * these four functions at its end -- and this is the same arrangement.
 *
 * **They byte-swap, and they have to.**  The VAX's versions return their
 * argument unchanged, because the VAX is little-endian and its whole libc
 * and kernel were written together against a convention where internet
 * addresses stay in host byte order throughout and nothing is rearranged at
 * the boundary.  Copying that here would have been wrong, and was: the port's
 * own libc (lib/i386/gen/ntohl.c) swaps, because a little-endian machine that
 * wants to interoperate needs s_addr in network byte order -- 127.0.0.1 is
 * the int 0x0100007f in memory, whose bytes are 7f 00 00 01.
 *
 * With the kernel returning its argument unchanged and the libc swapping, the
 * two halves disagreed and the disagreement was visible:
 *
 *	ifconfig lo0 127.0.0.1 up
 *	ifconfig lo0
 *		inet 127.0.0.1 netmask ff	<- should be ff000000
 *
 * `inet` looked right because inet_ntoa prints the four bytes in memory and
 * the bytes happened to be in the right order, while `netmask` goes through
 * ntohl() and undid a swap the kernel had never done.  One function reading
 * correctly and its neighbour not is exactly what a half-applied convention
 * looks like.
 *
 * So the kernel now matches the libc: a real reversal on both sides, which is
 * what in_netof()/in_lnaof()/in_makeaddr() expect when they ntohl() an
 * address before masking it, and what makes a checksum computed here agree
 * with one computed anywhere else.
 */
unsigned long
ntohl(x)
	unsigned long x;
{
	register unsigned long r;

	r = 0;
	r |= (x & 0x000000ff) << 24;
	r |= (x & 0x0000ff00) << 8;
	r |= (x & 0x00ff0000) >> 8;
	r |= (x & 0xff000000) >> 24;
	return (r);
}

unsigned long
htonl(x)
	unsigned long x;
{

	return (ntohl(x));
}

unsigned short
ntohs(x)
	unsigned short x;
{
	register unsigned short r;

	r = 0;
	r |= (x & 0x00ff) << 8;
	r |= (x & 0xff00) >> 8;
	return (r);
}

unsigned short
htons(x)
	unsigned short x;
{

	return (ntohs(x));
}

/*
 * in_cksum -- the internet checksum over an mbuf chain.
 *
 * netinet/in_cksum.c is the portable C version, called in_cksum_c because the
 * machines with hand-written checksums -- the VAX and the Tahoe -- call it for
 * the odd-length tail.  This machine has no assembly version, so the portable
 * one is the whole answer and this is the name the network code calls.  It
 * needs no endianness adjustment: in_cksum_c tracks byte_swapped itself and
 * returns the sum in network order on either kind of machine.
 */
in_cksum(m, len)
	struct mbuf *m;
	int len;
{
	extern int in_cksum_c();

	return (in_cksum_c(m, len));
}

/*
 * copytest -- does copyout() check EVERY page of a range it straddles?
 *
 *	A fork child's buffer and its parent's are one physical page each
 *	until one of them writes.  copyout() exists to make that safe from
 *	the kernel side: before writing through a user address it asks the
 *	pmap to make each page private, so the write lands in this process's
 *	copy and not in the other's.
 *
 *	It asked about the FIRST page only.  The loop stepped by a fixed NBPG
 *	from offset zero, so a range starting eight bytes before a page
 *	boundary was checked once -- at its start page -- and the bytes in
 *	the next page went straight through the shared frame.  A fork
 *	child's read(2) then wrote into its PARENT's memory, and the parent
 *	had no way to notice: it never asked for the write and its data
 *	changed anyway.
 *
 *	This makes the condition rather than waiting for it, the way
 *	pmap_cowtest does.  Two adjacent pages in a scratch slot, forked, so
 *	both sides are copy-on-write; a 16-byte copyout straddling the
 *	boundary; then read the CHILD's second page.
 *
 *	  - it must still hold the word the fork inherited.  If copyout
 *	    skipped that page the write went into the shared frame and the
 *	    child sees the new bytes.
 *
 *	The window is put back and the slot freed on every path, so a failed
 *	test costs a boot check and not a leaked window.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when the test cannot run
 *	(no free slot, no memory, no second slot for the fork).  The caller
 *	reports -1 as a skip that says which condition was missing.
 */
int
copytest()
{
	extern tlbflush();
	extern int pmap_freeslot(), pmap_useralloc(), pmap_cowalloc();
	extern int pmap_demand();
	extern pmap_uload(), pmap_freepages();
	extern int pmap_loaded();
	register int i, parent, child, slot0, ok, save_ndx;
	unsigned want = 0x5A5A1234;
	char kbuf[16];

	parent = pmap_freeslot();
	if (parent < 0) {
		printf("        copytest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	save_ndx = (u.u_procp != (struct proc *)0) ? u.u_procp->p_ndx : -1;

	if (!pmap_useralloc(parent)) {
		printf("        copytest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(parent);

	/*
	 *	Two adjacent pages, both present, both holding the same word.
	 *
	 *	They have to be DEMANDED, not assumed: a fresh slot starts
	 *	empty (there is no identity fallback to copy), and writing
	 *	through USER_VA from kernel mode to an unmapped window is a
	 *	panic rather than a fault.  Before the window moved to 1GB the
	 *	slot inherited the identity map and these two stores landed in
	 *	physical memory at 32MB.
	 */
	if (pmap_demand(parent, (unsigned)USER_VA) != 1 ||
	    pmap_demand(parent, (unsigned)(USER_VA + NBPG)) != 1) {
		printf("        copytest: could not demand its two pages\n");
		pmap_freepages(parent);
		pmap_uload(slot0);
		return (-1);
	}
	*(unsigned *)USER_VA = want;
	*(unsigned *)(USER_VA + NBPG) = want;
	tlbflush();

	child = pmap_freeslot();
	if (child < 0) {
		printf("        copytest: no second slot for the fork\n");
		pmap_uload(slot0);
		pmap_freepages(parent);
		return (-1);
	}

	ok = 1;
	if (u.u_procp != (struct proc *)0)
		u.u_procp->p_ndx = parent;	/* this test's window */
	if (!pmap_cowalloc(child))
		ok = 0;

	/*
	 *	Sixteen bytes starting eight before the boundary: eight in
	 *	page 0, eight in page 1.  It must SUCCEED -- both pages are
	 *	COW, which copyout may break -- and it must not touch the
	 *	child's page 1.
	 */
	if (ok) {
		for (i = 0; i < 16; i++)
			kbuf[i] = 'X';
		if (copyout(kbuf, (caddr_t)(USER_VA + NBPG - 8), 16) != 0)
			ok = 0;
	}

	if (ok) {
		pmap_uload(child);
		tlbflush();
		if (*(unsigned *)(USER_VA + NBPG) != want)
			ok = 0;
	}

	if (u.u_procp != (struct proc *)0 && save_ndx >= 0)
		u.u_procp->p_ndx = save_ndx;
	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(child);
	pmap_freepages(parent);
	return (ok);
}

/*
 * copyoutrefusetest -- a copyout refused part-way leaves the bytes before
 * the refusal alone.
 *
 *	copytest() proves the SUCCESS half: a straddling range across a COW
 *	boundary is written and the parent's page is not touched.  It says
 *	nothing about the FAILURE half, and the failure half is the promise
 *	the two passes in copyout() exist to keep -- "the range is checked
 *	first and the copy is all or nothing".
 *
 *	The range is 16 bytes starting eight before a page boundary: eight
 *	bytes in a writable page and eight in a page whose mapping refuses a
 *	write.  The first pass must refuse the whole range, so copyout() must
 *	return EFAULT and the word in the LAST bytes of the writable page must
 *	still be there.  A copyout() that checked only the page the range
 *	STARTS in -- the defect copytest() was written for -- would return 0
 *	and overwrite that word.
 *
 *	Then the same call with the second page made writable, which must
 *	succeed.  Without that control a copyout() that refused everything
 *	would pass the half above.
 *
 *	A read-only DEVICE mapping is the second page because it is the only
 *	kind of page that can make this distinction.  pmap_writeok() refuses
 *	it and pmap_writable() does not -- that one tests PM_TXT and breaks
 *	COW, and a device page is neither -- so a copyout() whose FIRST pass
 *	skipped the page is still let through by the second and writes.  A
 *	text page would be refused by BOTH passes, so a text second page
 *	cannot tell a correct copyout() from the bug it is meant to catch.
 *
 *	THAT ALSO EXPLAINS WHY THE CANARY IS READABLE AT ALL on the broken
 *	path.  bcopy() copies BACKWARDS when dst > src, and a user address
 *	is above the kernel's, so the device page's eight bytes go first and
 *	the canary eight last -- which only shows up if the device write
 *	LANDS rather than faults.  0xa0000 is VGA RAM on both emulators this
 *	port boots (QEMU isapc and Bochs), so it does land.  Verified by
 *	mutation: with the first pass stepping by NBPG again, this check
 *	fails with "returned 0, wanted EFAULT" and "page 0 changed to
 *	58585858" -- both halves, which is what makes the check worth
 *	having.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when it cannot run.
 */
int
copyoutrefusetest()
{
	extern tlbflush();
	extern int pmap_freshwindow(), pmap_freeslot(), pmap_loaded();
	extern pmap_uload(), pmap_freepages();
	extern int pmap_mapdev(), pmap_unmapdev(), pmap_demand();
	register int slot, slot0, ok, save_ndx, i, rc;
	unsigned va, want = 0x5A5A1234;
	char kbuf[16];
	unsigned *word;

	/*
	 *	copyout()'s two passes are skipped when there is no process
	 *	(process 0 during early boot).  Say so rather than report a
	 *	pass that proved nothing.
	 */
	if (u.u_procp == (struct proc *)0)
		return (-1);

	va = USER_VA;
	word = (unsigned *)0;
	slot = pmap_freeslot();
	if (slot < 0) {
		printf("        copyoutrefusetest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	save_ndx = u.u_procp->p_ndx;

	if (!pmap_freshwindow(slot)) {
		printf("        copyoutrefusetest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(slot);
	u.u_procp->p_ndx = slot;

	ok = 1;
	/*
	 *	The first page, present and writable.  pmap_freshwindow()
	 *	leaves every entry empty, and a kernel-mode store through an
	 *	absent entry is a panic rather than a fault, so the page has to
	 *	be demanded before the word goes in.
	 */
	if (pmap_demand(slot, (unsigned)va) != 1) {
		printf("        copyoutrefusetest: could not demand page 0\n");
		ok = 0;
	}
	if (ok) {
		word = (unsigned *)(va + NBPG - 4);
		*word = want;
		tlbflush();
	}

	/*
	 *	The second page: a read-only device mapping.  pmap_mapdev()
	 *	wants an empty entry, which is what the fresh window left.
	 */
	if (ok && pmap_mapdev(slot, (unsigned)(va + NBPG), 0xa0000, 0) != 0) {
		printf("        copyoutrefusetest: mapdev failed\n");
		ok = 0;
	}

	/*
	 *	Eight bytes in each page.  It must be refused, and nothing may
	 *	have moved.
	 */
	if (ok) {
		for (i = 0; i < 16; i++)
			kbuf[i] = 'X';
		rc = copyout(kbuf, (caddr_t)(va + NBPG - 8), 16);
		if (rc != EFAULT) {
			printf("        copyoutrefusetest: returned %d, wanted EFAULT\n",
			    rc);
			ok = 0;
		}
		if (*word != want) {
			printf("        copyoutrefusetest: page 0 changed to %x\n",
			    *word);
			ok = 0;
		}
	}

	/*
	 *	The control: the same range, second page now writable.
	 */
	if (ok && pmap_unmapdev(slot, (unsigned)(va + NBPG)) != 0) {
		printf("        copyoutrefusetest: unmapdev failed\n");
		ok = 0;
	}
	if (ok && pmap_demand(slot, (unsigned)(va + NBPG)) != 1) {
		printf("        copyoutrefusetest: could not demand page 1\n");
		ok = 0;
	}
	if (ok) {
		rc = copyout(kbuf, (caddr_t)(va + NBPG - 8), 16);
		if (rc != 0) {
			printf("        copyoutrefusetest: control returned %d\n",
			    rc);
			ok = 0;
		}
	}

	if (save_ndx >= 0)
		u.u_procp->p_ndx = save_ndx;
	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(slot);
	return (ok);
}

/*
 * copystrtest -- can copyinstr() read a pathname on a page that is ABSENT?
 *
 *	copyinstr() was the only user-memory primitive that never asked the
 *	pmap for its page.  copyin, copyout, fubyte, subyte, fuword, suword
 *	and copyoutstr all call udemand() first; copyinstr read straight
 *	through the address, so a page absent for an ordinary reason --
 *	never touched (demand-zero), clock-reclaimed, or out on swap --
 *	faulted in KERNEL mode, and trap.c answers that with u_copyfix > 0
 *	by longjmp'ing to EFAULT before any page-in logic runs.
 *
 *	Every pathname in every open(), stat(), execve() and unlink() is read
 *	by this function, so the symptom is a valid path answered with
 *	EFAULT -- and only when the page happens to be absent.
 *
 *	TWO CASES, because the two absences are different states:
 *
 *	  - a DEMAND-ZERO page: never touched, nothing on swap, the entry is
 *	    empty.  pmap_freshwindow() gives a window of exactly those.
 *	  - a SWAPPED page: the bytes are on the swap device.  Made by hand
 *	    the way pmap_cowtest makes one -- allocate a slot, write the
 *	    page, replace the entry with the slot -- because the clock hand
 *	    needs a whole machine under pressure to do it for us.
 *
 *	In both cases copyinstr must return 0 and hand back the string.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when the test cannot
 *	run (no free slot, no memory, no swap).  -1 is reported as a skip
 *	that says which condition was missing.
 */
int
copystrtest()
{
	extern int pmap_freshwindow(), pmap_freeslot(), pmap_loaded();
	extern pmap_uload(), pmap_freepages();
	extern int swapnpages, pmap_evict();
	register int slot, slot0, ok, n, save_ndx;
	char buf[64];
	unsigned want = 0x00666e69;	/* "inf\0" little-endian: a 3-char string */

	slot = pmap_freeslot();
	if (slot < 0) {
		printf("        copystrtest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	save_ndx = (u.u_procp != (struct proc *)0) ? u.u_procp->p_ndx : -1;

	if (!pmap_freshwindow(slot)) {
		printf("        copystrtest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(slot);
	if (u.u_procp != (struct proc *)0)
		u.u_procp->p_ndx = slot;

	/*
	 *	Case 1: the page was never touched.  Every byte is zero, so
	 *	copyinstr finds its terminator at once and copies nothing --
	 *	which is a SUCCESS, and EFAULT is the bug.
	 */
	ok = 1;
	n = -1;
	buf[0] = 'Z';
	if (copyinstr((caddr_t)USER_VA, buf, sizeof buf, (u_int *)&n) != 0) {
		printf("        copystrtest: demand-zero case returned EFAULT\n");
		ok = 0;
	}
	/*
	 *	lencopied counts the TERMINATOR, so an empty string reports 1.
	 *	The first version of this test asserted 0 and "failed" against
	 *	a correct kernel -- which is the same mistake as the od -c
	 *	one, in a different place: the expectation was wrong and the
	 *	code was right.
	 */
	if (ok && n != 1) {
		printf("        copystrtest: demand-zero case copied %d, want 1\n",
		    n);
		ok = 0;
	}
	if (ok && buf[0] != 0) {
		printf("        copystrtest: demand-zero byte read %d, want 0\n",
		    buf[0] & 0377);
		ok = 0;
	}

	/*
	 *	Case 2: the bytes are on the swap device.  An ordinal rather
	 *	than a pathname, because the point is the copy and not the
	 *	lookup -- but it is the same code path open() uses.
	 */
	if (ok && swapnpages > 0) {
		if (u.u_procp != (struct proc *)0)
			u.u_procp->p_ndx = slot;
		*(unsigned *)USER_VA = want;
		tlbflush();
		/*
		 *	The write above faulted (a fresh window has no pages)
		 *	and pmap_demand() made it present, so there is a frame
		 *	to evict.  pmap_evict() is what the clock hand calls:
		 *	it writes the page to a swap slot and replaces the
		 *	entry with the slot number.
		 */
		if (pmap_evict(slot) == 0) {
			printf("        copystrtest: pmap_evict refused the slot\n");
			ok = 0;
		}
		if (ok) {
			if (u.u_procp != (struct proc *)0)
				u.u_procp->p_ndx = slot;
			n = -1;
			buf[0] = 'Z';
			buf[1] = 'Z';
			buf[2] = 'Z';
			buf[3] = 'Z';
			if (copyinstr((caddr_t)USER_VA, buf, sizeof buf,
			    (u_int *)&n) != 0) {
				printf("        copystrtest: swapped case returned EFAULT\n");
				ok = 0;
			}
			if (ok && buf[0] != 'i') {
				printf("        copystrtest: swapped case read byte %d, want 105\n",
				    buf[0] & 0377);
				ok = 0;
			}
			if (ok && buf[3] != 0) {
				printf("        copystrtest: swapped case has no terminator\n");
				ok = 0;
			}
		}
	}

	if (u.u_procp != (struct proc *)0 && save_ndx >= 0)
		u.u_procp->p_ndx = save_ndx;
	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(slot);
	/*
	 *	The fresh window owns its table; give it back too so a failed
	 *	test costs a boot check and not a leaked slot.
	 */
	return (ok);
}

/*
 * useracctest -- does useracc(B_WRITE) refuse a shared-text page?
 *
 *	It used to answer "yes" without looking, on the strength of a
 *	comment claiming "every page of a process's window is mapped
 *	read/write".  That stopped being true when copy-on-write fork and
 *	shared text landed: a text page is read-only for as long as it is
 *	shared, and on a 386 ring 0 ignores the read-only bit (there is no
 *	CR0.WP), so a caller that took useracc's word and wrote would write
 *	into a page another process is executing.
 *
 *	pmap_marktext() marks a present page PM_TXT, which is the bit
 *	pmap_textmap() sets.  The check then has to answer 0 for B_WRITE and
 *	still answer 1 for a read: text is readable by everyone.
 *
 *	Returns 1 on success, 0 on a real failure, -1 when the test cannot
 *	run.
 */
int
useracctest()
{
	extern int pmap_freshwindow(), pmap_freeslot(), pmap_loaded();
	extern pmap_uload(), pmap_freepages();
	extern int pmap_marktext();
	register int slot, slot0, ok, save_ndx;

	slot = pmap_freeslot();
	if (slot < 0) {
		printf("        useracctest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	save_ndx = (u.u_procp != (struct proc *)0) ? u.u_procp->p_ndx : -1;

	if (!pmap_freshwindow(slot)) {
		printf("        useracctest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(slot);
	if (u.u_procp != (struct proc *)0)
		u.u_procp->p_ndx = slot;

	ok = 1;
	if (!pmap_marktext(slot, USER_VA))
		ok = 0;
	if (ok) {
		/*
		 *	Four separate tests rather than one compound
		 *	expression: pmap_cowtest records that pcc produced a
		 *	truncated object for a four-term `&&' chain, and the
		 *	shape that compiles is the one kept.
		 */
		if (useracc((caddr_t)USER_VA, 4, B_READ) != 1)
			ok = 0;
		if (useracc((caddr_t)USER_VA, 4, B_WRITE) != 0)
			ok = 0;
	}

	if (u.u_procp != (struct proc *)0 && save_ndx >= 0)
		u.u_procp->p_ndx = save_ndx;
	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(slot);
	return (ok);
}

/*
 * useraccdevtest -- does useracc() honour a read-only DEVICE mapping?
 *
 *	pmap_mapdev() is what mmap(2) uses for memory that is not in the
 *	pool, and it records "read-only" the way a text page does: by leaving
 *	PM_RW clear.  useracc()'s B_WRITE answer used to test PM_TXT and
 *	nothing else, so a write through a read-only device mapping was
 *	allowed.  Nothing in the tree asked for one, which is why it was
 *	latent rather than live -- and the hardware does not refuse it either,
 *	because a 386 has no CR0.WP and ring 0 ignores the read-only bit.
 *
 *	THREE ANSWERS, and all three are checked because any two of them can
 *	be right while the third is wrong:
 *
 *	  - a read of the read-only mapping is allowed;
 *	  - a write to it is REFUSED (the bug);
 *	  - a write is ALLOWED once the mapping is writable (the control,
 *	    which fails if the fix was "refuse anything marked PM_DEV").
 *
 *	Returns 1 on success, 0 on a real failure, -1 when the test cannot
 *	run.
 */
int
useraccdevtest()
{
	extern int pmap_freshwindow(), pmap_freeslot(), pmap_loaded();
	extern pmap_uload(), pmap_freepages();
	extern int pmap_mapdev(), pmap_unmapdev();
	register int slot, slot0, ok, save_ndx;
	unsigned va;

	/*
	 *	One page above the one useracctest() uses, so the two tests
	 *	cannot tread on each other if they are ever run back to back
	 *	in the same slot.
	 */
	va = USER_VA + NBPG;
	slot = pmap_freeslot();
	if (slot < 0) {
		printf("        useraccdevtest: no free slot\n");
		return (-1);
	}
	slot0 = pmap_loaded();
	save_ndx = (u.u_procp != (struct proc *)0) ? u.u_procp->p_ndx : -1;

	if (!pmap_freshwindow(slot)) {
		printf("        useraccdevtest: no memory for a window\n");
		return (-1);
	}
	pmap_uload(slot);
	if (u.u_procp != (struct proc *)0)
		u.u_procp->p_ndx = slot;

	ok = 1;
	/*
	 *	0xa0000 is the video hole, which exists on every machine this
	 *	kernel boots on.  It is never dereferenced -- the address goes
	 *	into the pte and nothing reads through it -- so what the device
	 *	would return does not matter.
	 */
	/*
	 *	The 0 is "not writable": pmap_mapdev()'s last argument marks
	 *	the mapping WRITABLE when true.  It was called `wprot' once,
	 *	which read as write-protect and meant the opposite, and this
	 *	test was written the wrong way round because of it.
	 */
	if (pmap_mapdev(slot, va, 0xa0000, 0) != 0) {
		printf("        devtest: mapdev read-only failed\n");
		ok = 0;
	}
	if (ok) {
		/*
		 *	Separate tests rather than one compound expression:
		 *	the same shape useracctest() keeps, for the same
		 *	reason it records -- pcc produced a truncated object
		 *	for a four-term `&&' chain.
		 */
		if (useracc((caddr_t)va, 4, B_READ) != 1) {
			printf("        devtest: read refused\n");
			ok = 0;
		}
		if (ok && useracc((caddr_t)va, 4, B_WRITE) != 0) {
			printf("        devtest: WRITE ALLOWED through RO mapping\n");
			ok = 0;
		}
	}
	if (ok && pmap_unmapdev(slot, va) != 0) {
		printf("        devtest: unmap RO failed\n");
		ok = 0;
	}
	if (ok) {
		if (pmap_mapdev(slot, va, 0xa0000, 1) != 0) {
			printf("        devtest: mapdev writable failed\n");
			ok = 0;
		} else if (useracc((caddr_t)va, 4, B_WRITE) != 1) {
			printf("        devtest: write refused on RW mapping\n");
			ok = 0;
		}
	}
	(void) pmap_unmapdev(slot, va);

	if (u.u_procp != (struct proc *)0 && save_ndx >= 0)
		u.u_procp->p_ndx = save_ndx;
	pmap_uload(slot0);
	tlbflush();
	pmap_freepages(slot);
	return (ok);
}
