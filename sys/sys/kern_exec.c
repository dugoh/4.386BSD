/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)kern_exec.c	7.7 (Berkeley) 6/5/88
 */

/*
 * exec -- replace a process's image.
 *
 * This is the port's version of 4.3BSD's sys/kern_exec.c.  The structure is
 * upstream's -- execv() drops the environment and calls execve(), the header
 * is read with rdwri(), the magic is switched on, and the arguments are
 * collected before anything is committed -- but the machine-dependent half
 * cannot be:
 *
 *	upstream				here
 *	demand paging			no paging of user code: the image is
 *					copied whole into the process's
 *					window, using the pages
 *					pmap_useralloc() already gave it
 *	xalloc()/text segments		none: one window, so text and data
 *					are laid end to end
 *	swap space for the arguments	a kernel buffer (execargs)
 *	read-only text, shared, COW	none: the window is writable, so
 *					NMAGIC loads as if it were OMAGIC
 *
 * What that costs is worth stating: a program cannot exceed USER_SZ, text is
 * not protected between processes, and there is no copy-on-write.  What it
 * keeps is upstream's interface and its checks -- the permission tests, the
 * magic switch, the size limits, and the argument layout crt0 expects.
 *
 * The image is linked at USRTEXT.  A program linked anywhere else is refused
 * rather than jumped into, because without relocation its absolute addresses
 * would not mean what the linker thought.
 */

/*
 * The VAX half of execve() below is 4.3BSD's, and its getxfile() flushes
 * the TLB with TBIA and reads SBR/PCB through mtpr() -- all from
 * machine/mtpr.h, which 4.3BSD's kern_exec.c includes.  This machine's
 * half maps through pmap.c and needs none of them, so they were dropped
 * with the code that used them.
 */
#if defined(vax) || defined(tahoe)
#include <machine/reg.h>
#include <machine/pte.h>
#include <machine/psl.h>
#include <machine/mtpr.h>
#include "map.h"		/* argmap, which getxfile allocates from */
#include "vm.h"		/* dptopte/dptov, which getxfile maps through */
#endif

#include "param.h"
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "kernel.h"
#include "proc.h"
#include "buf.h"
#include "inode.h"
#include "file.h"
#include "uio.h"
#include "signal.h"
#include "acct.h"		/* AFORK, for the u_comm bookkeeping */
#include "exec.h"
#include "text.h"	/* struct text: exec_load names data pages through it */
#include "errno.h"
#include <machine/vmparam.h>	/* USRTEXT, USRSTACK, USER_SZ */
#include <machine/psl.h>	/* PSL_I, the flags a user process runs with */

struct execa {
	char	*fname;
	char	**argp;
	char	**envp;
};

/*
 * The arguments, in kernel memory.
 *
 * 4.3BSD parks them in a scratch file in the argdev swap area, because on
 * that machine there is a moment when the old image has gone and the new one
 * is not yet loaded.  This port never has that moment -- nothing is destroyed
 * until the new image is in place -- so a buffer is enough, and rather less
 * machinery than a swap area that does not exist.
 */
static char	execargs[NCARGS];

/*
 *	The #! line, and the interpreter it names.
 *
 *	4.3BSD's `indir' case reads the line after `#!' from the script,
 *	splits it into a path and one optional argument, and re-executes the
 *	path with the script name and the caller's arguments after it.  This
 *	port had no #! at all, so `execv' of a shell script failed with
 *	ENOEXEC -- which is why /usr/x86/ld, a two-line /bin/sh script, could
 *	not be run and cc printed "Can't find /usr/x86/ld" about a file that
 *	was plainly there.
 */
static char	indirpath[MAXPATHLEN];
static char	indirline[MAXPATHLEN];
static char	indirarg[MAXPATHLEN];
/*
 *	MAXVEC -- how many ARGUMENTS an exec will accept.
 *
 *	4.3BSD has no such limit.  Its only bound is NCARGS, the 20 KB
 *	argument area, and argv is copied straight onto the new stack as it
 *	is walked -- there is no per-argument table, so a thousand short
 *	arguments are fine and one enormous one is not.
 *
 *	This port's exec builds offset tables instead, so it needs a ceiling
 *	-- and 64 was far too low.  Measured on the installed i386 system
 *	building its own libc:
 *
 *		sh: /bin/ls: arg list too long
 *		lorder: /bin/nm: arg list too long
 *		libc.a:      105 objects collected
 *
 *	`ls i386/sys/*.o' names 122 files and `ar cr libc.a <308 names>'
 *	names 310; both were refused, so 202 objects were built and never
 *	archived, and the FAILED archive step still printed "archive made".
 *	A C library that is a third empty is not a C library.
 *
 *	1024 is a ceiling chosen against that measurement -- three times what
 *	this port's own build needs -- and it is still a ceiling, not the
 *	limit: the 20 KB of NCARGS remains the real bound, and an exec that
 *	runs out of MAXVEC first returns E2BIG, which is what 4.3BSD returns
 *	when the argument area overflows.  The tables are static because
 *	execargs already is: this exec is not reentrant, by the same design.
 */
#define	MAXVEC	1024		/* pointers in one vector; NCARGS bounds the bytes */

/*
 * Where the syscall return path finds the frame to return to instead of the
 * one it entered through.  Set here, consumed by syscall_entry in locore.s,
 * which is the only code that can reach the iret's operands.
 */
int	exec_pending;
int	exec_eip;
int	exec_usp;
int	exec_eflags;

/*
 * The flags a user process runs with: interrupts enabled, and bit 1 set
 * because the processor requires it.  0x202 is what the kernel's own ring-3
 * entry uses, and the boot log shows the same value arriving in the trap
 * frame.
 */
#if defined(i386)
#define	USER_EFLAGS	(PSL_I | 0x2)
#endif

extern	int access();		/* ufs_fio.c */
extern	exec_onevec(), exec_load(), exec_stack();

execv()
{

	((struct execa *)u.u_ap)->envp = NULL;
	execve();
}


/*
 * execve -- replace this process's image.  BOTH HALVES.
 *
 *	The port's execve() is 707 lines: it reads the header, maps the
 *	segments through pmap.c and builds the argument area itself, using the
 *	three helpers above (exec_onevec, exec_load, exec_stack).  4.3BSD does
 *	the same work between execve() and getxfile(), mapping through the
 *	VAX's pte arrays.  Both of 4.3BSD's are in the release, so both go in
 *	the #else branch verbatim.
 *
 *	This is the largest single divergence in the tree after init_main.c,
 *	and it is the shape 3.8 proved: the machine chooses, and the VAX half
 *	is Berkeley's text character for character rather than a rewrite that
 *	happens to compile.
 */
