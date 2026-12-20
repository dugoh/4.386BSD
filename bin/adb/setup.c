static	char sccsid[] = "@(#)setup.c	4.11 (Berkeley) 87/12/21";
/*
 * adb - routines to read a.out+core at startup
 */
#include "defs.h"
/* no frame.h: the VAX stack frame layout is not this machine's */
#include <ctype.h>
#include <sys/stat.h>
#include <sys/file.h>
/* no rpb.h: this machine has no VAX reboot block */

off_t	datbas;			/* offset of the base of the data segment */
off_t	stksiz;			/* stack size in the core image */
INT	sigcode;	/* belongs in head.h */

char	*symfil	= "a.out";
char	*corfil	= "core";

setsym()
{
	L_INT	symbase;
	off_t loc;
	struct exec hdr;
	register struct nlist *sp;
	int ssiz;
	char *strtab;

	fsym = getfile(symfil, 1);
	txtmap.ufd = fsym;
	if (read(fsym, (char *)&hdr, sizeof hdr) != sizeof hdr ||
	    N_BADMAG(hdr)) {
		txtmap.e1 = MAXFILE;
		return;
	}
	filhdr = hdr;
	loc = filhdr.a_text+filhdr.a_data;
	txtmap.f1 = txtmap.f2 = N_TXTOFF(filhdr);
	/*
	 *	THE MAPS START AT USRTEXT, NOT AT ZERO.
	 *
	 *	Every address adb is ever handed -- a symbol's n_value, a core's
	 *	%eip, %ebp, %esp, a pointer in memory -- is ABSOLUTE, because ld
	 *	adds USRTEXT to each symbol (ld.c:1014-1023) and the kernel
	 *	links and loads everything there.  A zero-based map can only be
	 *	used by a person doing the subtraction in their head, which is
	 *	what adbtest used to do: `&magic - 0x2000000'.
	 *
	 *	What that cost: `printpc()' read its instruction through the
	 *	text map, so with a zero-based map the saved pc fell outside it
	 *	and adb either disassembled the wrong bytes or printed a bogus
	 *	symbol and offset; and `$c' could not walk the stack, because
	 *	%ebp was outside every range the data map had.
	 *
	 *	b2/e2 (the stack, at the top of the window) are set by setcor(),
	 *	which is the only place that knows how much stack the core has;
	 *	here they are empty so that nothing accidentally matches.
	 */
	/*
	 *	THE BASE IS THE USER WINDOW -- UNLESS THIS IS THE KERNEL.
	 *
	 *	A user program is linked at USRTEXT and ld adds it to every
	 *	symbol, so USRTEXT is the base.  THE KERNEL IS LINKED AT
	 *	KERNEL_LOAD and runs at that physical address; its symbols are
	 *	absolute at 0x100000 and up.  MEASURED with the user window as
	 *	the base: `$m' printed `b1 = 2000000 e1 = 2071980' for
	 *	/vmunix, every kernel symbol sat outside it, and `_main,4?ia'
	 *	answered "text address not found" while data reads worked --
	 *	because the core map accepts any address and the text map does
	 *	not.
	 */
	symbase = kernel ? (L_INT)KERNEL_LOAD : (L_INT)USRTEXT;
	txtmap.b1 = symbase;
	switch (filhdr.a_magic) {

	case OMAGIC:
		txtmap.e1 = symbase + filhdr.a_text;
		txtmap.b2 = datbas = txtmap.e1;
		txtmap.e2 = 0;
		break;

	case ZMAGIC:
	case NMAGIC:
	default:
		txtmap.e1 = symbase + filhdr.a_text;
		txtmap.b2 = datbas = symbase +
		    round(filhdr.a_text, PAGSIZ);
		txtmap.e2 = 0;
		txtmap.f2 += txtmap.e1 - symbase;
	}
	loc = N_SYMOFF(filhdr);
	symtab = (struct nlist *) malloc(filhdr.a_syms);
	esymtab = &symtab[filhdr.a_syms / sizeof (struct nlist)];
	if (symtab == NULL)
		goto nospac;
	lseek(fsym, loc, L_SET);
	if (filhdr.a_syms == 0)
		goto nosymt;
	/* SHOULD SQUISH OUT STABS HERE!!! */
	if (read(fsym, symtab, filhdr.a_syms) != filhdr.a_syms)
		goto readerr;
	if (read(fsym, &ssiz, sizeof (ssiz)) != sizeof (ssiz))
		goto oldfmt;
	strtab = (char *) malloc(ssiz);
	if (strtab == 0)
		goto nospac;
	*(int *)strtab = ssiz;
	ssiz -= sizeof (ssiz);
	if (read(fsym, strtab + sizeof (ssiz), ssiz) != ssiz)
		goto readerr;
	for (sp = symtab; sp < esymtab; sp++)
		if (sp->n_un.n_strx)
			/* SHOULD PERFORM RANGE CHECK HERE */
			sp->n_un.n_name = strtab + sp->n_un.n_strx;
nosymt:
	if (INKERNEL(filhdr.a_entry)) {
		txtmap.b1 += KERNOFF;
		txtmap.e1 += KERNOFF;
		txtmap.b2 += KERNOFF;
		txtmap.e2 += KERNOFF;
	}
	return;
readerr:
	printf("Error reading symbol|string table\n");
	exit(1);
nospac:
	printf("Not enough space for symbol|string table\n");
	exit(1);
oldfmt:
	printf("Old format a.out - no string table\n");
	exit(1);
}