#if defined(i386)
execve()
{
	register struct execa *uap = (struct execa *)u.u_ap;
	register struct inode *ip;
	register struct nameidata *ndp = &u.u_nd;
	struct exec hdr;
	int resid;
	int indir, argsdone;
	long isize, total;
	/*
	 *	Static, not automatic: 1024 longs each is 4 KB, and two of
	 *	those on a kernel stack that has to hold the fault frame, the
	 *	I/O buffers and the load would be a stack overflow rather than
	 *	an argument limit.  execargs above is static for the same
	 *	reason, and for the same reason this is safe -- exec does not
	 *	re-enter.
	 */
	static long argoff[MAXVEC], envoff[MAXVEC];
	int na, ne, argbytes;
	/*
	 *	The credentials the new image will run as.  4.3BSD decides them
	 *	from the inode before any of the load happens, so a failure
	 *	further down leaves the process as it was -- and so the `#!'
	 *	case can throw them away and start again, which is the rule
	 *	that stops a setuid script from being a privilege escalation.
	 */
	uid_t uid;
	gid_t gid;

	indir = 0;
	argsdone = 0;
	uid = u.u_uid;
	gid = u.u_gid;

retry:
	ndp->ni_nameiop = LOOKUP | FOLLOW;
	ndp->ni_segflg = indir ? UIO_SYSSPACE : UIO_USERSPACE;
	ndp->ni_dirp = indir ? (caddr_t)indirpath : uap->fname;
	if ((ip = namei(ndp)) == NULL)
		return;

	/*
	 *	The set-ID bits, read once from the file that is being run.
	 *
	 *	Only on the FIRST pass: on the retry that follows a `#!' the
	 *	caller's own ids are what apply, and #4 below has already put
	 *	them back.
	 */
	if (!indir) {
		uid = u.u_uid;
		gid = u.u_gid;
		if (ip->i_mode & ISUID)
			uid = ip->i_uid;
		if (ip->i_mode & ISGID)
			gid = ip->i_gid;
	}

	/*
	 * The permission tests, in upstream's order and with its reasons.
	 * access() walks the execute bits for the real uid and gid; the IFMT
	 * test refuses a directory or a device; and the IEXEC test is
	 * upstream's second guard, for a file executable by nobody at all.
	 */
	if (access(ip, IEXEC))
		goto bad;
	if ((ip->i_mode & IFMT) != IFREG ||
	    (ip->i_mode & (IEXEC|(IEXEC>>3)|(IEXEC>>6))) == 0) {
		u.u_error = EACCES;
		goto bad;
	}

	/*
	 * The header, through the path a read(2) takes, so a hole or a short
	 * file is reported rather than leaving fields the loader believes.
	 */
	u.u_error = rdwri(UIO_READ, ip, (caddr_t)&hdr, sizeof (hdr),
	    (off_t)0, UIO_SYSSPACE, &resid);
	if (u.u_error)
		goto bad;
	if (resid != 0) {
		u.u_error = ENOEXEC;
		goto bad;
	}

	/*
	 *	`#!' -- run the interpreter, with this file as its argument.
	 *
	 *	The check has to come before the magic switch: a script's first
	 *	four bytes are `#!in', which is not a valid a_magic and falls
	 *	through to ENOEXEC today.
	 */
	if (!indir && ((char *)&hdr)[0] == '#' && ((char *)&hdr)[1] == '!') {
		register char *pp, *qq;
		int n;

		u.u_error = rdwri(UIO_READ, ip, (caddr_t)indirline,
		    (int)(sizeof (indirline) - 1), (off_t)2, UIO_SYSSPACE,
		    &resid);
		if (u.u_error)
			goto bad;
		/*
		 *	A short read is normal: the line may be the whole file,
		 *	or the file may end before the buffer does.  resid is
		 *	what was NOT read, so the text ends at that offset.
		 */
		n = (int)(sizeof (indirline) - 1) - resid;
		if (n < 0)
			n = 0;
		indirline[n] = 0;

		for (pp = indirline; *pp == ' ' || *pp == '\t'; pp++)
			;
		for (qq = indirpath;
		    *pp && *pp != ' ' && *pp != '\t' && *pp != '\n' &&
		    qq < &indirpath[sizeof (indirpath) - 1]; )
			*qq++ = *pp++;
		*qq = 0;
		if (indirpath[0] == 0) {
			u.u_error = ENOEXEC;
			goto bad;
		}
		for (; *pp == ' ' || *pp == '\t'; pp++)
			;
		for (qq = indirarg;
		    *pp && *pp != ' ' && *pp != '\t' && *pp != '\n' &&
		    qq < &indirarg[sizeof (indirarg) - 1]; )
			*qq++ = *pp++;
		*qq = 0;

		/*
		 *	Build the interpreter's argv:
		 *
		 *		interp  [arg]  script  caller's argv[1..]
		 *
		 *	The prefix goes in first because execargs is filled
		 *	from offset 0 upward; the caller's vector is then
		 *	marshalled after it and its argv[0] dropped, since the
		 *	script name replaces it.
		 */
		argbytes = 0;
		na = 0;
		argoff[na] = 0;
		for (qq = indirpath; *qq; )
			execargs[argbytes++] = *qq++;
		execargs[argbytes++] = 0;
		na++;
		if (indirarg[0] != 0) {
			argoff[na] = argbytes;
			for (qq = indirarg; *qq; )
				execargs[argbytes++] = *qq++;
			execargs[argbytes++] = 0;
			na++;
		}
		argoff[na] = argbytes;
		{
			unsigned len;

			u.u_error = copyinstr((caddr_t)uap->fname,
			    execargs + argbytes,
			    (u_int)(NCARGS - argbytes), &len);
			if (u.u_error)
				goto bad;
			argbytes += (int)len;
			na++;
		}

		ne = 0;
		u.u_error = exec_onevec(uap->argp + 1, &argoff[na],
		    MAXVEC - na, &n, execargs, &argbytes);
		if (u.u_error)
			goto bad;
		/*
		 *	argv[1..] only: the script name took argv[0]'s place.
		 *	An empty vector leaves n == 0.
		 */
		na += n;
		u.u_error = exec_onevec(uap->envp, envoff, MAXVEC, &ne,
		    execargs, &argbytes);
		if (u.u_error)
			goto bad;
		argsdone = 1;
		indir = 1;
		/*
		 *	A shell script CANNOT be setuid, and this is the line
		 *	that makes that true.  4.3BSD's comment here reads
		 *	"shell scripts can't be setuid", and the reason is not
		 *	formality: the interpreter is exec'd with the caller's
		 *	argv, so if the script's bits were honoured any user
		 *	who could write in a 4755 directory could run arbitrary
		 *	code as root by naming a 4755 script.
		 */
		uid = u.u_uid;
		gid = u.u_gid;
		iput(ip);
		goto retry;
	}

	switch ((int)hdr.a_magic) {

	case OMAGIC:
		/* Text and data are one writable segment. */
		hdr.a_data += hdr.a_text;
		hdr.a_text = 0;
		break;

	case NMAGIC:
	case ZMAGIC:
		if (hdr.a_text == 0) {
			u.u_error = ENOEXEC;
			goto bad;
		}
		/*
		 * A ZMAGIC file's text is page-demand loaded: named at exec
		 * and read on the first touch (see `pagi' below).  NMAGIC is
		 * read in.  Both give the program the same thing; the
		 * difference is when the text is read and who shares it.
		 */
		break;

	default:
		/*
		 * A "#!" script needs its interpreter prepended to the
		 * argument list, and there is no /bin/sh to name yet.  Saying
		 * so beats ENOEXEC for a file that is plainly valid.
		 */
		u.u_error = ENOEXEC;
		goto bad;
	}

	isize = (long)hdr.a_text + (long)hdr.a_data;
	total = isize + (long)hdr.a_bss;

	/*
	 * The image has to fit the window with room for the arguments above
	 * it.  Upstream compares against MAXTSIZ and MAXDSIZ; both are
	 * USER_SZ here, so the test is that the image plus a full argument
	 * area fits.
	 */
	/*
	 *	USER_SZ is this machine's window.  4.3BSD limits an image with
	 *	MAXTSIZ + MAXDSIZ, checked in chksize() (vax/vm_machdep.c, in
	 *	this tree); this port replaced that call with one comparison
	 *	against its own window.  So the test here is i386's, and a VAX
	 *	build compiles no size check at all until execve() gets its
	 *	4.3BSD half -- which is the remaining work on this file, noted
	 *	rather than papered over with a plausible-looking else.
	 */
#if defined(i386)
	if (isize < 0 || total < 0 || total > (long)USER_SZ - NCARGS) {
		u.u_error = ENOMEM;
		goto bad;
	}
#endif

	/*
	 * Without relocation a program linked anywhere but USRTEXT cannot be
	 * loaded: its absolute addresses refer to the address the linker
	 * chose.  Refusing here is the point -- the alternative is to jump
	 * somewhere that does not mean what the linker thought and spend a
	 * session debugging the crash.
	 */
	if (hdr.a_entry < (unsigned long)USRTEXT ||
	    hdr.a_entry >= (unsigned long)USRTEXT + (unsigned long)isize) {
		u.u_error = ENOEXEC;
		goto bad;
	}

	/*
	 * Collect the arguments before anything is committed: a bad pointer
	 * in argv must leave the caller's image intact, and upstream goes to
	 * the same trouble for the same reason.
	 */
	if (!argsdone) {
		argbytes = 0;
		u.u_error = exec_onevec(uap->argp, argoff, MAXVEC, &na,
		    execargs, &argbytes);
		if (u.u_error)
			goto bad;
		u.u_error = exec_onevec(uap->envp, envoff, MAXVEC, &ne,
		    execargs, &argbytes);
		if (u.u_error)
			goto bad;
	}

	/*
	 *	A fresh address space for the new image.  exec reuses the
	 *	process's page table -- it is still this process -- but throws
	 *	away every page, so the old program's memory is gone and the
	 *	new one's is made only where it is written.
	 */
	{
		extern pmap_resetwindow();
		extern vgetvm();
		extern xfree(), xalloc(), vinifod();
		int pagi;

		/*
		 *	Is this image page-demand loaded, so that xalloc()
		 *	NAMES the text (vinifod) instead of reading it (xfill)?
		 *
		 *	4.3BSD asks the same question of the magic number, but
		 *	answers it for ZMAGIC only:
		 *
		 *		if (ep->a_magic == 0413)
		 *			pagi = SPAGI;
		 *
		 *	and the reason is the VAX's pagein(): it reads a text page
		 *	by BLOCK, computed as bfirst + k*CLSIZE, so the file's
		 *	text must start on a page boundary or the blocks and the
		 *	pages stop agreeing.
		 *
		 *	THIS PORT DIFFERS, deliberately, and there are two
		 *	reasons.  The fault path here reads by explicit FILE
		 *	OFFSET (textreadpage() -> rdwri()), which handles any
		 *	alignment through bmap(), so the constraint does not
		 *	apply; and this port's cc links NMAGIC (`ld -n', pure
		 *	text), so a ZMAGIC-only rule would make the whole
		 *	mechanism unreachable -- text would be read eagerly at
		 *	exec for every program on the machine, exactly as
		 *	before.  Worth knowing that upstream's own cc produces
		 *	OMAGIC by default, so ZMAGIC is rare there too.
		 *
		 *	NMAGIC is safe for the same reason ZMAGIC is: the text
		 *	is read-only and shared, and its last page ends before
		 *	roundup(a_text), where data begins.
		 *
		 *	OMAGIC never arrives here with text: exec folds it into
		 *	data (a_text becomes 0) and xalloc() returns early.
		 */
		pagi = (hdr.a_magic == ZMAGIC || hdr.a_magic == NMAGIC)
		    ? SPAGI : 0;
		u.u_procp->p_flag |= pagi;

		/*
		 *	The old image's text segment goes first, which is what
		 *	upstream's vrelvm() does at this point in exec.  Without
		 *	it every exec leaked a reference: x_count would climb by
		 *	one per program run and the text table would fill up
		 *	with segments nothing was using.
		 *
		 *	Its pages are released by pmap_resetwindow() just
		 *	below, so this is the segment bookkeeping only.
		 */
		/*
		 *	A VFORK CHILD IS STILL HOLDING ITS PARENT'S ADDRESS
		 *	SPACE, and the parent is asleep waiting for it.
		 *
		 *	4.3BSD's handshake, at this point in exec and not
		 *	earlier: "at this point, committed to the new image".
		 *	The child clears SVFORK, wakes the parent, and waits
		 *	for SVFDONE, which the parent sets once it has taken
		 *	the resources back.  Without this a vfork child that
		 *	execs leaves the parent asleep until the exec'd
		 *	program finishes -- so `cc', which runs every stage
		 *	under vfork(), would serialise its pipeline instead of
		 *	overlapping it.
		 *
		 *	The second half matters as much as the first.  A vfork
		 *	child's slot is W_SHARED: it is pointing at the
		 *	PARENT's page table.  pmap_resetwindow() returns at
		 *	once for a slot it does not own, so the old code left
		 *	the child mapping the parent's memory and then loaded
		 *	the new image straight into it.  pmap_freepages()
		 *	knows the difference -- it drops a shared reference
		 *	without touching the table -- and the child then takes
		 *	a window of its own.
		 */
		if (u.u_procp->p_flag & SVFORK) {
			extern void pmap_freepages();
			extern int pmap_freshwindow();

			u.u_procp->p_flag &= ~SVFORK;
			wakeup((caddr_t)u.u_procp);
			while ((u.u_procp->p_flag & SVFDONE) == 0)
				sleep((caddr_t)u.u_procp, PZERO - 1);
			u.u_procp->p_flag &= ~SVFDONE;

			/*
			 *	pmap_freshwindow() drops a W_SHARED reference
			 *	itself -- it must not zero a table it does not
			 *	own -- so there is nothing to free first.
			 *
			 *	pmap_uload() is NOT optional.  The page
			 *	directory still points at the PARENT's table,
			 *	and exec_stack() writes the argument area
			 *	through USER_VA: without this the child would
			 *	build its new stack in the parent's memory.
			 *	Measured the expensive way -- the first
			 *	version omitted it and `cc', which runs every
			 *	stage under vfork, stopped producing output.
			 */
			{
				extern void pmap_uload();
				register int ndx = u.u_procp->p_ndx;

				/*
				 *	pmap_freshwindow, NOT pmap_useralloc:
				 *	the latter is the fork routine and
				 *	copies the parent's whole window into
				 *	this slot, which is how a shell's
				 *	text pages came to be mapped at an
				 *	address this program then used for
				 *	its heap.  See pmap_freshwindow's
				 *	note for the measurement.
				 */
				if (!pmap_freshwindow(ndx)) {
					u.u_error = ENOMEM;
					goto bad;
				}
				pmap_uload(ndx);
			}
		} else {
			xfree(u.u_procp);
			pmap_resetwindow(u.u_procp->p_ndx);
		}
		/*
		 *	And the sizes, which nothing used to set.  exec is the
		 *	one place a process acquires a segment size it did not
		 *	inherit, and until vgetvm() was called here p_tsize,
		 *	p_dsize and p_ssize were whatever the PARENT had --
		 *	fork copies them, exec never set them -- so ps(1)
		 *	reported another program's sizes for every program the
		 *	shell ran.
		 *
		 *	Clause order matters: the window is reset first, so the
		 *	old image's pages are gone before the new sizes claim
		 *	them.
		 */
		/*
		 *	RESERVE SWAP FOR THE NEW IMAGE, which is 4.3BSD's other
		 *	swpexpand() caller (upstream reserves at exec as well as
		 *	at fork).  Without it, reserving only at fork means the
		 *	first big program after boot can still discover the
		 *	shortage the hard way -- as a swkill under pressure,
		 *	rather than as an exec that returns ENOMEM.
		 *
		 *	THE OLD COMMITMENT HAS TO BE SAVED FIRST.  vgetvm()
		 *	overwrites u_dsize/u_ssize with the new image's sizes,
		 *	and swpexpand() computes the delta against what the dmaps
		 *	say the process already holds -- so the dmaps have to be
		 *	filled with the OLD figures before the call, or the delta
		 *	is computed against the new ones, comes out zero, and
		 *	nothing is ever reserved.  That is exactly the kind of
		 *	error that looks like working code, which is why the
		 *	figures are taken before the overwrite.
		 */
		{
			extern int swpexpand();
			swblk_t oldd, olds;

			oldd = (swblk_t)u.u_dsize;
			olds = (swblk_t)u.u_ssize;

			vgetvm((size_t)btoc((unsigned)hdr.a_text),
			    (size_t)btoc((unsigned)(hdr.a_data + hdr.a_bss)),
			    (size_t)btoc((unsigned)USRSTACK -
			    ((unsigned)USRTEXT + (unsigned)total)));

			u.u_cdmap = zdmap;
			u.u_csmap = zdmap;
			u.u_cdmap.dm_alloc = oldd;
			u.u_csmap.dm_alloc = olds;
			if (swpexpand(u.u_dsize, u.u_ssize,
			    &u.u_cdmap, &u.u_csmap) == 0)
				goto bad;
		}

		/*
		 *	And the text segment, through xalloc() -- 4.3BSD's
		 *	entry point.  It finds the segment if any process is
		 *	already running this binary, links this process to it,
		 *	and maps the pages into this window; only a page the
		 *	table has never seen is read from the file.
		 *
		 *	Before this, exec mapped text pages directly through
		 *	pmap_textmap() and never created a struct text at all,
		 *	so p_textp and the whole segment mechanism were dead
		 *	code.  Now the segment is the authority for the text's
		 *	identity, and pmap.c holds the frames.
		 */
		if (xalloc(ip, &hdr, pagi) < 0) {
			if (u.u_error == 0)
				u.u_error = ENOMEM;
			goto bad;
		}
		/*
		 *	And, for a page-demand image, name the text pages
		 *	WITHOUT reading them: 4.3BSD's vinifod(), called where
		 *	upstream's getxfile() calls it.  Each pte becomes a
		 *	fill-on-demand entry, and the first instruction fetch
		 *	reads the file.  A program that is exec'd and never run
		 *	costs no text reads at all, and one that runs only its
		 *	first page costs one page.
		 *
		 *	This is what `pagi' is for.  With it zero -- OMAGIC and
		 *	NMAGIC images -- xalloc() reads the text eagerly through
		 *	xfill(), which is the old behaviour and still correct.
		 */
		if (pagi != 0 && u.u_procp->p_textp != NULL &&
		    vinifod(u.u_procp->p_textp, &hdr) < 0) {
			u.u_error = ENOMEM;
			goto bad;
		}
	}

	u.u_error = exec_load(ip, &hdr, isize, total);
	if (u.u_error)
		goto bad;

	/*
	 * From here on the image is the new one and there is no going back:
	 * upstream says the same by never returning on success.
	 */
	iput(ip);

	/*
	 * Remember the file name, as 4.3BSD does here --
	 *
	 *	u.u_acflag &= ~AFORK;
	 *	if (indir)
	 *		bcopy(cfname, u.u_comm, MAXCOMLEN);
	 *	else {
	 *		if (ndp->ni_dent.d_namlen > MAXCOMLEN)
	 *			ndp->ni_dent.d_namlen = MAXCOMLEN;
	 *		bcopy(ndp->ni_dent.d_name, u.u_comm,
	 *		    ndp->ni_dent.d_namlen + 1);
	 *	}
	 *
	 *	It is what `ps' prints and what the accounting record carries,
	 *	and this port declared u_comm, copied it into acct(5) records,
	 *	and never once wrote it: every process had an empty name.  A
	 *	trap report that says "pid 16 () killed" is the visible half of
	 *	that; the accounting half is a log with no program names in it.
	 *
	 *	Upstream's `indir' case is a shebang: the name comes from the
	 *	interpreter.  There is no #! support here, so ni_dent is
	 *	always the name that was exec'd.
	 */
	u.u_acflag &= ~AFORK;
	{
		register int nl;

		nl = ndp->ni_dent.d_namlen;
		if (nl > MAXCOMLEN)
			nl = MAXCOMLEN;
		bcopy((caddr_t)ndp->ni_dent.d_name, (caddr_t)u.u_comm,
		    (u_int)(nl + 1));
		u.u_comm[nl] = 0;
	}

	/*
	 * The new image did not ask for the old image's signal handling.
	 *
	 * A caught signal goes back to its default because the handler's
	 * address belonged to the program that has just been replaced; a
	 * signal the old program ignored stays ignored, which is upstream's
	 * rule and the reason SIG_IGN is not in this reset.
	 *
	 * Leaving them alone is not a theoretical error.  fsck was exec'd
	 * with the catch bit for SIGSEGV still set from the process it
	 * replaced, so its first null-pointer fault went looking for a
	 * handler that did not exist, and the faulting instruction was
	 * resumed instead of the process being killed -- forever.
	 */
	{
		register struct proc *p = u.u_procp;
		register int i;

		for (i = 1; i < NSIG; i++)
			u.u_signal[i] = SIG_DFL;
		/*
		 *	And the delivery scratch: the image that had a handler
		 *	in flight is gone, so nothing is expected back.  Without
		 *	this, exec from inside a handler leaves sig_inflight set
		 *	and the new program's first sigreturn restores the old
		 *	program's frame.
		 */
		{
			extern void sigstate_clear(), sigstate_in();

			sigstate_clear(&u);
			sigstate_in();	/* and the globals locore reads */
		}
		p->p_sigcatch = 0;
		p->p_sigmask = 0;
		p->p_cursig = 0;
		/*
		 * And the signal stack, which is a pointer into the image
		 * that has just been replaced.
		 *
		 *	4.3BSD clears all three here (kern_exec.c:337, with the
		 *	comment "Reset stack state to the user stack"):
		 *
		 *		u.u_onstack = 0;
		 *		u.u_sigsp = 0;
		 *		u.u_sigonstack = 0;
		 *
		 *	Leaving u_sigsp set is worse than leaving a handler
		 *	address set: sendsig() would build a frame at an address
		 *	the new program never mapped, and copyout to it would
		 *	fail -- which sendsig() treats as "kill the process".
		 *	So a program that set a sigstack and then exec'd would
		 *	die on the first marked signal with no explanation.
		 */
		u.u_onstack = 0;
		u.u_sigsp = 0;
		u.u_sigonstack = 0;
	}

	/*
	 *	The stack the argument area goes on.  exec_stack writes down
	 *	from USRSTACK, so the pages it will touch are the ones just
	 *	below the top; make them first for the same reason the text
	 *	and data pages were made -- a kernel write to an absent page
	 *	is a panic, not a fault.  The rest of the stack stays lazy and
	 *	arrives as the program pushes.
	 */
	{
		extern int pmap_demand();
		int ndx = u.u_procp->p_ndx;
		long need = (long)argbytes + (long)(na + ne + 2) * 4 + 32;
		long off;

		for (off = 0; off < need; off += NBPG)
			if (!pmap_demand(ndx,
			    (unsigned)(USRSTACK - 1 - off)))
				break;
	}

	/*
	 *	And the identity the new image runs as.
	 *
	 *	This is what makes setuid programs work at all: passwd(1) is
	 *	installed 4755 and calls getuid(), relying entirely on being
	 *	euid-root here.  Until this existed, every setuid program on
	 *	the machine ran as whoever invoked it.
	 *
	 *	A TRACED process does not get the transition -- 4.3BSD's
	 *	`if ((u.u_procp->p_flag&STRC)==0)' -- because a debugger
	 *	driving a setuid binary must be able to see what it is doing,
	 *	and giving the debuggee root would hand the debugger root by
	 *	proxy.  Instead the debuggee stops with SIGTRAP so the
	 *	debugger learns the transition was skipped.  That is item 3 of
	 *	this goal, and it lives here because it is the same decision.
	 */
	if ((u.u_procp->p_flag & STRC) == 0) {
		u.u_uid = uid;
		u.u_procp->p_uid = uid;
		u.u_gid = gid;
	} else
		psignal(u.u_procp, SIGTRAP);

	/*
	 *	Past the commit point, so the FPU reset belongs to the image
	 *	that actually ran.  A failure above leaves the old process
	 *	with its own floating point untouched.
	 */
	{
		extern void fpu_exec();

		fpu_exec();
	}

	exec_stack(argoff, na, envoff, ne, (int)hdr.a_entry,
	    &exec_eip, &exec_usp);
	/*
	 *	USER_EFLAGS is this machine's: PSL_I is the i386's
	 *	interrupt-enable bit and the VAX's psl.h has no such name, so
	 *	the whole resume-state record is i386's and a VAX build does
	 *	not compile it.  The VAX's exec sets its own pcb in
	 *	vax/machdep.c, which is where 4.3BSD does it.
	 */
#if defined(i386)
	exec_eflags = USER_EFLAGS;
	exec_pending = 1;
#endif
	/*
	 *	THE PCB IS BROUGHT UP TO DATE AS WELL AS THE FRAME.
	 *
	 *	exec_pending rewrites the iret frame in locore.s, and that is
	 *	what the return to user mode uses -- but the pcb is what a
	 *	DEBUGGER reads, and what it resumes from.  It still held the
	 *	OLD image's pc, written by saveuframe() at syscall entry and
	 *	never updated since.
	 *
	 *	So a traced exec stopped with SIGTRAP, as it must (kern_sig.c),
	 *	and the debugger then continued to the address the pcb named --
	 *	which was the old image's instruction after its int $0x80.
	 *	Measured: adb's `:r' of a program under a plain `:c' took a
	 *	memory fault at once, with no breakpoint involved at all.
	 *
	 *	Two representations of the resume state that can disagree is
	 *	the same hazard as the signal and ptrace scratch; this is the
	 *	third place it has appeared, so it is fixed at the point the
	 *	state is created rather than at the reader.
	 */
	/*
	 *	These three are this machine's.  4.3BSD has no equivalent here
	 *	-- its resume state is the VAX's in vax/machdep.c, which sets
	 *	the pcb itself -- so there is nothing to write in the VAX
	 *	branch, and nothing is invented for one.  Under a VAX build the
	 *	block simply is not compiled; that is what 4.3BSD does.
	 */
#if defined(i386)
	u.u_pcb.pcb_eip = exec_eip;
	u.u_pcb.pcb_esp = exec_usp;
	u.u_pcb.pcb_eflags = exec_eflags;
#endif
	u.u_error = 0;
	u.u_r.r_val1 = 0;
	return;

bad:
	iput(ip);
}
#else /* vax, tahoe -- 4.3BSD's execve and getxfile, verbatim */

execve()
{
	register nc;
	register char *cp;
	register struct buf *bp;
	register struct execa *uap;
	int na, ne, ucp, ap, cc;
	unsigned len;
	int indir, uid, gid;
	char *sharg;
	struct inode *ip;
	swblk_t bno;
	char cfname[MAXCOMLEN + 1];
	char cfarg[MAXINTERP];
	union {
		char	ex_shell[MAXINTERP];	/* #! and interpreter name */
		struct	exec ex_exec;
	} exdata;
	register struct nameidata *ndp = &u.u_nd;
	int resid, error;

	ndp->ni_nameiop = LOOKUP | FOLLOW;
	ndp->ni_segflg = UIO_USERSPACE;
	ndp->ni_dirp = ((struct execa *)u.u_ap)->fname;
	if ((ip = namei(ndp)) == NULL)
		return;
	bno = 0;
	bp = 0;
	indir = 0;
	uid = u.u_uid;
	gid = u.u_gid;
	if (ip->i_mode & ISUID)
		uid = ip->i_uid;
	if (ip->i_mode & ISGID)
		gid = ip->i_gid;

  again:
	if (access(ip, IEXEC))
		goto bad;
	if ((u.u_procp->p_flag&STRC) && access(ip, IREAD))
		goto bad;
	if ((ip->i_mode & IFMT) != IFREG ||
	   (ip->i_mode & (IEXEC|(IEXEC>>3)|(IEXEC>>6))) == 0) {
		u.u_error = EACCES;
		goto bad;
	}

	/*
	 * Read in first few bytes of file for segment sizes, magic number:
	 *	407 = plain executable
	 *	410 = RO text
	 *	413 = demand paged RO text
	 * Also an ASCII line beginning with #! is
	 * the file name of a ``shell'' and arguments may be prepended
	 * to the argument list if given here.
	 *
	 * SHELL NAMES ARE LIMITED IN LENGTH.
	 *
	 * ONLY ONE ARGUMENT MAY BE PASSED TO THE SHELL FROM
	 * THE ASCII LINE.
	 */
	exdata.ex_shell[0] = '\0';	/* for zero length files */
	u.u_error = rdwri(UIO_READ, ip, (caddr_t)&exdata, sizeof (exdata),
	    (off_t)0, 1, &resid);
	if (u.u_error)
		goto bad;
#ifndef lint
	if (resid > sizeof(exdata) - sizeof(exdata.ex_exec) &&
	    exdata.ex_shell[0] != '#') {
		u.u_error = ENOEXEC;
		goto bad;
	}
#endif
	switch ((int)exdata.ex_exec.a_magic) {

	case 0407:
		exdata.ex_exec.a_data += exdata.ex_exec.a_text;
		exdata.ex_exec.a_text = 0;
		break;

	case 0413:
	case 0410:
		if (exdata.ex_exec.a_text == 0) {
			u.u_error = ENOEXEC;
			goto bad;
		}
		break;

	default:
		if (exdata.ex_shell[0] != '#' ||
		    exdata.ex_shell[1] != '!' ||
		    indir) {
			u.u_error = ENOEXEC;
			goto bad;
		}
		for (cp = &exdata.ex_shell[2];; ++cp) {
			if (cp >= &exdata.ex_shell[MAXINTERP]) {
				u.u_error = ENOEXEC;
				goto bad;
			}
			if (*cp == '\n') {
				*cp = '\0';
				break;
			}
			if (*cp == '\t')
				*cp = ' ';
		}
		cp = &exdata.ex_shell[2];
		while (*cp == ' ')
			cp++;
		ndp->ni_dirp = cp;
		while (*cp && *cp != ' ')
			cp++;
		cfarg[0] = '\0';
		if (*cp) {
			*cp++ = '\0';
			while (*cp == ' ')
				cp++;
			if (*cp)
				bcopy((caddr_t)cp, (caddr_t)cfarg, MAXINTERP);
		}
		indir = 1;
		iput(ip);
		ndp->ni_nameiop = LOOKUP | FOLLOW;
		ndp->ni_segflg = UIO_SYSSPACE;
		ip = namei(ndp);
		if (ip == NULL)
			return;
		bcopy((caddr_t)ndp->ni_dent.d_name, (caddr_t)cfname,
		    MAXCOMLEN);
		cfname[MAXCOMLEN] = '\0';
		uid = u.u_uid;		/* shell scripts can't be setuid */
		gid = u.u_gid;
		goto again;
	}

	/*
	 * Collect arguments on "file" in swap space.
	 */
	na = 0;
	ne = 0;
	nc = 0;
	cc = 0;
	uap = (struct execa *)u.u_ap;
	bno = rmalloc(argmap, (long)ctod(clrnd((int)btoc(NCARGS))));
	if (bno == 0) {
		swkill(u.u_procp, "exec: no swap space");
		goto bad;
	}
	if (bno % CLSIZE)
		panic("execa rmalloc");
	/*
	 * Copy arguments into file in argdev area.
	 */
	if (uap->argp) for (;;) {
		ap = NULL;
		sharg = NULL;
		if (indir && na == 0) {
			sharg = cfname;
			ap = (int)sharg;
			uap->argp++;		/* ignore argv[0] */
		} else if (indir && (na == 1 && cfarg[0])) {
			sharg = cfarg;
			ap = (int)sharg;
		} else if (indir && (na == 1 || na == 2 && cfarg[0]))
			ap = (int)uap->fname;
		else if (uap->argp) {
			ap = fuword((caddr_t)uap->argp);
			uap->argp++;
		}
		if (ap == NULL && uap->envp) {
			uap->argp = NULL;
			if ((ap = fuword((caddr_t)uap->envp)) != NULL)
				uap->envp++, ne++;
		}
		if (ap == NULL)
			break;
		na++;
		if (ap == -1) {
			u.u_error = EFAULT;
			break;
		}
		do {
			if (cc <= 0) {
				/*
				 * We depend on NCARGS being a multiple of
				 * CLBYTES.  This way we need only check
				 * overflow before each buffer allocation.
				 */
				if (nc >= NCARGS-1) {
					error = E2BIG;
					break;
				}
				if (bp)
					bdwrite(bp);
				cc = CLBYTES;
				bp = getblk(argdev, bno + ctod(nc/NBPG), cc);
				cp = bp->b_un.b_addr;
			}
			if (sharg) {
				error = copystr(sharg, cp, (unsigned)cc, &len);
				sharg += len;
			} else {
				error = copyinstr((caddr_t)ap, cp, (unsigned)cc,
				    &len);
				ap += len;
			}
			cp += len;
			nc += len;
			cc -= len;
		} while (error == ENOENT);
		if (error) {
			u.u_error = error;
			if (bp)
				brelse(bp);
			bp = 0;
			goto badarg;
		}
	}
	if (bp)
		bdwrite(bp);
	bp = 0;
	nc = (nc + NBPW-1) & ~(NBPW-1);
	getxfile(ip, &exdata.ex_exec, nc + (na+4)*NBPW, uid, gid);
	if (u.u_error) {
badarg:
		for (cc = 0; cc < nc; cc += CLSIZE*NBPG) {
			bp = baddr(argdev, bno + ctod(cc/NBPG), CLSIZE*NBPG);
			if (bp) {
				bp->b_flags |= B_AGE;		/* throw away */
				bp->b_flags &= ~B_DELWRI;	/* cancel io */
				brelse(bp);
				bp = 0;
			}
		}
		goto bad;
	}
	iput(ip);
	ip = NULL;

	/*
	 * Copy back arglist.
	 */
	ucp = USRSTACK - nc - NBPW;
	ap = ucp - na*NBPW - 3*NBPW;
	u.u_ar0[SP] = ap;
	(void) suword((caddr_t)ap, na-ne);
	nc = 0;
	cc = 0;
	for (;;) {
		ap += NBPW;
		if (na == ne) {
			(void) suword((caddr_t)ap, 0);
			ap += NBPW;
		}
		if (--na < 0)
			break;
		(void) suword((caddr_t)ap, ucp);
		do {
			if (cc <= 0) {
				if (bp)
					brelse(bp);
				cc = CLBYTES;
				bp = bread(argdev, bno + ctod(nc / NBPG), cc);
				bp->b_flags |= B_AGE;		/* throw away */
				bp->b_flags &= ~B_DELWRI;	/* cancel io */
				cp = bp->b_un.b_addr;
			}
			error = copyoutstr(cp, (caddr_t)ucp, (unsigned)cc,
			    &len);
			ucp += len;
			cp += len;
			nc += len;
			cc -= len;
		} while (error == ENOENT);
		if (error == EFAULT)
			panic("exec: EFAULT");
	}
	(void) suword((caddr_t)ap, 0);

	/*
	 * Reset caught signals.  Held signals
	 * remain held through p_sigmask.
	 */
	while (u.u_procp->p_sigcatch) {
		nc = ffs((long)u.u_procp->p_sigcatch);
		u.u_procp->p_sigcatch &= ~sigmask(nc);
		u.u_signal[nc] = SIG_DFL;
	}
	/*
	 * Reset stack state to the user stack.
	 * Clear set of signals caught on the signal stack.
	 */
	u.u_onstack = 0;
	u.u_sigsp = 0;
	u.u_sigonstack = 0;

	for (nc = u.u_lastfile; nc >= 0; --nc) {
		if (u.u_pofile[nc] & UF_EXCLOSE) {
			closef(u.u_ofile[nc]);
			u.u_ofile[nc] = NULL;
			u.u_pofile[nc] = 0;
		}
		u.u_pofile[nc] &= ~UF_MAPPED;
	}
	while (u.u_lastfile >= 0 && u.u_ofile[u.u_lastfile] == NULL)
		u.u_lastfile--;
	setregs(exdata.ex_exec.a_entry);
	/*
	 * Remember file name for accounting.
	 */
	u.u_acflag &= ~AFORK;
	if (indir)
		bcopy((caddr_t)cfname, (caddr_t)u.u_comm, MAXCOMLEN);
	else {
		if (ndp->ni_dent.d_namlen > MAXCOMLEN)
			ndp->ni_dent.d_namlen = MAXCOMLEN;
		bcopy((caddr_t)ndp->ni_dent.d_name, (caddr_t)u.u_comm,
		    (unsigned)(ndp->ni_dent.d_namlen + 1));
	}
bad:
	if (bp)
		brelse(bp);
	if (bno)
		rmfree(argmap, (long)ctod(clrnd((int) btoc(NCARGS))), bno);
	if (ip)
		iput(ip);
}