setcor()
{

	fcor = datmap.ufd = getfile(corfil,2);
	/*
	 *	4.3BSD's kernel arm lived here: it read _Sysmap, _Syssize and
	 *	_masterpaddr out of the core's symbol table and walked the VAX
	 *	page tables to find the kernel's stack.  This port has no kernel
	 *	in a core file and no /dev/mem, so `kernel' is zero for ever and
	 *	the arm is gone rather than compiled out -- a dead branch that
	 *	refers to symbols this machine does not have is a branch nobody
	 *	can even check.
	 */
	/*
	 *	The core's first object is one struct user, which is what
	 *	core() wrote (kern_sig.c) and what adb reads.  The VAX read
	 *	ctob(UPAGES) = 16 pages because its u area was a fixed block;
	 *	reading that much here would run into the data segment.
	 *
	 *	The sanity test is that the saved stack pointer is inside the
	 *	window -- the same question upstream asks of pcb_usp, which
	 *	this machine spells pcb_esp.
	 */
	if (read(fcor, (char *)&u, sizeof (struct user)) != sizeof (struct user) ||
	   !INSTACK(u.u_pcb.pcb_reg[R_ESP])) {
		datmap.e1 = MAXFILE;
		return;
	}
	signo = u.u_arg[0];
	sigcode = u.u_code;
	filhdr.a_text = ctob(u.u_tsize);
	filhdr.a_data = ctob(u.u_dsize);
	stksiz = ctob(u.u_ssize);
	/*
	 *	The core's maps, in the same absolute terms setsym() uses.
	 *
	 *	The core is laid out exactly as core() writes it: one struct
	 *	user, then the data segment, then the stack.  So the data range
	 *	is USRTEXT+text .. +data at file offset sizeof(struct user), and
	 *	the stack range is the top of the window, USRSTACK-stksiz ..
	 *	USRSTACK, at the file offset just past the data.
	 *
	 *	The stack bound used to be MAXSTOR, the VAX's 2GB.  Nothing in
	 *	a core is anywhere near it, so `$c' failed on its first frame --
	 *	%ebp is around USRSTACK -- and the error was "data address not
	 *	found" at the very place a backtrace begins.
	 */
	txtmap.b1 = USRTEXT;
	txtmap.e1 = USRTEXT + filhdr.a_text;
	switch (filhdr.a_magic) {

	case OMAGIC:
		datmap.b1 = USRTEXT;
		datmap.e1 = USRTEXT + filhdr.a_text + filhdr.a_data;
		datmap.f2 = sizeof (struct user) + datmap.e1 - USRTEXT;
		break;

	case NMAGIC:
	case ZMAGIC:
		datmap.b1 = USRTEXT + round(filhdr.a_text, PAGSIZ);
		datmap.e1 = datmap.b1 + filhdr.a_data;
		datmap.f2 = sizeof (struct user) + filhdr.a_data;
		break;
	}
	datbas = datmap.b1;
	datmap.f1 = sizeof (struct user);
	/*
	 *	One line about what was loaded.  adb's first question when it
	 *	cannot find an address is always "what map did you build", and
	 *	the answer depends on the core's u area and the program's
	 *	header agreeing -- which is exactly what can go wrong.
	 */
	printf("adb: n %d ts %d ds %d ss %d | t %x d %x | txt %x.%x dat %x.%x\n",
	    (int)NBPG, (int)u.u_tsize, (int)u.u_dsize, (int)u.u_ssize,
	    (int)filhdr.a_text, (int)filhdr.a_data,
	    txtmap.b1, txtmap.e1, datmap.b1, datmap.e1);
	datmap.b2 = USRSTACK - stksiz;
	datmap.e2 = USRSTACK;
}

/*
 *	getpcb() -- removed.
 *
 *	It read the kernel's pcb out of /dev/mem so that `$p' could show the
 *	VAX p0/p1 registers.  There is no /dev/mem here and no kernel in a
 *	core; `$p' now says so (print.c).
 */

/*
 *	The kernel stack-frame search (findstackframe, getframe,
 *	checkintstack, rpb/scb/intstack) is gone with the kernel arm above.
 *	It searched a VAX interrupt stack for a frame worth printing, which is
 *	a question this machine never asks.
 */

/*
 *	setvar -- the $-variable initial values.  Kept as upstream has it.
 */
setvar()
{

	var[varchk('b')] = datbas;
	var[varchk('d')] = filhdr.a_data;
	var[varchk('e')] = filhdr.a_entry;
	var[varchk('m')] = filhdr.a_magic;
	var[varchk('s')] = stksiz;
	var[varchk('t')] = filhdr.a_text;
}

getfile(filnam, cnt)
	char *filnam;
{
	register int fsym;

	if (eqstr(filnam, "-"))
		return (-1);
	fsym = open(filnam, wtflag);
	if (fsym < 0 && xargc > cnt) {
		if (wtflag)
			fsym = creat(filnam, 0644);
		if (fsym < 0)
			printf("cannot open `%s'\n", filnam);
	}
	return (fsym);
}