getxfile(ip, ep, nargc, uid, gid)
	register struct inode *ip;
	register struct exec *ep;
	int nargc, uid, gid;
{
	size_t ts, ds, ids, uds, ss;
	int pagi;

	if (ep->a_magic == 0413)
		pagi = SPAGI;
	else
		pagi = 0;
	if (ip->i_text && (ip->i_text->x_flag & XTRC)) {
		u.u_error = ETXTBSY;
		goto bad;
	}
	if (ep->a_text != 0 && (ip->i_flag&ITEXT) == 0 &&
	    ip->i_count != 1) {
		register struct file *fp;

		for (fp = file; fp < fileNFILE; fp++) {
			if (fp->f_type == DTYPE_INODE &&
			    fp->f_count > 0 &&
			    (struct inode *)fp->f_data == ip &&
			    (fp->f_flag&FWRITE)) {
				u.u_error = ETXTBSY;
				goto bad;
			}
		}
	}

	/*
	 * Compute text and data sizes and make sure not too large.
	 * NB - Check data and bss separately as they may overflow 
	 * when summed together.
	 */
	ts = clrnd(btoc(ep->a_text));
	ids = clrnd(btoc(ep->a_data));
	uds = clrnd(btoc(ep->a_bss));
	ds = clrnd(btoc(ep->a_data + ep->a_bss));
	ss = clrnd(SSIZE + btoc(nargc));
	if (chksize((unsigned)ts, (unsigned)ids, (unsigned)uds, (unsigned)ss))
		goto bad;

	/*
	 * Make sure enough space to start process.
	 */
	u.u_cdmap = zdmap;
	u.u_csmap = zdmap;
	if (swpexpand(ds, ss, &u.u_cdmap, &u.u_csmap) == NULL)
		goto bad;

	/*
	 * At this point, committed to the new image!
	 * Release virtual memory resources of old process, and
	 * initialize the virtual memory of the new process.
	 * If we resulted from vfork(), instead wakeup our
	 * parent who will set SVFDONE when he has taken back
	 * our resources.
	 */
	if ((u.u_procp->p_flag & SVFORK) == 0)
		vrelvm();
	else {
		u.u_procp->p_flag &= ~SVFORK;
		u.u_procp->p_flag |= SKEEP;
		wakeup((caddr_t)u.u_procp);
		while ((u.u_procp->p_flag & SVFDONE) == 0)
			sleep((caddr_t)u.u_procp, PZERO - 1);
		u.u_procp->p_flag &= ~(SVFDONE|SKEEP);
	}
	u.u_procp->p_flag &= ~(SPAGI|SSEQL|SUANOM|SOUSIG);
	u.u_procp->p_flag |= pagi;
	u.u_dmap = u.u_cdmap;
	u.u_smap = u.u_csmap;
	vgetvm(ts, ds, ss);

	if (pagi == 0)
		u.u_error =
		    rdwri(UIO_READ, ip,
			(char *)ctob(dptov(u.u_procp, 0)),
			(int)ep->a_data,
			(off_t)(sizeof (struct exec) + ep->a_text),
			0, (int *)0);
	xalloc(ip, ep, pagi);
#if defined(tahoe)
	/*
	 * Define new keys.
	 */
	if (u.u_procp->p_textp == 0) {	/* use existing code key if shared */
		ckeyrelease(u.u_procp->p_ckey);
		u.u_procp->p_ckey = getcodekey();
	}
	mtpr(CCK, u.u_procp->p_ckey);
	dkeyrelease(u.u_procp->p_dkey);
	u.u_procp->p_dkey = getdatakey();
	mtpr(DCK, u.u_procp->p_dkey);
#endif
	if (pagi && u.u_procp->p_textp)
		vinifod((struct fpte *)dptopte(u.u_procp, 0),
		    PG_FTEXT, u.u_procp->p_textp->x_iptr,
		    (long)(1 + ts/CLSIZE), (size_t)btoc(ep->a_data));

#if defined(vax) || defined(tahoe)
	/* THIS SHOULD BE DONE AT A LOWER LEVEL, IF AT ALL */
	mtpr(TBIA, 0);
#endif

	if (u.u_error)
		swkill(u.u_procp, "exec: I/O error mapping pages");
	/*
	 * set SUID/SGID protections, if no tracing
	 */
	if ((u.u_procp->p_flag&STRC)==0) {
		u.u_uid = uid;
		u.u_procp->p_uid = uid;
		u.u_gid = gid;
	} else
		psignal(u.u_procp, SIGTRAP);
	u.u_tsize = ts;
	u.u_dsize = ds;
	u.u_ssize = ss;
	u.u_prof.pr_scale = 0;
#if defined(tahoe)
	u.u_pcb.pcb_savacc.faddr = (float *)NULL;
#endif
bad:
	return;
}

#endif /* i386 */


/*
 * exec_onevec -- copy one NULL-terminated vector of strings out of user space.
 *
 * Each string lands in `buf' from offset *offp upward, and its offset is
 * recorded in `tab' so the stack can be built from the collected copy.  The
 * vector itself is read last, which means nothing in the caller's address
 * space is modified before the load is known to succeed.
 *
 * A string that will not fit is E2BIG -- what 4.3BSD returns when the
 * argument area overflows.
 */
#if defined(i386)

exec_onevec(vec, tab, maxtab, np, buf, offp)
	char **vec;
	long *tab;
	int maxtab;
	int *np;
	char *buf;
	int *offp;
{
	register int n = 0;
	unsigned ap, len;
	register char *cp;

	if (vec != (char **)0) {
		for (;;) {
			ap = 0;
			if (copyin((caddr_t)vec, (caddr_t)&ap, sizeof (ap)))
				return (EFAULT);
			if (ap == 0)
				break;
			if (n >= maxtab || *offp >= NCARGS - 1)
				return (E2BIG);
			tab[n] = *offp;
			len = (unsigned)(NCARGS - *offp);
			if (copyinstr((caddr_t)ap, buf + *offp, len,
			    (unsigned *)0))
				return (EFAULT);
			/* copyinstr stops at the terminator; step past it. */
			cp = buf + *offp;
			while (*cp)
				cp++;
			*offp += (int)(cp - (buf + *offp)) + 1;
			if (*offp >= NCARGS)
				return (E2BIG);
			n++;
			vec++;
		}
	}
	*np = n;
	return (0);
}
#endif /* i386 */


/*
 * exec_load -- put the image into the process's window.
 *
 * The window belongs to this process and is already loaded -- exec runs in
 * the process it is replacing -- so USRTEXT addresses its pages.  Text and
 * initialized data are read straight from the file through rdwri, and the bss
 * is zeroed because a reused window still holds the previous image's pages.
 */
#if defined(i386)

exec_load(ip, hdr, isize)
	struct inode *ip;
	register struct exec *hdr;
	long isize;
{
	register char *base = (char *)USRTEXT;
	int resid;
	long txoff;

	/*
	 *	Where the text starts IN THE FILE depends on the magic, and
	 *	this read used sizeof(struct exec) for every kind.
	 *
	 *	OMAGIC puts text straight after the 32-byte header.  ZMAGIC
	 *	page-aligns it, and the linker here writes it at 4096 --
	 *	N_TXTOFF in ld's a.out.h says exactly that.  Reading a ZMAGIC
	 *	file from offset 32 therefore loads 4064 bytes of padding as
	 *	the program's first instructions, and the program executes
	 *	nonsense.  Measured: a ZMAGIC `as' (the toolchain links that
	 *	way) faulted 0x275 bytes into its text with a garbage stack
	 *	pointer, having run padding rather than crt0.
	 *
	 *	Nothing had noticed because every program the port ships is
	 *	OMAGIC: cc's link line produces OMAGIC at USRTEXT and the
	 *	kernel's own test images are built the same way.  The first
	 *	ZMAGIC executable to be exec'd was the first to find this.
	 */
	txoff = (hdr->a_magic == ZMAGIC) ? (long)NBPG : (long)sizeof (struct exec);

	/*
	 *	Put the image in, page by page.
	 *
	 *	exec has just reset the window (pmap_resetwindow), so nothing
	 *	is mapped and a kernel write to an absent page is a PANIC, not a
	 *	fault.  Every page the image occupies must be made first -- and
	 *	it has to be done one page at a time, because the pages are no
	 *	longer contiguous: pmap_alloc hands out whatever is free, and a
	 *	text page may not even be new (it may be the same physical page
	 *	every other process running this binary is executing from).
	 *
	 *	Text goes through the text table, so the second and every later
	 *	exec of the same binary maps the pages it already has instead of
	 *	reading the file again.  Only a page the table has never seen is
	 *	filled from the inode, and *fresh says which.
	 *
	 *	The BSS is not written at all: a demanded page is already zero,
	 *	and a program that never touches its BSS costs nothing for it.
	 */
	/*
	 *	A process with a text segment has already had its pages
	 *	mapped and filled by xalloc(); mapping them again here would
	 *	bump every textpage reference a second time and leak them.
	 *	What still comes through this loop is the process with no
	 *	segment at all -- process 0 and the boot self-tests, which
	 *	call exec_load() directly and run no programs.
	 */
	if (u.u_procp->p_textp == NULL) {
		extern int pmap_textmap(), pmap_demand();
		extern unsigned pmap_slot_phys();
		int ndx = u.u_procp->p_ndx;
		long off;
		int fresh, pa;
		unsigned len;

		for (off = 0; off < (long)hdr->a_text; off += NBPG) {
			len = (unsigned)((long)hdr->a_text - off);
			if (len > (unsigned)NBPG)
				len = (unsigned)NBPG;
			pa = pmap_textmap(ndx, (unsigned)(USRTEXT + off),
			    ip->i_dev, (long)ip->i_number,
			    txoff + off, (int)len, &fresh,
			    (struct text *)0);
			if (pa < 0) {
				/*
				 *	NO WINDOW TO MAP INTO, so there is no
				 *	memory to load the program into.
				 *
				 *	This used to read the text straight in at
				 *	USRTEXT, which worked while the window was
				 *	the identity mapping and process 0 was
				 *	physical memory at 32MB.  The window is at
				 *	1GB and every caller -- including the boot
				 *	self-test, which now loads a slot of its
				 *	own -- has a real window, so the fallback
				 *	had no caller left; keeping it meant a
				 *	failure to map was silently turned into a
				 *	kernel write to an unmapped address, which
				 *	is a fault rather than a diagnosis.
				 */
				return (ENOMEM);
			}
			if (!fresh)
				continue;
			resid = 0;
			u.u_error = rdwri(UIO_READ, ip, (caddr_t)ctob(pa),
			    (int)len, (off_t)(txoff + off), UIO_SYSSPACE,
			    &resid);
			if (u.u_error)
				return (u.u_error);
			if (resid != 0)
				return (ENOEXEC);
		}
	}

	/*
	 * The data segment goes at the next page boundary, not right after
	 * the text.  4.3BSD does the same -- getxfile() says
	 * clrnd(btoc(ep->a_text)) -- for a reason: the linker gives the data
	 * *addresses* at that boundary even when the type is NMAGIC, so
	 * "base + a_text" puts a program's own constants below where its
	 * code looks for them.  That is exactly how this failed: execprog's
	 * code pushed the address 0x2001004 for its string while the loader
	 * had put the string at 0x20000a8, and the program ran into zeroed
	 * memory.
	 *
	 * Data is PRIVATE, not shared: it is initialised and writable, so two
	 * processes running the same binary each need their own copy of it.
	 */
	{
		long doff = (isize - (long)hdr->a_data + NBPG - 1)
		    & ~(long)(NBPG - 1);
		extern int pmap_demand();
		extern int pmap_datafod();
		extern unsigned pmap_slot_phys();
		int ndx = u.u_procp->p_ndx;
		long off;
		unsigned len, phys;

		for (off = 0; off < (long)hdr->a_data; off += NBPG) {
		/*
		 *	For a page-demand image, NAME the data pages instead of
		 *	reading them: 4.3BSD's PG_FTEXT half of vinifod(), which
		 *	upstream applies to the data that follows the text in the
		 *	same file.  The read happens on first touch, in
		 *	pmap_datafault().
		 *
		 *	Three conditions, and each is what makes the name
		 *	safe:
		 *
		 *	  SPAGI	set, so this image is demand-loadable at all;
		 *			OMAGIC is not, and its data includes its
		 *			text.
		 *	  p_textp	the segment whose inode holds the file,
		 *			held for as long as the process runs --
		 *			without it a fault would have no inode to
		 *			read from and the file could be recycled.
		 *	  x_iptr == ip	that segment really is THIS file.
		 *
		 *	Anything else falls through to the eager read below,
		 *	which is the behaviour every image had before.
		 */
		if ((u.u_procp->p_flag & SPAGI) &&
		    u.u_procp->p_textp != NULL &&
		    u.u_procp->p_textp->x_iptr == ip &&
		    pmap_datafod(ndx, (unsigned)(USRTEXT + doff + off),
			(int)(off / NBPG),
			txoff + (long)hdr->a_text, (long)hdr->a_data,
			u.u_procp->p_textp) == 0)
			continue;
		/*
		 *	The eager path, unchanged: no window of its own
		 *	(process 0 and the boot self-test map through the
		 *	identity table) or an image that is not demand-loadable.
		 */
		if (!pmap_demand(ndx,
		    (unsigned)(USRTEXT + doff + off)))
			return (ENOMEM);
		phys = pmap_slot_phys(ndx,
			    (unsigned)(USRTEXT + doff + off));
			if ((int)phys < 0)
				return (ENOMEM);
			len = (unsigned)((long)hdr->a_data - off);
			if (len > (unsigned)NBPG)
				len = (unsigned)NBPG;
			resid = 0;
			u.u_error = rdwri(UIO_READ, ip, (caddr_t)phys,
			    (int)len,
			    (off_t)(txoff + (long)hdr->a_text + off),
			    UIO_SYSSPACE, &resid);
			if (u.u_error)
				return (u.u_error);
			if (resid != 0)
				return (ENOEXEC);
		}
		/*
		 *	The BSS is NOT written here.  pmap_demand() hands out
		 *	pages that are already zero, so a lazy BSS reads as the
		 *	zeros this function used to write.  That is the whole
		 *	point: ccom carries 276KB of BSS and only ever uses a
		 *	fraction of it.
		 */
	}
	return (0);
}
#endif /* i386 */


/*
 * exec_stack -- build argc/argv/envp at the top of the window.
 *
 * The layout is the one crt0 expects and the one 4.3BSD builds:
 *
 *	+0	argc			<- %esp on entry to the program
 *	+4	argv[0] ... argv[na-1]
 *		NULL
 *		envp[0] ... envp[ne-1]
 *		NULL
 *		the strings
 *
 * Strings go in from USRSTACK downward first, so their addresses do not move
 * when the vectors below them are sized.
 */
#if defined(i386)

exec_stack(argoff, na, envoff, ne, entry, eipp, uspp)
	long *argoff;
	int na;
	long *envoff;
	int ne;
	int entry;
	int *eipp;
	int *uspp;
{
	register char *sp = (char *)USRSTACK;
	register int i;
	/*
	 *	Static for the same reason as argoff/envoff: 1024 ints is
	 *	4 KB, and this function already runs on a stack that holds
	 *	the trap frame and the load.  The values are written and read
	 *	within one call, so nothing outside it can observe them.
	 */
	static int argv_addr[MAXVEC], envp_addr[MAXVEC];
	int len;

	/* Environment strings first, highest in memory. */
	for (i = ne - 1; i >= 0; i--) {
		len = 0;
		while (execargs[envoff[i] + len])
			len++;
		len++;
		sp -= len;
		bcopy(execargs + envoff[i], sp, len);
		envp_addr[i] = (int)sp;
	}
	/* Then the argument strings. */
	for (i = na - 1; i >= 0; i--) {
		len = 0;
		while (execargs[argoff[i] + len])
			len++;
		len++;
		sp -= len;
		bcopy(execargs + argoff[i], sp, len);
		argv_addr[i] = (int)sp;
	}

	/* The pointer vectors, word-aligned downward. */
	sp = (char *)((unsigned)sp & ~3);
	sp -= 4;
	*(int *)sp = 0;				/* envp terminator */
	for (i = ne - 1; i >= 0; i--) {
		sp -= 4;
		*(int *)sp = envp_addr[i];
	}
	sp -= 4;
	*(int *)sp = 0;				/* argv terminator */
	for (i = na - 1; i >= 0; i--) {
		sp -= 4;
		*(int *)sp = argv_addr[i];
	}
	sp -= 4;
	*(int *)sp = na;			/* argc */

	*uspp = (int)sp;
	*eipp = entry;
}
#endif /* i386 */

