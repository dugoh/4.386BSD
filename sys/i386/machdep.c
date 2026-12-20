/*
 * Copyright (c) 1982,1986,1988 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)machdep.c	7.18 (Berkeley) 5/3/03
 */

/*
 * machdep.c -- machine-dependent initialisation for the i386.
 *
 * main() is here because there is no machine-independent tree yet.  When
 * sys/init_main.c arrives, main() moves there and what is left of this
 * file becomes cpu_startup(), which is where 4.3BSD splits the two.  That
 * has now happened: main() is in sys/init_main.c.
 *
 * The self-test is not decoration.  This kernel is compiled by the
 * compiler this project is porting, so every construct it uses is also a
 * test of that compiler -- and a code generator bug shows up here as a
 * wrong answer rather than as a machine that silently halts.
 */

#include "param.h"
#include <machine/i386.h>
#include <machine/trap.h>	/* T_ARITHTRAP, for the legacy IRQ13 path */
#include <machine/vmparam.h>	/* USER_VA */
extern	int	*IdlePTD;	/* pmap.c: the page directory, once aligned */
#include "systm.h"
#include "conf.h"	/* bdevsw[], for the dump entry */
#include "dir.h"
#include "user.h"
#include "ptrace.h"	/* U_FPSAVE: checked in selftest() */
#include "buf.h"
#include "clist.h"		/* cfree, which the table carving fills in */
#include "file.h"		/* nfile, file, fileNFILE */
#include "map.h"
#include "callout.h"
/*
 * 4.3BSD's headers do not include their own dependencies -- each .c file
 * includes them in the order the structs need.  proc.h uses itimerval,
 * rusage, text and quota, so those come first.
 */
/*
 * dmap.h is not included here: user.h includes it, and 4.3BSD's headers
 * have no include guards, so a second inclusion is a redeclaration.
 */
#include "text.h"
#include "quota.h"
#include "proc.h"
/*
 * namei.h, and everything it names, in dependency order -- 4.3BSD's
 * headers carry no includes of their own.
 */
#include "fs.h"
#include "inode.h"
#include "uio.h"
#include "reboot.h"		/* RB_HALT, RB_NOSYNC, the howto bits */
#include "errno.h"		/* EFAULT */
#include "signal.h"		/* SIGFPE, for the legacy IRQ13 path */

/*
 * Set by a timeout callback, read by the clock test.  Not volatile: this
 * compiler re-reads a global on every use and the loop below calls out
 * through a function pointer, so the value cannot be cached -- but that is
 * a property of this compiler, not of C, and it is why the loop is written
 * as a bounded spin rather than an empty one.
 */
int	fired;

/* Counters live in init_main.c, with main(). */
extern	int	checks;
extern	int	failed;

char	cdata[] = "data";		/* .data: must survive the loader */
int	idone = 0x1234;

char	cbss[16];			/* .bss: must arrive zeroed */
int	ibss;

/*
 * A structure with bitfields, in the shape the page table entry will use.
 * Both VAX and i386 lay these out from the low end, so the same source
 * describes a pte on either machine.
 */
struct bits {
	unsigned	b_a:1;
	unsigned	b_b:2;
	unsigned	b_c:5;
	unsigned	b_rest:24;
	unsigned	b_tail;
};

struct bits bf;

/*
 * Sections.
 *
 * The boot's checks are run in the order the kernel reaches them, and there
 * are a couple of hundred of them: a bare "FAIL  the name is still gone after
 * a cold start" in the middle of a scrolling transcript says nothing about
 * which part of the machine is broken, and finding out meant searching the
 * source for the message.
 *
 * So each group of checks is opened with section("..."), a FAIL names its
 * section, and each section closes with its own count.  The count is printed
 * when the next section starts and at the end of the run, so a section that
 * runs off the end of the transcript is not invisible.
 */
#define	NSECT	24
static struct {
	char	*name;
	int	checks;
	int	failed;
} sects[NSECT];
static int nsects;
static int cursect = -1;

section(name)
	char *name;
{
#if defined(SELFTEST) && !defined(NOSELFTEST)
	sectiondone();
#endif
	if (nsects < NSECT) {
		sects[nsects].name = name;
		sects[nsects].checks = 0;
		sects[nsects].failed = 0;
		cursect = nsects++;
	}
}

sectiondone()
{
#if defined(SELFTEST) && !defined(NOSELFTEST)
	if (cursect < 0)
		return;
	printf("  -- %s: %d checks, %d failed\n", sects[cursect].name,
	    sects[cursect].checks, sects[cursect].failed);
	sects[cursect].checks = -1;		/* not closed twice */
	cursect = -1;
#endif
}

#if defined(SELFTEST) && !defined(NOSELFTEST)
check(name, ok)
	char *name;
	int ok;
{
	/*
	 *	The counter matters more than the message.  When this was
	 *	converted to a printf() the "failed++" was dropped, so a
	 *	failing check printed FAIL and the kernel still said KERNEL
	 *	PASS -- the worst kind of test bug, because the verdict lies
	 *	while the evidence scrolls past.
	 */
	if (ok) {
		printf("  ok    %s\n", name);
	} else {
		failed++;
		if (cursect >= 0) {
			sects[cursect].failed++;
			/*
			 *	A failure names its area, so the message
			 *	alone is enough to know where to look.
			 */
			printf("  FAIL  [%s] %s\n",
			    sects[cursect].name, name);
		} else
			printf("  FAIL  %s\n", name);
	}
	checks++;
	if (cursect >= 0)
		sects[cursect].checks++;
}
#endif

/*
 * kx_dt -- DT's target with the self-test off.  See systm.h.
 *
 *	Same shape as printf() and it prints nothing.  It exists so a detail
 *	line can be written `DT("        frames: %d\n", n)' and disappear
 *	with the option, without every call site growing an #ifdef.
 */
kx_dt(fmt, x1)
	char *fmt;
	unsigned x1;
{

	fmt = fmt;
	x1 = x1;
}

/*
 * skip -- a check that does not apply to this machine or this medium.
 *
 *	Not a pass and not a failure.  Some of these checks are about the
 *	*test image*: the medium carries /execprog so the ring-3 exec path
 *	can be measured, and a system installed from it does not.  Running
 *	the check anyway made every boot of an installed disk print
 *
 *		FAIL  /execprog is in the image
 *		KERNEL FAIL: 5 check(s) failed
 *
 *	which is a broken system as far as any reader can tell, and was in
 *	fact a harness that had not been asked the right question.
 *
 *	A skip says which check and why, so the transcript still shows that
 *	the check exists and was considered.
 */
int	nskip;

/*
 * Did this boot's file system carry /execprog?
 *
 *	Set where the file is looked for, read where the ring-3 exit status is
 *	judged.  Two checks depend on it and they must agree: the presence
 *	check reports it, and the status check only makes sense if it was
 *	there.
 */
int	execprog_present;

skip(name, why)
	char *name, *why;
{

#if defined(SELFTEST) && !defined(NOSELFTEST)
	printf("  skip  %s (%s)\n", name, why);
#endif
	nskip++;
}

/*
 * A short store must write two bytes and no more.  Until the assembler
 * learned the 16-bit forms, movw assembled to the same bytes as movl and
 * wrote over the neighbour; a read-back check cannot see that, so write
 * into a fence and look at it.
 */
shortfence()
{
	char buf[8];
	short *sp;
	int i;

	for (i = 0; i < 8; i++)
		buf[i] = 0xaa;
	sp = (short *)&buf[2];
	*sp = 0x1234;
	check("short store is two bytes",
	    buf[2] == 0x34 && buf[3] == 0x12 &&
	    buf[1] == (char)0xaa && buf[4] == (char)0xaa);
	check("short compare reads two bytes", *sp == 0x1234);

	/*
	 * A signed char at a non-zero offset must sign-extend.
	 *
	 * This is movsbl with a displacement, and it is the instruction the
	 * scheduler used when every process's priority came back as 120-odd
	 * instead of the 20 that had just been stored there.  A char at a
	 * displacement is not the same instruction as a char at zero, and
	 * the assembler has been wrong about displaced sign extension
	 * before.
	 */
	{
		struct {
			int	pad;
			char	c1;
			char	c2;
		} sc;

		sc.pad = 0x5a5a5a5a;
		sc.c1 = -5;
		sc.c2 = 20;
		check("signed char sign-extends at offset 0", sc.c1 == -5);
		check("signed char sign-extends at a displacement",
		    sc.c2 == 20);
		if (sc.c2 != 20)
			DT("        read %d, stored 20; pad=%x\n",
			    sc.c2, sc.pad);
		/*
		 * And a char store must not write the neighbouring bytes.
		 * "p_slptime = 0" was emitted as a four-byte store, which
		 * cleared p_cursig and half of p_sig along with it.
		 */
		sc.c1 = 1;
		sc.c2 = 2;
		check("char stores stay inside their byte",
		    sc.c1 == 1 && sc.c2 == 2 &&
		    sc.pad == 0x5a5a5a5a);
	}

}

/*
 * The trap path.
 *
 * A breakpoint is raised on purpose and the handler is told to expect it.
 * If the IDT were not loaded this would triple-fault and reset; if the stub
 * pushed the wrong number of words the handler would report nonsense.  So
 * reaching the check at all is part of the result.
 */
traps()
{
	trapexpect = 1;
	traptype = -1;
	breakpoint();
	check("breakpoint reached the handler", traptype == 3);
	check("handler saw a pc", trappc != 0);
}

/*
 * The resource maps.
 *
 * startup() allocated these with valloc and initialised them with rminit().
 * If either was wrong -- a bad pointer from valloc, a map sized to nothing --
 * allocating from them fails or hands out overlapping space, and everything
 * that lives in the kernel map later inherits the fault.  So allocate,
 * free, and check the space comes back.
 */
maps()
{
	int a, b, c;

	a = rmalloc(kernelmap, 8);
	check("kernelmap allocates", a != 0);
	b = rmalloc(kernelmap, 8);
	check("second allocation is disjoint", b != 0 && b != a);
	check("allocation is inside the map", a >= 1 && a < ARGMAPSIZE);

	rmfree(kernelmap, 8, a);
	c = rmalloc(kernelmap, 8);
	check("freed space is reusable", c == a);

	check("maps are separate",
	    (caddr_t)swapmap != (caddr_t)argmap &&
	    (caddr_t)argmap != (caddr_t)kernelmap);

	/*
	 * valloc() carves the tables out of physical memory by bumping one
	 * pointer upward, so the tables must come out in the order they are
	 * allocated, without overlapping, and aligned for their element
	 * type.  If any of that is wrong then a table silently shares
	 * storage with its neighbour, which shows up much later as a
	 * structure mysteriously changing underneath its owner.
	 */
	tables();
}

/*
 * The clock.
 *
 * startrtclock() programs the 8254 and unmasks IRQ0; this proves an
 * interrupt actually arrives, reaches vector 32, acknowledges the PIC and
 * returns -- the whole path, not just that the registers were written.  The
 * bound on the wait is a loop count, because the PIT is not a wall clock
 * under an emulator (kernel-porting.md section 4) and a wall-clock timeout
 * here would be a lie.
 */
extern	int	clkticks;
extern	int	irq0();
extern	int	hz;
extern	unsigned long	idt[];

/*
 * The clock.
 *
 * startrtclock() programs the 8254 and unmasks IRQ0.  Vector 32 must point
 * at the handler and must be an interrupt gate -- and then the interrupt is
 * switched on and a tick is REQUIRED to arrive, because a clock that is
 * wired but never fires is the failure a wiring check cannot see.
 *
 * That last step is not decoration.  The first version of this test took a
 * trap as soon as IRQ0 was unmasked, because the 8259 had never been
 * remapped and IRQ0 was delivered on vector 8, the double-fault vector.
 * pic_remap() fixed it; the two vector checks above are what now hold it
 * there, and they are the reason this can be switched on at all.
 */
static void
tfired(arg, a)
	caddr_t arg;
	int a;
{
	fired++;
	arg = arg; a = a;
}

/*
 * clocktest -- the interval timer, end to end.
 *
 * Four things are checked, in the order that makes each one meaningful:
 *
 *   1. splhigh()/splx() restore the interrupt state, because every later
 *      step depends on being able to turn interrupts off and back on.
 *   2. The IDT entry for IRQ0 points at the stub, is an interrupt gate,
 *      and the tick rate is the one hz says.
 *   3. A tick actually arrives: unmask, wait for clkticks to move.
 *   4. A timeout() queued before the wait actually fires from the
 *      interrupt path rather than from a direct softclock() call.
 *
 * (3) and (4) together cover the whole path: 8254, 8259, vector 32, the
 * stub, clkintr, the callout queue and the callback.
 *
 * HISTORY, kept because it is the reason the checks exist and because the
 * symptoms are worth recognising if they come back.
 *
 * The first version of this test took a trap as soon as IRQ0 was unmasked
 * with IF set.  The report said "type 8" -- the double-fault vector -- with
 * an eip near the end of clocktest(), and the words did not line up: code
 * looked like an eip, pc looked like a cs of 8.
 *
 * The diagnosis recorded at the time was that the 8259 had never been
 * remapped, so IRQ0 was still delivered on vector 8 -- the CPU's
 * double-fault vector -- where the stub expects an error code that an
 * interrupt does not push, putting every field after it a word out of
 * step.  That is consistent with what the checks above now show, and the
 * remap is demonstrably what makes them pass.
 *
 * pic_remap() in trap.c fixes it by moving the 8259 to vectors 0x20-0x2f,
 * which is where the first two checks above now hold it.  The "frame is
 * off by a word" theory in the older notes was a consequence of the same
 * fault, not a second one, and it is not something the current code does.
 *
 * If a "type 8" trap returns, check the IDT entry first, not the handler:
 * the vector check here is cheap and it is what distinguishes a remap that
 * did not happen from a frame that is genuinely misaligned.
 */
clocktest()
{
	int	off;
	int	(*fp)();	/* taking the address, NOT calling it */

	/*
	 * Interrupt state has to survive a splhigh()/splx() pair before
	 * anything else here means much: every driver and every piece of
	 * the buffer cache brackets its work that way, and if splx() does
	 * not put the state back then the kernel silently ends up running
	 * with interrupts off for the rest of its life.
	 *
	 * splhigh() used to return a constant 1 and splx() only re-enabled
	 * for 0, so the pair was a one-way trip.  Nothing caught it because
	 * the tick test below re-enables with a bare sti() of its own.
	 *
	 * Both directions are tested, and a nest.  splx() has to restore
	 * "off" as well as "on": 0 is what splhigh() returns when
	 * interrupts were already off, so splx(0) must leave them off.
	 */
	{
		extern int getflags();
		int	s;

		sti();
		check("interrupts are on before splhigh",
		    getflags() != 0);
		s = splhigh();
		check("splhigh reports they were on", (s & 1) != 0);
		check("splhigh leaves them off", getflags() == 0);
		splx(s);
		check("splx restores them", getflags() != 0);

		sti();
		s = splhigh();		/* on -> off, remembers "on" */
		check("the outer raise reports they were on", (s & 1) != 0);
		check("the outer raise leaves them off", getflags() == 0);
		{
			int	s2;

			s2 = splhigh();	/* off -> off, remembers "off" */
			check("the inner raise reports they were off",
			    (s2 & 1) == 0);
			check("the inner raise leaves them off",
			    getflags() == 0);
			splx(s2);	/* restore "off" */
			check("restoring off keeps them off",
			    getflags() == 0);
		}
		splx(s);		/* restore "on" */
		check("restoring on turns them back on",
		    getflags() != 0);
		s = spl0();
		check("spl0 reports they were on", (s & 1) != 0);
		check("spl0 leaves them on", getflags() != 0);
		splx(s);
		check("splx(spl0()) leaves them on", getflags() != 0);
	}

	/*
	 * The IDT entry for vector 32 (IRQ0).  A gate's offset is split
	 * across two words, low half first.
	 */
	off = ((unsigned)idt[32*2] & 0xffff)
	    | (((unsigned)idt[32*2+1] >> 16) << 16);
	fp = irq0;

	check("clock vector points at the handler", off == (int)fp);
	check("clock vector is an interrupt gate",
	    (((unsigned)idt[32*2+1] >> 8) & 0xff) == GATE_INT);
	check("clock is 100 Hz", hz == 100);

	{
		int	before, done, waited;

		/*
		 * A tick arrives.
		 */
		before = clkticks;
		startrtclock();
		sti();
		for (waited = 0; waited < 20000000 && clkticks == before; waited++)
			;
		cli();
		check("clock interrupt arrives", clkticks != before);

		/*
		 * And a timeout fires from that interrupt, not from a call
		 * to softclock(): queue one, let the clock run, and watch
		 * the count move.
		 */
		done = fired;
		timeout(tfired, (caddr_t)0, 1);
		sti();
		for (waited = 0; waited < 40000000 && fired == done; waited++)
			;
		cli();
		check("a timeout fires from the clock", fired != done);
	}
}

/*
 * The timeout queue.
 *
 * timeout() sorts an entry into the pending list and softclock() runs it
 * when its time arrives.  Both are 4.3BSD's; what is checked here is that
 * they work on this machine -- the list threads correctly, an entry comes
 * out in the right order, untimeout() removes it, and a due entry actually
 * runs and gets its argument.
 */
int	runcount;
int	runarg;


static void
ttick(arg, a)
	caddr_t arg;
	int a;
{
	runcount++;
	runarg = (int)arg;
	arg = arg; a = a;
}

callouts()
{
	register int s;

	check("timeout queue starts empty", calltodo.c_next == 0);

	s = splhigh();
	timeout(ttick, (caddr_t)0x1234, 5);
	timeout(ttick, (caddr_t)0x5678, 2);
	splx(s);

	/*
	 * The list is sorted by remaining time and c_time is the delta to
	 * the next entry, so the head is the soonest.
	 */
	check("timeout queue is sorted", calltodo.c_next != 0 &&
	    calltodo.c_next->c_time == 2);

	/* remove the far one and check the queue still holds one entry */
	s = splhigh();
	untimeout(ttick, (caddr_t)0x1234);
	splx(s);
	check("untimeout removes an entry",
	    calltodo.c_next != 0 && calltodo.c_next->c_next == 0);

	/* make the remaining entry due and run the queue */
	calltodo.c_next->c_time = 0;
	runcount = 0;
	runarg = 0;
	softclock((caddr_t)0, 0);
	check("a due timeout runs", runcount == 1);
	check("timeout gets its argument", runarg == 0x5678);
	check("queue is empty after running", calltodo.c_next == 0);
	/*
	 * Both callouts must be back on the free list.  They were freed in
	 * the order they came off the queue, so callfree need not point at
	 * callout[0]; what matters is that the list is ncallout long again.
	 */
	{
		register struct callout *p;
		register int n = 0;

		for (p = callfree; p != 0; p = p->c_next)
			n++;
		check("callouts returned to the free list", n == ncallout);
	}
}

tables()
{
	check("tables ascend through memory",
	    (caddr_t)swapmap < (caddr_t)argmap &&
	    (caddr_t)argmap < (caddr_t)kernelmap &&
	    (caddr_t)kernelmap < (caddr_t)callout);
	check("tables are word aligned",
	    ((unsigned)swapmap & 3) == 0 && ((unsigned)argmap & 3) == 0 &&
	    ((unsigned)kernelmap & 3) == 0 && ((unsigned)callout & 3) == 0);
	check("tables do not overlap",
	    (caddr_t)(swapmap + nswapmap) <= (caddr_t)argmap &&
	    (caddr_t)(argmap + ARGMAPSIZE) <= (caddr_t)kernelmap &&
	    (caddr_t)(kernelmap + nproc) <= (caddr_t)callout);
	check("callout table is sized",
	    ncallout != 0 && (caddr_t)callout != 0);

	/*
	 * The process table and the text table are 4.3BSD structures with a
	 * lot of fields between them, so a byte-order or width mistake in
	 * the headers would show up as an absurd sizeof.  Bracket them.
	 */
	check("process table follows callout",
	    (caddr_t)(callout + ncallout) <= (caddr_t)proc);
	check("process table is plausible",
	    sizeof(struct proc) >= 100 && sizeof(struct proc) <= 256);
	check("text table is plausible",
	    sizeof(struct text) >= 24 && sizeof(struct text) <= 128);
	check("tables still ascend",
	    (caddr_t)proc < (caddr_t)text);

	/*
	 * The filesystem and user headers are 4.3BSD's own, compiled here for
	 * the first time.  A width or layout mistake in them would show as an
	 * absurd sizeof, and a wrong sizeof for `struct user` would put the
	 * u area in the wrong place for every process that ever exists.
	 */
	check("u area is plausible",
	    sizeof(struct user) >= 512 && sizeof(struct user) <= 4096);
	check("inode is plausible",
	    sizeof(struct inode) >= 64 && sizeof(struct inode) <= 256);
	check("superblock is plausible",
	    sizeof(struct fs) >= 300 && sizeof(struct fs) <= 2048);
	printf("  direct=%d MAXNAMLEN=%d\n",
	    sizeof(struct direct), MAXNAMLEN);
	check("directory entry fits a 512-byte block",
	    sizeof(struct direct) <= 512);

	check("callout free list is threaded", callfree == callout);
	check("callout queue starts empty", calltodo.c_next == 0);

	callouts();
}

/*
 * swtch() gets tested before anything depends on it.
 *
 * Two stacks, one tiny coroutine: the test switches away and the coroutine
 * switches back.  If control returns to the line after the call and the
 * flag the coroutine set is visible, the saved and restored stack pointers
 * are right -- which is the whole of what swtch() promises, and the one
 * thing a scheduler cannot survive getting wrong quietly.
 */
struct pcb	sw_a, sw_b;
int		sw_flag;
int		sw_stack[256];

sw_entry()
{

	sw_flag = 1;
	pcbswitch(&sw_b, &sw_a);

	/* A switch back into a coroutine that has already switched away is
	 * a bug, not a condition: say so rather than looping silently. */
	sw_flag = 2;
	panic("swtch returned into a finished coroutine");
}

swtchtest()
{

	/*
	 * The entry point takes no arguments, which is why it can be primed
	 * with a bare address; a process that needs arguments has its stack
	 * set up for them, and that is procsetup()'s other business.
	 */
	sw_flag = 0;
	procsetup(&sw_b, (int)&sw_stack[256], sw_entry);
	pcbswitch(&sw_a, &sw_b);
	check("swtch switches stacks and returns", sw_flag == 1);

	/* And repeatably: a second switch into the same stack must not
	 * depend on anything left over from the first. */
	sw_flag = 0;
	procsetup(&sw_b, (int)&sw_stack[256], sw_entry);
	pcbswitch(&sw_a, &sw_b);
	check("swtch can be used again", sw_flag == 1);
}

/*
 * schedtest -- the scheduler, exercised at boot by a process.
 *
 * Three kernel processes, one clock-driven channel.  Each counts to three,
 * sleeping between counts; the clock wakes everyone sleeping on the channel
 * every other tick.  What is being tested is the whole chain: clock
 * interrupt -> timeout -> wakeup -> setrq -> sched -> swtchto, twice over per
 * process, with three processes interleaved rather than run in turn.
 *
 * The interleaving is the point.  A scheduler that ran each process to
 * completion would pass a counter test just as well; the order string is
 * what distinguishes them.
 *
 * This used to be called from main() with a bounded scheduler() that
 * returned when the last test process exited -- convenient for a boot-time
 * check and a lie about what a scheduler is.  It now runs inside the init
 * process, after process 0 has become sched() for good, so the machinery
 * under test is the machinery the system runs on.
 */
#define	NDEMO	3

/*
 * curpri is 4.3BSD's, declared in systm.h as a char.  This file used to
 * declare it here as an int, because the port's systm.h was a hand-written
 * subset that omitted it; taking upstream's header made the disagreement a
 * compile error, which is the header doing its job.
 */
extern	struct	proc *procalloc();
extern	struct	proc *kernfork();
extern	struct	pcb pcbtab[];
extern	int	kstack[][KSTACKSZ];	/* kern_synch.c: saved kernel context per process */

caddr_t	demochan;			/* the channel, which is this address */
int	demo_counts[NDEMO];
int	demo_wakeups;
int	demo_order[NDEMO * 4];
int	demo_norder;
int	demo_ticks;
int	demo_badpri;			/* wakes that disturbed p_pri */
int	demo_badid;			/* wrong u area for the process */
int	demo_badval;			/* what it became */
int	nuserret_at_user;		/* kern hook count when ring 3 began */
struct proc *demo_proc[NDEMO];		/* the slot each id was forked as */

/*
 * demotick -- one clock callback: wake the sleepers, then re-arm.
 *
 * The re-arm is inside the callback rather than beside the first
 * timeout() call because a timeout is one-shot here, as it is in 4.3BSD.
 */
demotick()
{

	demo_ticks++;
	wakeup((caddr_t)&demochan);
	timeout(demotick, (caddr_t)0, 2);
}

/*
 * probeexit -- a child that does nothing but die, with a known status.
 *
 * Used by the rusage lifecycle test.  The value is deliberately not zero and
 * not one of the demo's statuses, so it cannot be confused with them.
 */
#define	PROBE_RV	0x3c		/* 60, an arbitrary but distinctive value */

probeexit()
{

	exit(PROBE_RV);
}

/*
 * onlist -- is p on the process list headed by *head?
 *
 * The three lists -- allproc, zombproc, freeproc -- are singly linked
 * through p_nxt, doubly through p_prev.  A process that is on none of them
 * is unreachable by every walker in the kernel, and a process that is on two
 * of them is two entries in one list and a corruption everywhere.
 */
onlist(head, p)
	struct proc *head, *p;
{
	register struct proc *q;

	for (q = head; q != 0; q = q->p_nxt)
		if (q == p)
			return (1);
	return (0);
}

/*
 * pexit -- a demo process is done.
 *
 * This is kern_exit.c's exit(), not a hand-rolled zombie: the process marks
 * itself SZOMB, its children are reparented, its parent is woken, and it
 * switches away for good.  The demo's own bookkeeping is the exit code,
 * which wait() reads back.
 *
 * (An older comment here said the process "marks itself dead" because there
 * was "no parent to notify and no zombie list to be on".  That was true
 * before kern_exit.c existed; it is not true now, and the two accounts sat
 * one above the other.)
 */
pexit(id)
	int id;
{

	demo_order[demo_norder++] = -u.u_procp->p_pid;	/* negative: exited */
	exit(id + 1);
}

demo_body(id)
	int id;
{
	register int n;

	/*
	 * Identity first: the u area in use must be this process's.
	 *
	 * This used to say "demo id N is process id N+1" and compare against
	 * &proc[id+1], which was true while the test ran in process 0 and
	 * took slots 1, 2, 3.  It now runs in init, which is itself slot 1,
	 * so the children are slots 2, 3 and 4 -- the slotted assumption was
	 * demoland's, and it is gone.  The slot is recorded when the process
	 * is forked, which is the only place that knows it.
	 */
	if (u.u_procp != demo_proc[id])
		demo_badid++;

	for (n = 0; n < 3; n++) {
		demo_counts[id]++;
		if (n == 2)
			break;
		sleep((caddr_t)&demochan, PRIBIO);
		/*
		 * A wakeup must not disturb the priority the sleeper asked
		 * for, and must not change which process we are.  If it
		 * does, the setrq() that wakeup runs puts the process on a
		 * queue indexed by a garbage value -- which is how the
		 * first version of this scheduler ended up on qs[-18].
		 */
		if (u.u_procp != demo_proc[id])
			demo_badid++;
		if (u.u_procp->p_pri != PRIBIO) {
			demo_badpri++;
			demo_badval = u.u_procp->p_pri;
		}
		demo_order[demo_norder++] = id;
	}
	pexit(id);
}

demo0() { demo_body(0); }
demo1() { demo_body(1); }
demo2() { demo_body(2); }

schedtest()
{
	register int i;
	register int ok;
	int	cdir0;
	static int (*entries[])() = { demo0, demo1, demo2 };

	DT("\nscheduler self-test\n");

	/*
	 * The current directory's reference count before any child exists.
	 * fork() raises it for the child (the child has a copy of this u
	 * area, holding the same inode pointer) and exit() drops it again,
	 * so after every child is reaped the count must be exactly where it
	 * started.  A fork without the raise, or an exit without the drop,
	 * is an inode that is freed while the root directory is still in
	 * use -- or one that never is freed at all.
	 */
	cdir0 = u.u_cdir ? u.u_cdir->i_count : -1;

	/*
	 *	NO rqinit() HERE, and this is the fix for the remrq panic.
	 *
	 *	It used to call it, and that was correct when this test was the
	 *	only thing that ever touched the run queues: the queues were
	 *	uninitialised memory and the test wanted them as sentinels
	 *	pointing at themselves.
	 *
	 *	main() now calls rqinit() before anything is queued, which is
	 *	where 4.3BSD does it and where it is safe -- nothing is on a
	 *	queue yet.  By the time this test runs, init and the pageout
	 *	daemon ARE on queues, and rqinit() resets every sentinel to
	 *	point at itself without clearing whichqs.  Both processes are
	 *	orphaned from their queues while whichqs still claims those
	 *	queues are occupied, so the next sched() takes
	 *	qs[q].ph_link -- the sentinel -- and remrq() on it panics:
	 *
	 *		rqinit: DISCARD q 12 head 320720 (whichqs 1000)
	 *		panic: remrq
	 *		  pid 0 () stat 3 pri 0
	 *
	 *	Measured, and the "pid 0" in that message is u.u_procp -- the
	 *	process that happened to be running -- not the one being
	 *	removed, which is what sent me looking in the wrong place.
	 */

	/*
	 * A process's rusage block, end to end, on a child that does nothing
	 * but die.  This is the lifecycle 4.3BSD describes and a boot test
	 * can actually observe:
	 *
	 *	exit()  mallocs p_ru while the dying process's u area is still
	 *	        current, and copies u_ru into it -- after that the u
	 *	        area belongs to whoever runs next;
	 *	zombie  keeps it, so the parent can read the figures;
	 *	wait()  copies it out, adds it to the parent's cumulative
	 *	        children's usage, and frees it.
	 *
	 * A block that is never allocated loses the rusage silently; a block
	 * that is never freed leaks one per process the system ever runs.
	 */
	{
		extern struct proc *kernfork();
		extern int wait1();
		extern probeexit();
		register struct proc *pp;
		register int nzomb, noru, seen;

		pp = procalloc();
		if (pp != 0) {
			kernfork(pp, probeexit, 0);
			pp->p_pri = PRIBIO;
			pp->p_usrpri = PRIBIO;
			pp->p_link = 0;
			pp->p_rlink = 0;
			setrq(pp);

			/*
			 * Let it run.  PRIBIO is better than this process's
			 * PUSER, so it goes first; it exits immediately and
			 * is a zombie before this returns.
			 */
			{
				extern userret();
				extern int runrun;

				runrun = 1;
				userret();
			}

			nzomb = noru = seen = 0;
			{
				register struct proc *q;

				for (q = zombproc; q != 0; q = q->p_nxt) {
					nzomb++;
					if (q == pp)
						seen = 1;
					if (q->p_ru == (struct rusage *)0)
						noru++;
				}
			}
			check("a dead child is on zombproc", seen == 1);
			check("a dead child keeps its rusage block", noru == 0);
			if (seen != 1 || noru != 0)
				DT("        %d zombies, %d without rusage\n",
				    nzomb, noru);

			if (wait1(0) == 0) {
				check("the probe child's status comes back",
				    u.u_r.r_val2 == PROBE_RV);
				check("reaping frees its rusage block",
				    pp->p_ru == (struct rusage *)0);
				if (pp->p_stat != 0)
					DT("        slot still stat %d\n",
					    pp->p_stat);
			} else {
				check("the probe child could be reaped", 0);
			}
		}
	}

	/*
	 * The processes are created through kern_exit.c's procsetup(), which
	 * is the process-table half of fork(): the slot, the parent link,
	 * the sibling chain and the id.  What it does not do is create an
	 * address space, because there is only one and nothing yet to
	 * separate.
	 */
	for (i = 0; i < NDEMO; i++) {
		register struct proc *p;

		p = procalloc();
		if (p == 0) {
			check("the process table had room for the demo", 0);
			break;
		}
		kernfork(p, entries[i], 0);
		p->p_pri = PRIBIO;
		p->p_usrpri = PRIBIO;
		p->p_link = 0;
		p->p_rlink = 0;
		demo_proc[i] = p;
		setrq(p);
	}

	/*
	 * The process table's list discipline, asserted where it is
	 * cheapest to get wrong: a forked process must be reachable from
	 * allproc (or nothing that walks the table can find it) and must
	 * not yet be a zombie.
	 */
	{
		register int onall = 0, onzomb = 0;

		for (i = 0; i < NDEMO; i++) {
			if (onlist(allproc, demo_proc[i]))
				onall++;
			if (onlist(zombproc, demo_proc[i]))
				onzomb++;
		}
		check("every forked process is on allproc", onall == NDEMO);
		check("no live process is on zombproc", onzomb == 0);
	}
	curpri = PUSER;

	/*
	 * The clock driver is already running from startup(); this only adds
	 * the callback that turns ticks into wakeups.
	 */
	timeout(demotick, (caddr_t)0, 2);

	/*
	 * Yield, then reap.
	 *
	 * The yield is swtch() -- 4.3BSD's own idiom for a runnable process
	 * that wants to give the processor away: put yourself on a run
	 * queue, call swtch(), and you come back when the scheduler picks
	 * you again.  The children are at PRIBIO, which is better than this
	 * process's PUSER, so they run first; when the last of them exits
	 * this process is the only thing left on a queue and sched() runs it.
	 *
	 * This replaces a plain wait()-as-yield: wait() would sleep, and a
	 * process asleep on its children is not exercising anything a
	 * scheduler does for a runnable process -- it is exercising sleep
	 * and wakeup.  Now both are tested, in the order a real parent hits
	 * them.
	 */
	{
		extern userret();
		extern int runrun, hardticks;
		register int iv0, rr, tk0, tk;

		/*
		 * Yield the way the system does it: raise the flag the clock
		 * raises, and call the return-to-user hook.  This is the real
		 * path -- the same function syscall_entry calls before every
		 * iret -- not a yield built for the test, so what is being
		 * checked is the mechanism the machine runs on.
		 */
		iv0 = u.u_ru.ru_nivcsw;
		tk0 = hardticks;
		runrun = 1;
		userret();
		rr = runrun;
		tk = hardticks;

		check("a yielding process gets its processor back",
		    u.u_procp == &proc[1]);
		check("the return-to-user hook counts its switch",
		    u.u_ru.ru_nivcsw > iv0);
		/*
		 * runrun must be consumed, or every later return to user
		 * mode switches for no reason -- a system that thrashes its
		 * run queue forever.
		 *
		 * BUT a clock tick between userret() clearing it and the
		 * read above sets it again, legitimately: roundrobin() raises
		 * runrun every hz/10 precisely so the next return to user
		 * mode preempts.  That is correct behaviour and it looks
		 * exactly like the bug.  This check failed on correct code
		 * about one run in three before hardticks existed, which is
		 * the worst kind of test: it teaches the reader to re-run
		 * rather than to look.
		 *
		 * So the assertion is conditional on the evidence: a tick
		 * that intervened excuses a re-set, and says so.  No tick,
		 * no excuse.
		 */
		if (rr == 0 || tk != tk0) {
			check("runrun is consumed, not left set", 1);
			if (rr != 0)
				DT("        (runrun re-raised by a clock tick; %d ticks during the yield)\n",
				    tk - tk0);
		} else {
			check("runrun is consumed, not left set", 0);
			DT("        runrun still %d after the hook, no tick intervened\n",
			    rr);
		}
	}

	/*
	 * All three are children of this process, so each wait() finds one
	 * to reap and the fourth is the ECHILD check below.
	 */
	{
		extern int wait1();
		register int reaped, status;

		reaped = 0;
		status = 0;
		for (i = 0; i < NDEMO; i++)
			if (wait1(0) == 0) {
				reaped++;
				status += u.u_r.r_val2;
			}
		check("wait reaps every child", reaped == NDEMO);
		check("wait returns each child's exit status",
		    status == 1 + 2 + 3);
		if (reaped != NDEMO || status != 6)
			DT("        reaped %d, status sum %d\n",
			    reaped, status);
		check("wait with no children says ECHILD", wait1(0) == 10);
		{
			/*
			 * The test processes' slots are empty again.  This used
			 * to count the live entries in the whole table and
			 * expect one -- correct while the test ran in process 0
			 * and was the only process in the system.  It now runs
			 * in init, so process 0 and init are both live and
			 * legitimately so; the question is about the test's own
			 * children, and it is asked about their slots.
			 */
			register int live = 0, onall = 0, onzomb = 0;

			for (i = 0; i < NDEMO; i++) {
				if (demo_proc[i] != 0 && demo_proc[i]->p_stat != 0)
					live++;
				if (onlist(allproc, demo_proc[i]))
					onall++;
				if (onlist(zombproc, demo_proc[i]))
					onzomb++;
			}
			check("the test processes' slots are empty again", live == 0);
			/*
			 * A reaped slot must be on no list at all.  Off allproc
			 * or wait() would find it again; off zombproc or
			 * newproc()'s pid scan walks a freed slot and reads
			 * whatever the next process to take it has written.
			 */
			check("reaped slots are off allproc", onall == 0);
			check("reaped slots are off zombproc", onzomb == 0);
		}
	}

	/*
	 * Every test process is gone and this one has its processor back.
	 * What the counters should say: each process ran its body three
	 * times, so nine counts in total, and each got there through two
	 * sleeps, so six wakeups.
	 */
	ok = 1;
	for (i = 0; i < NDEMO; i++)
		if (demo_counts[i] != 3)
			ok = 0;
	check("three processes each ran to three", ok);
	if (!ok)
		DT("        counts %d %d %d\n",
		    demo_counts[0], demo_counts[1], demo_counts[2]);

	check("every sleep was woken", demo_norder >= 6);
	/*
	 * Two ticks, not three: the wakeup is a broadcast, so one tick moves
	 * all three processes and the demo needs only two of them however
	 * many processes there are.  An assertion of "at least three" was
	 * written from the number of processes rather than from how the
	 * channel works, and failed a scheduler that was behaving.
	 */
	check("the clock did the waking", demo_ticks >= 1);
	check("processes exited, leaving the scheduler", demo_norder > 6);

	/*
	 * Interleaving: the first two recorded events must be different
	 * processes.  A scheduler that ran one process to completion would
	 * record the same id twice.
	 */
	check("processes were interleaved, not run in turn",
	    demo_norder >= 2 && demo_order[0] != demo_order[1]);

	/*
	 * And a priority survives a sleep.  This is the invariant the
	 * first scheduler broke without noticing: p_pri came back as -72,
	 * -73 and +119 instead of PRIBIO, and setrq() trusted it.
	 */
	check("each process runs with its own u area", demo_badid == 0);
	/*
	 * And a priority survives a sleep.
	 *
	 * This failed for a long time with p_pri coming back as 124, 125 or
	 * 126 where sleep() had stored PRIBIO.  It was not the scheduler:
	 * "rp->p_pri = pri" is an assignment between two memory operands,
	 * and ccom emitted the memory-to-memory move the machine does not
	 * have, which the assembler encoded as a move from a register.  The
	 * value was right where it was written and wrong where it was read,
	 * which is exactly what that looks like.
	 */
	check("a wakeup leaves the sleeper's priority alone",
	    demo_badpri == 0);
	if (demo_badpri)
		DT("        %d wakes left p_pri at %d, not PRIBIO\n",
		    demo_badpri, demo_badval);
	/*
	 * And the range the scheduler actually saw.
	 *
	 *	MISCTODO carried a worry that p_pri "drifts upward" -- it was
	 *	seen at 119 and 120 where sleep() had stored PRIBIO (20) --
	 *	and that a value drifting far enough would index past qs[].
	 *	The measurement says the worry was a misreading and the bound
	 *	is safe, and both halves are asserted so neither has to be
	 *	re-derived:
	 *
	 *	  - setrq() records the low and high priority it was ever
	 *	    given, and the high one must be inside the table.  qix is
	 *	    p_pri/PPQ with PPQ = 128/NQS = 4, so the largest index a
	 *	    char can produce is 127/4 = 31, which is NQS-1 exactly.
	 *	    It cannot go past the end while p_pri is a char at all.
	 *
	 *	  - 119 and 120 are not a drift, they are setpri()'s answer.
	 *	    A process returning to user mode gets
	 *	    `p_pri = p_usrpri' (4.3BSD vax/trap.c:159, and this
	 *	    port's userret()) and p_usrpri is computed from cpu use:
	 *	    (p_cpu & 0377)/4 + PUSER + 2*nice, plus 8 more when the
	 *	    resident set is over its limit.  With p_cpu at its maximum
	 *	    that is 63 + 50 = 113, and 121 with the rss term -- which
	 *	    is where the numbers came from.  The demo's own check
	 *	    catches the real defect, which was a memory-to-memory
	 *	    move in the sleep() path, and it passes now.
	 */
	{
		extern int pri_lo, pri_hi, pri_n, pri_clamp;
		register int worst;

		worst = 127 / (128 / NQS);
		DT("        p_pri seen by setrq: %d..%d over %d, worst index %d of %d\n",
		    pri_lo, pri_hi, pri_n, worst, NQS);
		check("no priority was clamped by the scheduler",
		    pri_clamp == 0);
		check("the highest priority a char can hold fits the queues",
		    worst < NQS);
		check("every priority the scheduler saw was in range",
		    pri_lo >= 0 && pri_hi < 128);
		/*
		 * And the arithmetic behind "it cannot drift out of range",
		 * computed rather than observed: setpri()'s worst case is a
		 * process with p_cpu at its maximum and its resident set
		 * over the limit --
		 *
		 *	(0377)/4 + PUSER + 2*4  =  63 + 50 + 8  =  121
		 *
		 * -- which is under the clamp at 127, and 127 is under the
		 * 128 that a char and the queue table can both hold.  So
		 * the only way p_pri leaves the table is a value written
		 * without going through setpri(), which is what the
		 * no-clamp check above would catch.
		 */
		check("setpri's worst case fits in a char and in the queues",
		    (0377)/4 + PUSER + 2*4 <= 127 &&
		    127/(128/NQS) < NQS);
	}
	if (demo_norder >= 2)
		DT("        order %d %d ... %d events, %d ticks\n",
		    demo_order[0], demo_order[1], demo_norder, demo_ticks);

	/*
	 * The inode accounting is back where it started, so every fork's
	 * i_count++ was matched by its exit's iput().  Skipped when there is
	 * no root mounted, in which case u_cdir is NULL and there is nothing
	 * to count.
	 */
	if (cdir0 >= 0) {
		check("fork and exit balance the current directory count",
		    (int)u.u_cdir->i_count == cdir0);
		if ((int)u.u_cdir->i_count != cdir0)
			DT("        i_count %d, was %d\n",
			    (int)u.u_cdir->i_count, cdir0);
	}
}


/*
 * initproc -- process 1, the first real process.
 *
 * 4.3BSD's main() makes init with newproc() and the child, having "returned"
 * from the fork with 1, goes on to copy the init code out and run it.  Here
 * the child is primed to start at this function (see kernfork()), so this is
 * where that continuation lives.
 *
 * Two things happen, in this order, and the order matters:
 *
 *   - the scheduler test, which needs to fork, sleep and wait like any other
 *     process.  It used to run in main() with a scheduler that returned when
 *     the last test process exited; now process 0 is the scheduler for good
 *     and this is an ordinary process being scheduled.
 *   - the verdict, then ring 3.
 *
 * Init exiting is a halt here rather than 4.3BSD's panic("init died"): there
 * is nothing to respawn it from yet, and the ring-3 program's exit is what
 * prints the final verdict.  When there is a real init and a filesystem to
 * exec it from, this becomes the panic.
 */
initproc()
{
	extern int checks, failed;
	extern int clkticks;
	extern struct timeval time;	/* kernel.h, via time.h */
	extern int tick;		/* sys/conf/param.c: usec per interrupt */
	int t0sec, t0usec, dt0;
	unsigned c0;

	/*
	 * Snapshot the clock before the scheduler test, which is the only
	 * stretch of the boot that runs long enough for the tick to be
	 * observed: it sleeps repeatedly, so several ticks pass.  hardclock()
	 * is supposed to advance the time of day by one `tick' per interrupt
	 * -- 4.3BSD's BUMPTIME -- and a kernel whose clock fires but whose
	 * time never moves cannot support timeouts, so this is worth pinning.
	 *
	 * BOTH READS MUST BE ATOMIC WITH RESPECT TO THE TICK, and the first
	 * version of this was not.  clkintr() does `clkticks++' and *then*
	 * calls hardclock(), which bumps `time'.  So a tick landing between
	 * the two reads below leaves clkticks one ahead of time, dt one tick
	 * short, and the comparison fails on a machine that is entirely
	 * correct.  The comment here used to call the inequality "a coarse
	 * lower bound"; it was not one -- it is a comparison in which the two
	 * sides can be read on opposite sides of an interrupt, and it failed
	 * about one boot in twenty-four when the gate ran twenty-four
	 * machines at once.  Measured, twice, before the cause was found.
	 *
	 * splhigh() around each pair is what makes them a snapshot rather
	 * than two samples.  It is the smallest fix: the numbers being
	 * compared are the kernel's own, and only the reading of them was
	 * racing.
	 */
	{
		register int s;

		s = splhigh();
		dt0 = time.tv_sec * 1000000 + time.tv_usec;
		c0 = clkticks;
		splx(s);
	}

	schedtest();

	{
		register int dt, dt1;
		register unsigned c1;
		register int s;

		s = splhigh();
		dt1 = time.tv_sec * 1000000 + time.tv_usec;
		c1 = clkticks;
		splx(s);

		dt = dt1 - dt0;
		check("the tick advanced the time of day", dt > 0);
		check("the clock ran during the test", c1 > c0);
		/*
		 * One `tick' of usec per interrupt, so the elapsed time must
		 * account for at least the interrupts counted.  Still an
		 * inequality rather than an equality, because adjtime(2) may
		 * lengthen or shorten a tick, but now both sides come from one
		 * snapshot and the comparison is a statement about the clock
		 * instead of about where the interrupt happened to land.
		 */
		check("time advanced by at least a tick per interrupt",
		    dt >= (int)(c1 - c0) * tick);
		/*
		 *	AND THE TICK IS CHARGED TO THE PROCESS.
		 *
		 *	hardclock() bumps u_ru.ru_utime for a tick that
		 *	interrupted ring 3 and ru_stime otherwise.  Nothing did
		 *	that before, so getrusage, wait3's rusage and ps's
		 *	TIME column all reported zero for every process --
		 *	while all the plumbing they read was already in place.
		 *
		 *	Asserted here, by calling hardclock() with each mode,
		 *	because this is the only place that can tell the two
		 *	apart from the outside: a spurious pass in userland
		 *	would also pass if the flags were swapped or if only
		 *	one arm ran.
		 */
		{
			extern hardclock();
			long u0, s0;
			register int s2;

			u0 = u.u_ru.ru_utime.tv_usec +
			    u.u_ru.ru_utime.tv_sec * 1000000L;
			s0 = u.u_ru.ru_stime.tv_usec +
			    u.u_ru.ru_stime.tv_sec * 1000000L;

			s2 = splhigh();
			hardclock(1);		/* as if it interrupted ring 3 */
			hardclock(0);		/* as if it interrupted the kernel */
			splx(s2);

			check("a user-mode tick is charged to user time",
			    u.u_ru.ru_utime.tv_usec +
			    u.u_ru.ru_utime.tv_sec * 1000000L > u0);
			check("a kernel-mode tick is charged to system time",
			    u.u_ru.ru_stime.tv_usec +
			    u.u_ru.ru_stime.tv_sec * 1000000L > s0);
			if (u.u_ru.ru_utime.tv_usec +
			    u.u_ru.ru_utime.tv_sec * 1000000L == u0)
				DT("        utime unchanged: %ld\n", u0);
		}
		if (dt < (int)(c1 - c0) * tick)
			DT("        %d usec for %d ticks of %d\n",
			    dt, c1 - c0, tick);
	}

	/*
	 * The ring-3 phase: a child process, not this one.
	 *
	 * 4.3BSD's init forks the first program, waits for it, and reports.
	 * Running it here instead would leave exit() with no parent to
	 * notify and no process to switch away to, which is why the earlier
	 * version had to print a verdict from inside the exit handler.  Now
	 * exit() is the real one: the child becomes a zombie, this process is
	 * woken from wait(), and the status comes back the way a shell gets
	 * it.
	 */
	{
		extern struct proc *kernfork();
		extern struct proc *procalloc();
		extern int wait1();
		extern userprog();
		extern int nuserret, nuserret_at_user;
		extern int user_exit_code;
		extern int nexits;
		register struct proc *up;
		int userpid, reap0;

		up = procalloc();
		if (up == 0) {
			printf("no room in the process table for the user program\n");
			halt();
		}
		/*
		 * The console on descriptors 0, 1 and 2 BEFORE the process
		 * is created, because the descriptors live in the u area and
		 * the child gets a *copy* of it.  Opening them afterwards left
		 * the child with three NULL descriptors: write(2) then failed
		 * GETF with EBADF, and the boot transcript stopped after the
		 * frame checks.  (See consolefds() in init_main.c for why the
		 * descriptors were never needed until write(2) became real.)
		 */
		{
			extern int consolefds();

			check("the console is on descriptors 0, 1 and 2",
			    consolefds() == 0 && u.u_ofile[0] != NULL &&
			    u.u_ofile[1] != NULL && u.u_ofile[2] != NULL);
		}
		kernfork(up, userprog, 0);
		up->p_pri = PRIBIO;
		up->p_usrpri = PRIBIO;
		up->p_link = 0;
		up->p_rlink = 0;
		setrq(up);

		nuserret_at_user = nuserret;

		/*
		 * The console on descriptors 0, 1 and 2, before the program
		 * that will read and write them starts.
		 *
		 * 4.3BSD's init opens these itself and passes them on; nothing
		 * here did, and it did not show, because this port's write(2)
		 * refused every descriptor but 1 and 2 and wrote to the UART
		 * directly -- the descriptors were decoration.  With the real
		 * write(2) they are not decoration: a program with no
		 * descriptor cannot write, and /bin/sh moves its own output to
		 * fd 11 (`Ldup(dup(2), OTIO)' in exfile()) so that a command's
		 * output can be redirected without disturbing the shell's.
		 *
		 * namei_path returns a locked inode with a reference held for
		 * the caller; each descriptor takes its own, and the caller's
		 * is dropped at the end, so the count is the three descriptors.
		 */
		DT("\nentering ring 3\n");

		/*
		 * Wait for it.  This sleeps, so the scheduler runs the child;
		 * the child's exit wakes this process, and the status is
		 * 4.3BSD's encoding -- exit(0) arrives as 0.
		 */
		/*
		 *	Wait for THIS child, not for any child.
		 *
		 *	wait1() takes the first reportable child, and after
		 *	exit() starts handing a dying process's children to init
		 *	(4.3BSD's handoff, kern_exit.c:146), "any child" can be
		 *	somebody else's: the user program forks a child of its
		 *	own, and when that parent dies the grandchild is
		 *	reparented to process 1 -- which is this process.  A
		 *	plain wait1(0) then reported the GRANDCHILD, and the two
		 *	checks below ("the slot is empty again", "on no process
		 *	list") failed on a kernel that had done exactly what
		 *	upstream does.  That is the failure that got the handoff
		 *	reverted once, and it was this harness at fault.
		 *
		 *	So the loop is 4.3BSD init's own idiom --
		 *	`while ((xpid = wait()) != pid)' in single() -- and
		 *	each turn reaps whatever child it is given, which is
		 *	the handoff working rather than being tolerated.
		 */
		/*
		 *	How much memory the reaper had BEFORE the wait, so the
		 *	check below can ask whether reaping changed it.  The
		 *	absolute number is not the question: a process forked
		 *	from process 0 starts with an empty window and may
		 *	legitimately have no pages yet.
		 */
		{
			extern int pmap_slotpages();

			reap0 = pmap_slotpages(u.u_procp->p_ndx);
		}
		userpid = up->p_pid;
		for (;;) {
			if (wait1(0) != 0) {
				printf("KERNEL FAIL: the user program was not reaped\n");
				halt();
			}
			if (u.u_r.r_val1 == userpid)
				break;
			/*
			 *	Somebody else's child, reaped on its behalf.
			 *	nexits is NOT bumped: that counts processes
			 *	that ran the user program to the end, and a
			 *	reparented orphan did not.
			 */
		}

		/*
		 * 4.3BSD's exit(2) passes the low byte and shifts it up by
		 * eight, so a status of 0 arrives as 0 and one of 1 as 256.
		 */
		user_exit_code = u.u_r.r_val2 >> 8;
		printf("\nring 3: user program exited %d\n", user_exit_code);

		/*
		 * The ring-3 program reached exit(), so its write() returned
		 * to user mode through the hook in locore.s.  If the counter
		 * did not move, the call site is not on the path -- which a
		 * passing scheduler test would not reveal, because that test
		 * calls userret() directly.
		 */
		check("the syscall return path reaches the hook",
		    nuserret > nuserret_at_user);

		/*
		 * The child is gone through the real path: exit() made it a
		 * zombie, wait1() reaped it, and the slot it held is empty and
		 * on no list.
		 *
		 * (An earlier version of this check looked at ru_nivcsw, on
		 * the theory that being woken was a context switch.  It is
		 * not -- 4.3BSD counts only *involuntary* switches there, and
		 * a parent woken by its child's exit is a voluntary one.  The
		 * check failed, correctly, and the lesson is that a counter
		 * has to be read for what it counts.)
		 */
		check("the user program's slot is empty again", up->p_stat == 0);
		check("and it is on no process list",
		    !onlist(allproc, up) && !onlist(zombproc, up));
		/*
		 * And the REAPER still owns its own memory.
		 *
		 *	Reaping a zombie hands back the CHILD's window.  The
		 *	first version of vrelvm() took the process from
		 *	u.u_procp -- upstream's shape, where the caller is
		 *	always releasing itself -- and wait1() is not that
		 *	caller: there u.u_procp is the parent.  So the reaper
		 *	freed its OWN address space and left the child's
		 *	allocated, and every program the shell ran afterwards
		 *	faulted at address 0 or read kernel memory as its own.
		 *
		 *	This check is one line and it would have caught it
		 *	immediately: after a wait, the waiting process must
		 *	still have pages.
		 */
		{
			extern int pmap_slotpages();

			check("the process that reaped still has its memory",
			    pmap_slotpages(u.u_procp->p_ndx) >= reap0);
			if (pmap_slotpages(u.u_procp->p_ndx) < reap0)
				DT("        reaper had %d pages, now %d\n",
				    reap0,
				    pmap_slotpages(u.u_procp->p_ndx));
		}
		/*
		 * 42, because the user program ends by calling
		 * execv("/execprog", 0) and that program returns 42.  The
		 * status arriving at all is the proof the image swap worked:
		 * exec() never returns, so this number was produced by the
		 * *new* program, reached through the new image's own crt0 and
		 * exit().
		 *
		 * On an installed system there is no /execprog, so the same
		 * program execs /etc/init instead and this status is init's --
		 * which is whatever shutdown(8) made it.  The check is about
		 * the test medium, so it skips where the medium is not.
		 *
		 * That distinction was invisible until a machine was shut
		 * down: the summary below is printed when init exits, so it
		 * is the *first* time these checks are seen at all, and a
		 * freshly installed disk reported
		 *
		 *	FAIL  the exit status comes from the exec'd program
		 *	KERNEL FAIL: 1 check(s) failed
		 *
		 * as its last words before halting.  Nothing was wrong with
		 * the disk; the harness was asking the test image's question
		 * of a system that is not the test image.
		 */
		if (execprog_present)
			check("the exit status comes from the exec'd program",
			    user_exit_code == 42);
		else
			skip("the exit status comes from the exec'd program",
			    "no /execprog to return 42");

		/*
		 * The user program forked.  Two exits means two processes ran
		 * to the end of the same program: the parent, and a child it
		 * made with syscall 2.  One exit would mean fork returned 0 to
		 * the caller and no child was ever created or scheduled --
		 * which is exactly what a silently failing fork looks like
		 * from the outside, because the parent then takes the child's
		 * branch and the transcript still shows a process ending.
		 */
		check("the user program forked a second process", nexits >= 2);
		if (nexits < 2)
			DT("        only %d exit(s) from ring 3\n", nexits);
	}

	{
#if defined(SELFTEST) && !defined(NOSELFTEST)
		printf("\nkernel checks: %d run, %d failed\n", checks, failed);
		if (failed)
			printf("KERNEL CHECKS FAIL\n");
		else
			printf("KERNEL CHECKS PASS\n");

		sectiondone();
		printf("%d checks, %d failed\n", checks, failed);
#endif
		/*
		 * 42, not 0, on the *test medium*: the user program ends by
		 * exec'ing /execprog, and that program returns 42.  exec()
		 * never returns, so a status of 42 can only come from the new
		 * image running to its own exit() -- which is the end-to-end
		 * proof of the image swap.
		 *
		 * Where there is no /execprog the status is some other
		 * program's and says nothing about the swap, so the verdict
		 * rests on the checks alone.  This is not a relaxation for
		 * convenience: demanding 42 of a system that has no program
		 * able to return it made every installed disk end a clean
		 * shutdown with
		 *
		 *	KERNEL FAIL: exit status 0, expected 42
		 *
		 * which is the last thing a new user sees and the worst
		 * possible thing to leave them with.  The medium's own boot
		 * still requires 42, because it has the program.
		 */
		/*
		 *	Which interrupt lines have actually fired.  A driver
		 *	that was set up and a driver whose line has fired are
		 *	different claims, and this is where the second one is
		 *	answered -- before the machine halts, so the console
		 *	carries it whether the boot passed or failed.
		 */
		{
			extern intr_report();

			(void)intr_report();
		}
		if (failed != 0)
			printf("KERNEL FAIL: %d check(s) failed\n", failed);
		else if (execprog_present && user_exit_code != 42)
			printf("KERNEL FAIL: exit status %d, expected 42\n",
			    user_exit_code);
#if defined(SELFTEST) && !defined(NOSELFTEST)
		else
			printf("KERNEL PASS\n");
#endif
	}
	halt();
}

/*
 * userprog -- the child that runs the first user program.
 *
 * This is 4.3BSD's "return goes to loc. 0 of user init": the process made by
 * fork starts here, copies the program template into the user region and
 * enters ring 3.  It never comes back -- exit() is a system call and a dying
 * process does not return -- so the statement after run_user() is a finding
 * rather than a path.
 */
userprog()
{

	if (run_user() != 0) {
		printf("KERNEL FAIL: no memory for the user program\n");
		exit(1);
	}
	printf("KERNEL FAIL: ring 3 did not reach exit()\n");
	exit(1);
}

/*
 * A structure reached through a pointer, with byte fields at the offsets
 * struct proc uses.  p_pri is a char at offset 21, and every priority in
 * the scheduler came back wrong while the same read through a local
 * structure was fine.
 */
struct pfld {
	int	w[5];		/* 0..19 */
	char	f20;		/* 20, where p_usrpri is */
	char	f21;		/* 21, where p_pri is */
	char	f22;		/* 22, where p_cpu is */
	char	f23;		/* 23, where p_stat is */
};
struct pfld gp;

pfldtest()
{
	register struct pfld *q;

	q = &gp;
	gp.f20 = 0x33;
	gp.f21 = 0x44;
	gp.f22 = 0x55;
	gp.f23 = 0x66;

	q->f21 = 20;
	check("char field at a displacement stores there", q->f21 == 20);
	check("and did not touch its neighbours",
	    q->f20 == 0x33 && q->f22 == 0x55 && q->f23 == 0x66);
	if (q->f21 != 20)
		DT("        read %d; neighbours %x %x %x\n",
		    q->f21, q->f20, q->f22, q->f23);

	q->f22 = 0;
	check("a char field store of zero stays in its byte",
	    q->f21 == 20 && q->f22 == 0 && q->f23 == 0x66);

	check("char field at a displacement reads back", q->f21 == 20);
}

/*
 * Floating point across a call boundary, which the ABI document describes
 * and no test has ever exercised.
 *
 * A double goes out in st(0) and comes back the same way, per the i386
 * System V convention this port adopted.  A test that stayed inside one
 * expression would never cross that boundary; this one does, twice, so a
 * result that is left in the wrong place is a failure rather than a
 * plausible-looking number.
 */
double
dsum(a, b)
	double a, b;
{

	return (a + b);
}

double
dscale(v, k)
	double v;
	int k;
{

	return (v * k);
}

/*
 * A function that only forwards a call: the ABI document says this comes
 * out as fstpl to a slot and fldl back, and if either half is wrong the
 * value is not merely misplaced, it is stale.
 */
double
drelay(a, b)
	double a, b;
{

	return (dsum(a, b));
}

float
fsum(a, b)
	float a, b;
{

	return (a + b);
}

/*
 * Code-generator torture, in the kernel because the kernel is what runs.
 *
 * Every item here is a shape 4.3BSD code uses and the port has not
 * exercised: a wide switch, a negative case, unsigned comparison and
 * division, long arithmetic with shifts, pointer difference, the
 * conditional operator, and argument evaluation order across a nested
 * call.  A compiler bug in any of them is invisible until the kernel
 * silently computes the wrong thing, so they are checked rather than
 * assumed.
 */

bigswitch(n)
	int n;
{
	switch (n) {
	case 0: return (100);
	case 1: return (101);
	case 2: return (102);
	case 3: return (103);
	case 4: return (104);
	case 5: return (105);
	case 6: return (106);
	case 7: return (107);
	case 8: return (108);
	case 9: return (109);
	case 10: return (110);
	case 11: return (111);
	case 12: return (112);
	default: return (-1);
	}
}

negswitch(n)
	int n;
{
	switch (n) {
	case -3: return (1);
	case -2: return (2);
	case -1: return (3);
	case 0:  return (4);
	case 1:  return (5);
	default: return (0);
	}
}

sideeffects;
ncalls;
bump(v)
	int v;
{
	sideeffects = sideeffects * 10 + v;
	ncalls++;
	return (v);
}

longarith(a, b)
	long a, b;
{
	register long r;

	r = a << 8;
	r += b;
	r = r / 3;
	return (r);
}

codegentest()
{
	register int i, sum;
	register unsigned u;
	register long l;
	register char *p, *q;
	static int arr[6];

	/* a wide switch: the label allocator's heap path */
	sum = 0;
	for (i = 0; i < 13; i++)
		sum += bigswitch(i);
	check("a thirteen-case switch dispatches correctly",
	    sum == 100 + 101 + 102 + 103 + 104 + 105 + 106 + 107 + 108 +
		  109 + 110 + 111 + 112);
	check("a switch falls through to default", bigswitch(20) == -1);

	/* negative case labels */
	check("a switch with negative labels",
	    negswitch(-3) == 1 && negswitch(-1) == 3 &&
	    negswitch(0) == 4 && negswitch(1) == 5 && negswitch(9) == 0);

	/* unsigned compare and divide: sign matters here */
	u = -1;
	check("an unsigned compare treats -1 as large", (u > 1) == 1);
	check("an unsigned divide is not signed", (u / 2) == 0x7fffffff);

	/* long arithmetic and shifts */
	l = longarith(1024L, 300L);
	check("long shifts and arithmetic",
	    l == ((1024L << 8) + 300L) / 3);

	/* pointer difference */
	arr[0] = 0;
	p = (char *)&arr[0];
	q = (char *)&arr[3];
	check("pointer difference is in bytes", q - p == 12);

	/* the conditional operator, including a side effect */
	sideeffects = 0;
	i = 1 ? bump(1) : bump(2);
	check("the conditional operator evaluates one arm",
	    i == 1 && sideeffects == 1);

	/*
	 * Argument evaluation order.  C leaves it unspecified, and this
	 * compiler evaluates right to left -- bump(2) runs before bump(1),
	 * so sideeffects is 21 and not 12.  That is legal, and an earlier
	 * version of this check asserted 12 and so reported a correct
	 * compiler as broken.  What *is* specified is that each argument is
	 * evaluated exactly once and the result is the sum, so that is what
	 * is checked.
	 */
	sideeffects = 0;
	ncalls = 0;
	i = bump(1) + bump(2);
	check("nested calls evaluate each argument exactly once",
	    i == 3 && ncalls == 2);
	if (i != 3 || ncalls != 2)
		DT("        bump+bump gave i=%d ncalls=%d\n",
		    i, ncalls);

	/*
	 * Compound multiply with a memory destination.  "c *= b" used to
	 * emit "movl _c,_c" then "imull _b,_c", which has no encoding --
	 * so this is checking the arithmetic, not just that it assembles.
	 */
	{
		static int ma, mb, mc;
		register int k;

		ma = 6;
		mb = 7;
		mc = 5;
		mc *= mb;			/* mc = 35 */
		check("compound multiply on a memory destination",
		    mc == 35 && ma == 6);
		if (mc != 35)
			DT("        mc became %d\n", mc);

		k = 3;
		k *= ma;			/* a register destination */
		check("compound multiply on a register", k == 18);

		/*
		 * And compound divide and remainder, which need edx:eax
		 * rather than a plain destination.  Signed, so idivl.
		 */
		mc = 100;
		mc /= mb;			/* 100 / 7 = 14 */
		check("compound divide on a memory destination", mc == 14);
		if (mc != 14)
			DT("        mc became %d\n", mc);

		mc = 100;
		mc %= mb;			/* 100 % 7 = 2 */
		check("compound remainder on a memory destination", mc == 2);
		if (mc != 2)
			DT("        mc became %d\n", mc);

		/* negative operands must truncate toward zero */
		mc = -100;
		mc /= mb;			/* -100 / 7 = -14 */
		check("compound divide truncates toward zero", mc == -14);
		if (mc != -14)
			DT("        mc became %d\n", mc);
	}

	/*
	 * An indexed store through a pointer with a postincremented index.
	 * This shape used to load the value into the same register that
	 * held the base, so the byte went to "value + index" instead of
	 * "base + index" -- silent wrong code, found in a serial driver's
	 * capture buffer.  The store must use a register distinct from
	 * the base, and the index must not be scaled.
	 */
	{
		static char cap[8];
		static int len;
		register char *p;
		register int k;

		p = cap;
		len = 0;
		for (k = 0; k < 5; k++)
			p[len++] = 'a' + k;
		check("indexed store writes the value, not the base",
		    cap[0] == 'a' && cap[1] == 'b' && cap[2] == 'c' &&
		    cap[3] == 'd' && cap[4] == 'e' && len == 5);
		if (cap[0] != 'a')
			DT("        cap[0] is %d, wanted %d\n",
			    cap[0], 'a');
	}

	/* a struct member through a pointer, incremented */
	arr[1] = 7;
	check("post-increment through a pointer", ((int *)arr)[1]++ == 7 &&
	    arr[1] == 8);
}

/*
 * A second batch: types, struct chains and control flow.
 *
 * These are the shapes an actual filesystem and buffer cache will lean on,
 * so they are worth knowing about before there is one to blame.
 */

struct link {
	struct link *next;
	int	value;
	char	tag;
	unsigned char utag;
	short	small;
};

struct link a3, a2, a1;

/* static initialisation of a struct array, read back at boot */
struct pair {
	int	k;
	int	v;
} pairs[] = {
	{ 1, 10 },
	{ 2, 20 },
	{ 3, 30 },
	{ 0, 0 }
};

struct link	*head;

typeadvance()
{
	unsigned char uc;
	char sc;		/* char is signed on this machine */
	short s;
	register int i;

	/* unsigned char must not sign-extend */
	uc = 200;
	check("unsigned char does not sign-extend", (int)uc == 200);

	/* signed char must */
	sc = -100;
	check("signed char sign-extends", (int)sc == -100);

	/* and a comparison between them is unsigned */
	check("unsigned char compares as unsigned", uc > 100);

	/* short arithmetic wraps at 16 bits, int does not */
	s = 32767;
	s = s + 1;
	check("short wraps at 16 bits", s == -32768);

	i = 32767;
	i = i + 1;
	check("int does not wrap at 16 bits", i == 32768);

	/*
	 * A narrow value widened into a register.  C says converting -1 to
	 * an unsigned short gives 65535, and the compiler's path for that
	 * pushed the char and read it back at an offset -- which is right
	 * on a big-endian machine and wrong on this one.
	 */
	{
		char cw;
		unsigned short uw;

		cw = -1;
		uw = cw;
		check("a signed char widens to unsigned short correctly",
		    uw == 65535);
		if (uw != 65535)
			DT("        widened to %d\n", (int)uw);

		cw = 100;
		uw = cw;
		check("a positive char widens to unsigned short", uw == 100);
	}

	/* casts to and from a pointer round-trip */
	{
		register int v;
		register char *p;

		v = 0x12345678;
		p = (char *)v;
		check("int to pointer and back", (int)p == 0x12345678);
	}
}

structtest()
{
	register struct link *p;

	/* a three-deep chain, walked twice: p->next->next */
	a1.value = 1;
	a2.value = 2;
	a3.value = 3;
	a1.next = &a2;
	a2.next = &a3;
	a3.next = 0;
	head = &a1;

	check("a struct chain reads by ->",
	    head->value == 1 && head->next->value == 2 &&
	    head->next->next->value == 3);
	check("the chain terminates", head->next->next->next == 0);

	/* total by walking, which is what a list traversal does */
	{
		register int sum;

		sum = 0;
		for (p = head; p; p = p->next)
			sum += p->value;
		check("walking a chain totals correctly", sum == 6);
	}

	/* byte fields of a struct, signed and unsigned */
	a1.tag = -5;
	a1.utag = 250;
	a1.small = -1000;
	check("a signed char field keeps its value", a1.tag == -5);
	check("an unsigned char field keeps its value", a1.utag == 250);
	check("a short field keeps its value", a1.small == -1000);

	/* a statically initialised struct array */
	check("a static struct array initialises",
	    pairs[0].k == 1 && pairs[0].v == 10 &&
	    pairs[1].k == 2 && pairs[1].v == 20 &&
	    pairs[2].v == 30 && pairs[3].k == 0);
}

controltest()
{
	register int i, n, hits;

	/* for with continue and break */
	hits = 0;
	for (i = 0; i < 10; i++) {
		if (i == 3)
			continue;
		if (i == 8)
			break;
		hits++;
	}
	check("a loop with continue and break", hits == 7);

	/* while, do-while and nested loops */
	n = 0;
	i = 0;
	while (i < 4) {
		register int j;

		j = 0;
		do {
			n++;
			j++;
		} while (j < 3);
		i++;
	}
	check("nested while and do-while", n == 12);

	/* a switch inside a loop, which is how command loops are written */
	n = 0;
	for (i = 0; i < 6; i++)
		switch (i) {
		case 0: n += 1; break;
		case 2: n += 10; break;
		case 5: n += 100; break;
		default: n += 1000; break;
		}
	check("a switch inside a loop", n == 111 + 3000);
}

/*
 * A third batch: the two shapes most likely to be wrong, because both need
 * the compiler to do something structural rather than just pick an
 * instruction.
 *
 *   a structure returned by value   needs a hidden place for the result
 *   a two-dimensional array         needs the row stride scaled twice
 */

struct vec {
	int	x;
	int	y;
	int	z;
};

struct vec
vmake(a, b, c)
	int a, b, c;
{
	struct vec v;

	v.x = a;
	v.y = b;
	v.z = c;
	return (v);
}

struct vec
vsum(p, q)
	struct vec p, q;
{
	struct vec r;

	r.x = p.x + q.x;
	r.y = p.y + q.y;
	r.z = p.z + q.z;
	return (r);
}

int	mat[3][4];

matinit()
{
	register int i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 4; j++)
			mat[i][j] = i * 10 + j;
}

matread(i, j)
	int i, j;
{

	return (mat[i][j]);
}

structtest2()
{
	register struct vec a, b, c;

	a = vmake(1, 2, 3);
	check("a structure returned by value",
	    a.x == 1 && a.y == 2 && a.z == 3);
	if (a.x != 1 || a.y != 2 || a.z != 3)
		DT("        vmake gave %d %d %d\n", a.x, a.y, a.z);

	b = vmake(10, 20, 30);
	c = vsum(a, b);
	check("a structure argument and a structure result",
	    c.x == 11 && c.y == 22 && c.z == 33);
	if (c.x != 11 || c.y != 22 || c.z != 33)
		DT("        vsum gave %d %d %d\n", c.x, c.y, c.z);

	/* the source must be untouched by all of that */
	check("structure assignment left its source alone",
	    a.x == 1 && b.x == 10);
}

arraytest()
{
	register int i, j, ok;

	matinit();
	ok = 1;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 4; j++)
			if (matread(i, j) != i * 10 + j)
				ok = 0;
	check("a two-dimensional array indexes with the right stride", ok);
	if (!ok)
		DT("        mat[1][2]=%d mat[2][3]=%d want 12 and 23\n",
		    matread(1, 2), matread(2, 3));

	/* and through a pointer, which is how most code walks one */
	{
		register int *p;
		register int n;

		p = &mat[0][0];
		n = 0;
		for (i = 0; i < 12; i++)
			n += p[i];
		check("a two-dimensional array is contiguous", n ==
		    0 + 1 + 2 + 3 + 10 + 11 + 12 + 13 + 20 + 21 + 22 + 23);
	}
}

/*
 * A fourth batch: what an inode and a directory walk need.
 *
 * The fields are named n_* rather than i_* on purpose.  inode.h defines
 * i_mode, i_nlink, i_uid, i_gid, i_size, i_un and the rest as macros that
 * expand to members of i_ic, so a structure that used those names would
 * expand into nonsense before the parser ever saw it -- and the parser
 * reports the fault on the first member, several lines above the real
 * cause.  Any new structure in this kernel has to avoid them.
 *
 * These are the shapes 4.3BSD's fs.h and inode code use, and they are the
 * ones most likely to be wrong because each asks the compiler to do
 * something structural: a union inside a structure, bitfields packed into a
 * word, an array of structures walked by pointer, a function pointer in a
 * structure, and a cast between two structure pointers.
 */

struct inodeish {
	unsigned short	n_mode;		/* bitfields packed in a word */
	unsigned short	n_link;
	short		n_uid;
	short		n_gid;
	long		n_size;
	union {
		char	*n_sym;		/* symlink target */
		long	*n_daddr;	/* block numbers */
	} n_un;
	short		n_flag;
};

struct flags {
	unsigned	f_read:1;
	unsigned	f_write:1;
	unsigned	f_async:1;
	unsigned	f_rest:13;
};

struct op {
	char	*name;
	int	(*fn)();
	int	arg;
};

struct inodeish	itab[4];

iop_a(v) int v; { return (v + 1); }
iop_b(v) int v; { return (v * 2); }

struct op ops[] = {
	{ "a", iop_a, 10 },
	{ "b", iop_b, 20 },
	{ 0, 0, 0 }
};

inodetest()
{
	register struct inodeish *ip;
	register int i;

	/* a union inside a structure, both members */
	ip = &itab[0];
	ip->n_mode = 0100644;
	ip->n_link = 3;
	ip->n_size = 4096;
	ip->n_un.n_sym = "target";
	check("a union inside a struct takes its first member",
	    ip->n_mode == 0100644 && ip->n_link == 3 &&
	    ip->n_size == 4096 && ip->n_un.n_sym[0] == 't');

	ip->n_un.n_daddr = (long *)0x1234;
	check("a union inside a struct takes its second member",
	    (int)ip->n_un.n_daddr == 0x1234);

	/* an array of them, walked by pointer */
	for (i = 0; i < 4; i++) {
		itab[i].n_mode = 0100000 + i;
		itab[i].n_link = i;
	}
	{
		register int ok;

		ok = 1;
		for (ip = itab, i = 0; i < 4; ip++, i++)
			if (ip->n_mode != 0100000 + i || ip->n_link != i)
				ok = 0;
		check("an array of structs walks by pointer", ok);
	}
}

bitfieldtest()
{
	register struct flags f;

	f.f_read = 1;
	f.f_write = 0;
	f.f_async = 1;
	f.f_rest = 0x1abc;
	check("bitfields pack and unpack one at a time",
	    f.f_read == 1 && f.f_write == 0 && f.f_async == 1 &&
	    f.f_rest == 0x1abc);

	/* and they share one word without disturbing each other */
	f.f_write = 1;
	check("setting one bitfield leaves the others",
	    f.f_read == 1 && f.f_write == 1 && f.f_async == 1 &&
	    f.f_rest == 0x1abc);

	f.f_read = 0;
	check("clearing one bitfield leaves the others",
	    f.f_read == 0 && f.f_write == 1 && f.f_rest == 0x1abc);
}

optest()
{
	register struct op *op;
	register int n;

	/* a function pointer in a structure, called through it */
	n = 0;
	for (op = ops; op->name; op++)
		n += (*op->fn)(op->arg);
	check("a function pointer in a struct is callable", n == 11 + 40);
	if (n != 51)
		DT("        ops summed to %d, want 51\n", n);

	/* and the same call written the other way, which is legal C */
	n = 0;
	for (op = ops; op->name; op++)
		n += op->fn(op->arg);
	check("the short form of a function pointer call works", n == 51);
}

casttest()
{
	register struct inodeish *ip;
	register caddr_t raw;

	/* a structure pointer as a byte pointer and back */
	/*
	 *	n_mode is an unsigned short, so the value has to fit in one.
	 *	0200000 -- which looks like a plausible mode and is octal for
	 *	65536 -- does not, and wrapped to zero.  The check was
	 *	asserting that a 16-bit field held a 17-bit number.
	 */
	ip = &itab[2];
	ip->n_mode = 0100644;
	raw = (caddr_t)ip;
	check("a struct pointer survives a cast to bytes",
	    ((struct inodeish *)raw)->n_mode == 0100644);
	if (((struct inodeish *)raw)->n_mode != 0100644)
		DT("        read %o want %o (ip %x raw %x)\n",
		    ((struct inodeish *)raw)->n_mode, 0100644,
		    (int)ip, (int)raw);
	check("the cast did not move anything", (caddr_t)ip == raw);
}

/*
 * The x87 across a context switch, lazily.
 *
 *	THE HOLE THIS CLOSES.  Until this existed there was no FPU state in
 *	the kernel at all: pcb.h described a 108-byte area that was never
 *	allocated, nothing changed cr0.TS, and the 108 bytes of live x87
 *	state simply stayed in the registers across every switch.  Two
 *	processes using floating point at once therefore shared one x87 --
 *	each saw the other's stack, tag word and control word -- and a
 *	rounding mode set by one silently applied to the other.  A signal
 *	handler, a core dump and ptrace all described no FPU state either.
 *
 *	THE MECHANISM is the standard lazy one, built around cr0.TS:
 *
 *	  every switch	TS is set, so the FIRST x87 instruction of the
 *			incoming process raises #NM instead of running.
 *	  #NM		clear TS, restore the process's 108 bytes (or
 *			initialise a clean FPU for one that has never
 *			used it), and let the instruction run again.
 *	  switch out	`fnsave' the state into u.u_fpsave -- but only if
 *			the process actually used the FPU, which fpu_live
 *			records.
 *
 *	So a process that never touches floating point pays nothing: no save,
 *	no restore, one TS bit.  A process that does pays one fnsave and one
 *	frstor per switch where it and another FP user are both live.
 *
 *	fpu_live is the whole of the bookkeeping, and it is global rather
 *	than per-process on purpose: it answers "does the FPU hold the state
 *	of the process that u describes right now", which is a property of
 *	the moment, not of a process.  swtchto() saves before it replaces u
 *	and restores after, so the answer can never drift from the process
 *	it is about.
 */
int	fpu_live;

extern	int fpu_fnsave(), fpu_frstor(), fpu_fninit();
extern	int fpu_setts(), fpu_clrts();

/*
 * fpu_flush -- put the live x87 state into u.u_fpsave.
 *
 *	Safe to call anywhere in the kernel, and safe to call when there is
 *	nothing to save.  It RE-ARMS TS after saving, because `fnsave' also
 *	re-initialises the FPU: without the TS the process would carry on
 *	with an empty x87 instead of reloading the state just saved.  That
 *	distinction is the difference between a working fork and a child
 *	whose floating point silently starts from zero.
 */
void
fpu_flush()
{
	if (!fpu_live)
		return;
	(void)fpu_clrts();		/* fnsave itself traps with TS set */
	fpu_fnsave((int)u.u_fpsave);
	u.u_fpsaved = 1;
	fpu_live = 0;
	(void)fpu_setts();		/* reload from u_fpsave on next use */
}

/*
 * fpu_exec -- a new image starts with a clean x87.
 *
 *	The rounding mode, the exception masks and the register stack were
 *	set by the program that is being replaced, and handing them to its
 *	successor is wrong in principle and observable in practice: a
 *	program that selected round-toward-zero kept it across exec, so the
 *	next image computed differently for a reason it had no way to see.
 *	Every other Unix resets the FPU at exec.
 *
 *	Done lazily, like the rest of the switch: clear the saved state and
 *	arm TS, so the new image's first x87 instruction takes #NM and
 *	fpu_nm() runs fninit because there is nothing worth restoring.
 */
void
fpu_exec()
{

	fpu_live = 0;
	u.u_fpsaved = 0;
	(void)fpu_setts();
}

/*
 * fpu_kdepth -- how many bracketed kernel FP users are nested.
 *
 *	fpu_kenter()/fpu_kexit() keep the kernel's own arithmetic off the
 *	process's registers.  The depth matters because swapper() sleeps
 *	inside its bracket (the swap write is synchronous), so a second
 *	bracket can begin -- or a tick can land -- before the first ends.
 *	A nested kexit must not re-arm TS while the outer one still expects
 *	to own the unit.
 */
static int	fpu_kdepth;

/*
 * fpu_kenter -- the kernel is about to use the x87.
 *
 *	The registers belong to the current process.  Save them if they are
 *	live, then take the unit: clear TS so the kernel's own arithmetic
 *	runs instead of taking #NM, which fpu_kernel_nm() could only answer
 *	by throwing the process's state away.
 *
 *	Nothing here writes u.u_fpsave except through fpu_flush(), which is
 *	the one operation that is allowed to.
 */
void
fpu_kenter()
{

	if (fpu_kdepth++ > 0)
		return;
	if (fpu_live)
		fpu_flush();		/* saves, and re-arms TS */
	(void)fpu_clrts();
}

/*
 * fpu_kexit -- the kernel has finished with the x87.
 *
 *	Re-arm TS so the process's next x87 instruction reloads u_fpsave.
 *	What the kernel left behind is not the process's state and is not
 *	saved: fpu_live is 0, so fpu_flush() would refuse anyway.
 */
void
fpu_kexit()
{

	if (--fpu_kdepth > 0)
		return;
	(void)fpu_setts();
}

/*
 * fpu_userret -- the invariant at the user/kernel boundary.
 *
 *	Running user code with the FPU holding something that is not its
 *	own is corruption, so before any return to user mode TS must be
 *	armed unless the registers really are this process's (fpu_live).
 *	Checked here rather than only at a switch, because a tick or a
 *	bracketed kernel FP section can clear TS without a switch, and the
 *	process would then run on the kernel's leftovers.
 */
void
fpu_userret()
{

	if (!fpu_live)
		(void)fpu_setts();
}

/*
 * fpu_switchout -- before u is replaced by the next process's.
 */
void
fpu_switchout()
{

	fpu_flush();
}

/*
 * fpu_switchin -- after u has been replaced, before the new process runs.
 */
void
fpu_switchin()
{

	(void)fpu_setts();
}

/*
 * fpu_nm -- the lazy restore, from trap()'s #NM.
 *
 *	Returns 1, which the caller turns into "run the instruction again".
 *	The caller has already established that this is a user-mode trap.
 */
int
fpu_nm()
{
	extern int fpu_getem();

	/*
	 *	With CR0.EM set the coprocessor is not there, and EVERY x87
	 *	instruction raises #NM -- including the `frstor' and `fninit'
	 *	below.  Answering #NM with an x87 instruction is therefore an
	 *	infinite loop that prints nothing, which is exactly what a boot
	 *	on an emulator whose 386 model claims no FPU looked like: it
	 *	stopped silently at the first floating point use.
	 *
	 *	So say so and refuse, rather than spin.  Returning 0 makes the
	 *	caller treat it as an unresolvable fault and signal the process,
	 *	which is a diagnosable death instead of a hung machine.
	 */
	if (fpu_getem()) {
		static int said;

		if (!said) {
			said = 1;
			printf("fpu: #NM with cr0.EM set -- no x87, cannot emulate\n");
		}
		return (0);
	}
	(void)fpu_clrts();
	if (u.u_fpsaved)
		(void)fpu_frstor((int)u.u_fpsave);
	else
		(void)fpu_fninit();
	u.u_fpsaved = 1;
	fpu_live = 1;
	return (1);
}

/*
 * fpu_kernel_nm -- #NM taken in kernel mode.
 *
 *	This is the safety net for kernel code that uses the x87 WITHOUT a
 *	fpu_kenter() bracket; the three functions that do use it after boot
 *	are bracketed, so reaching here means a path was missed.
 *
 *	The old version answered by setting u.u_fpsaved = 0, i.e. by
 *	declaring the process's saved state invalid and letting it start
 *	from a clean FPU.  That was defensible while nothing in the kernel
 *	touched the x87; it is not defensible now, because schedcpu() and
 *	swapper() do it every second and the state being discarded is a
 *	user process's live working set.  So: flush it first (which is what
 *	preserves it), then let the kernel have the unit and say so once.
 *	fpu_userret() re-arms TS on the way out, so the process reloads.
 */
int	fpu_knm;		/* #NM in kernel mode, outside any bracket */

int
fpu_kernel_nm()
{

	/*
	 *	Counted, not printed.  printf() from a trap handler writes to
	 *	the console and can sleep, and the console may be in the
	 *	middle of a user program's own output -- the first version of
	 *	this line did exactly that and split the ring-3 transcript
	 *	"! KOrootrootVPM" in two.
	 */
	fpu_knm++;
	/*
	 *	With CR0.EM set the unit is not there and clearing TS does not
	 *	help: the caller's instruction will #NM again immediately.  The
	 *	safety net must not turn that into a silent livelock, so it says
	 *	so once and lets the fault through.
	 */
	{
		extern int fpu_getem();
		static int saidem;

		if (fpu_getem()) {
			if (!saidem) {
				saidem = 1;
				printf("fpu: kernel x87 use with cr0.EM set\n");
			}
			return (0);
		}
	}
	if (fpu_live)
		fpu_flush();
	(void)fpu_clrts();
	return (1);
}

/*
 *	WHICH x87 EXCEPTION MECHANISM THIS MACHINE HAS.
 *
 *	There are two, and they are a property of the CPU, not a preference:
 *
 *	  native (#MF, vector 16)   486 and later.  CR0.NE exists.  The
 *	                            exception is SYNCHRONOUS: the saved pc
 *	                            is the faulting instruction.
 *
 *	  legacy (IRQ13, vector 45) a 386 with a 387.  CR0.NE DOES NOT
 *	                            EXIST -- bit 5 of CR0 is reserved, and a
 *	                            386 may take #GP on the write.  An
 *	                            unmasked x87 error asserts FERR#, the
 *	                            board routes it to IRQ13, and it arrives
 *	                            as an ordinary interrupt: asynchronous,
 *	                            with the pc already past the instruction.
 *
 *	The port used to assume the first unconditionally, which is why it
 *	could not run on the hardware it names.  `options X87_IRQ13' in the
 *	config file selects the second and, crucially, keeps the kernel from
 *	ever writing the reserved bit.
 *
 *	Without the option the kernel sets NE and CHECKS that it stuck.  An
 *	emulator whose 386 model ignores the write is then caught and moved
 *	to the legacy path rather than left believing it has #MF.  That
 *	fallback is a convenience for emulators; on real 386 hardware the
 *	option is the answer, because by then the damaging write has already
 *	happened.
 */
#define	FPU_X87_NATIVE	1	/* 486+: CR0.NE, synchronous #MF */
#define	FPU_X87_IRQ13	2	/* 386/387: no CR0.NE, asynchronous IRQ13 */

int	fpu_x87;		/* FPU_X87_*: how x87 errors are delivered */
int	fpu_irq13_count;	/* errors delivered the legacy way */

/*
 *	fpu_irq13 -- the legacy x87 error, from the IRQ13 stub.
 *
 *	Two jobs, and the first is not optional: the 387 has already latched
 *	an error and asserted FERR#, and nothing clears it except this.  Without
 *	`fnclex' the line stays asserted and IRQ13 fires again the moment the
 *	interrupt gate re-enables interrupts -- a livelock that looks exactly
 *	like a hung machine, with no message.
 *
 *	fnclex, not fninit: the process is about to be signalled and a core
 *	dump is what usually follows, so its register stack is worth keeping.
 *
 *	The signal goes to whichever process the interrupt interrupted.  The
 *	pc in the trap frame is already PAST the faulting instruction -- that
 *	is the difference from #MF and cannot be undone -- so the process is
 *	told it took a floating point exception and left to make sense of it,
 *	which is what a 386 Unix did and what the program's own SIGFPE
 *	handler expects.
 */
void
fpu_irq13()
{
	extern int fpu_fnclex();

	(void)fpu_fnclex();
	fpu_irq13_count++;

	/*
	 *	Set u_code to what the MODERN path would have set.
	 *
	 *	trap() does `u.u_code = traptocode(type)' and traptocode(16) is
	 *	T_ARITHTRAP, so a SIGFPE handler sees 6 there.  The interrupt
	 *	path sets no code at all, and a handler that switches on it --
	 *	which is what a numeric library does to tell overflow from
	 *	divide-by-zero -- would see 0 and take the wrong branch.
	 *
	 *	Measured on the forced-legacy path: FPETRAP SEEN 1 SIG 8 CODE 0
	 *	against the native path's 6.  The signal arrived; only the code
	 *	was missing.
	 */
	u.u_code = T_ARITHTRAP;
	if (u.u_procp != NULL)
		psignal(u.u_procp, SIGFPE);
}

void
fpu_hwinit()
{
	extern int fpu_getcr0(), fpu_getem(), fpu_clearem();
	extern int fpu_getne(), fpu_setne();
	extern void idt_set();
	extern int irq13();
	extern void pic_enable();
	register int cr0;

	/*
	 *	Idempotent: this runs once from main(), and fptest() calls it
	 *	again so that the self-test cannot run against an undecided
	 *	mechanism if the earlier call ever moves.
	 */
	if (fpu_x87 != 0)
		return;

	cr0 = fpu_getcr0();
	printf("x87: cr0 %x EM %d ET %d TS %d NE %d\n",
	    cr0, (cr0 & 4) != 0, (cr0 & 16) != 0, (cr0 & 8) != 0,
	    (cr0 & 0x20) != 0);

	/*
	 *	CR0.EM set means no coprocessor is claimed, and the kernel
	 *	cannot run at all with it set: EVERY x87 instruction raises
	 *	#NM, including the `fninit' the #NM handler answers with -- so
	 *	the first floating point operation is an infinite loop with no
	 *	output.  Measured under an emulator whose 386 model reports no
	 *	FPU: the boot stopped silently at the first x87 use.
	 */
	if (fpu_getem()) {
		(void)fpu_clearem();
		printf("x87: EM was set; cleared (a coprocessor is required)\n");
	}

#ifdef X87_IRQ13
	/*
	 *	Configured for a 386/387: NE does not exist here, so it is not
	 *	written at all.
	 */
	fpu_x87 = FPU_X87_IRQ13;
#else
	/*
	 *	Set NE and require it to stick.  `mov %cr0' followed by
	 *	`mov %cr0,%eax' is the only way to ask.
	 */
	(void)fpu_setne();
	if (fpu_getne())
		fpu_x87 = FPU_X87_NATIVE;
	else
		fpu_x87 = FPU_X87_IRQ13;
#endif

	/*
	 *	Is the unit actually there?
	 *
	 *	CR0.ET and a cleared EM say the machine CLAIMS a coprocessor;
	 *	only an x87 instruction says whether one answers.  `fninit'
	 *	followed by `fnstsw' is the conventional test, and after
	 *	fninit the status word must read 0.
	 *
	 *	If this hangs or faults, the answer is "no usable x87" and it
	 *	is worth saying so once, at boot, rather than leaving a silent
	 *	stop at the first floating point operation -- which is how this
	 *	looked before there was anything here to read.
	 */
	{
		extern int fpu_status(), fpu_fninit();

		(void)fpu_fninit();
		printf("x87: status after fninit %x\n", fpu_status());
	}

	if (fpu_x87 == FPU_X87_IRQ13) {
		/*
		 *	Install vector 45 and unmask the line.  IRQ13 is the
		 *	slave's IRQ5, so it lands at 0x28 + 5.
		 */
		idt_set(0x28 + 5, (int)irq13, GATE_INT);
		pic_enable(13);
		printf("x87: legacy IRQ13 (no CR0.NE on this CPU)\n");
	} else
		printf("x87: native #MF (CR0.NE set)\n");
}

void
fptest()
{
	register double d;
	extern int fpu_clrts(), fpu_setts();

	/*
	 *	Normally done in main(), long before this.  Here as well so a
	 *	change to the boot order cannot leave the self-test running
	 *	against an undecided mechanism; fpu_hwinit() is idempotent.
	 */
	(void)fpu_hwinit();

	/*
	 *	This is the kernel using the x87 on purpose, which the lazy
	 *	switch is built to prevent.  It runs at boot in process 0 before
	 *	any user process has an FPU state worth keeping, so it takes the
	 *	FPU for the duration: clear TS, run the tests, and hand back a
	 *	clean FPU with nothing saved.
	 *
	 *	Without this the first x87 instruction here takes #NM with TS
	 *	set -- a real switch can precede the self-test -- and that would
	 *	be reported as a kernel bug on every boot.
	 */
	{
		extern int fpu_getts();

		/*
		 *	The four primitives first, because every one of them is
		 *	a raw byte sequence with no assembler mnemonic behind
		 *	it.  A wrong encoding here does not fail to compile --
		 *	it silently does nothing, or writes the wrong control
		 *	register -- so these three checks are the only place the
		 *	encodings are proved before a process depends on them.
		 */
		(void)fpu_clrts();
		check("cr0.TS can be cleared", fpu_getts() == 0);
		(void)fpu_setts();
		check("cr0.TS can be set", fpu_getts() != 0);
		(void)fpu_clrts();
		check("cr0.TS is clear again", fpu_getts() == 0);

		/*
		 *	The x87 ERROR MECHANISM, whichever one this CPU has.
		 *
		 *	fpu_hwinit() has already made the choice; this only
		 *	asserts it took, and checks the wiring on the legacy
		 *	side, because a mechanism nobody verified is how the
		 *	port came to assume #MF existed on a 386.
		 */
		{
			extern int fpu_getne(), fpu_getem();
			extern int irq13();
			extern unsigned idt[];

			check("cr0.EM is clear, so the x87 can run",
			    fpu_getem() == 0);

			if (fpu_x87 == FPU_X87_NATIVE) {
				check("cr0.NE is set, so an x87 error takes #MF",
				    fpu_getne() != 0);
			} else {
				register unsigned off;

				/*
				 *	THE LEGACY PATH IS PROVED BY THE WIRING,
				 *	NOT BY CR0.
				 *
				 *	This asserted `fpu_getne() == 0', on the
				 *	reasoning that the kernel does not write
				 *	NE when X87_IRQ13 is configured, so the
				 *	bit cannot be set.  The first run of this
				 *	kernel on a real emulator showed that is
				 *	false, and instructively so: Bochs's 386
				 *	model leaves bit 5 SET from reset and
				 *	happily reports it, even though a real
				 *	386 has no such bit.  The kernel never
				 *	wrote NE -- the cr0 line printed before
				 *	fpu_hwinit() writes anything shows it
				 *	already 1 -- but the check failed anyway.
				 *
				 *	So the assertion was about the
				 *	EMULATOR's modelling of an unimplemented
				 *	bit, not about this kernel.  What the
				 *	legacy path actually promises is that
				 *	vector 45 holds irq13 as an interrupt
				 *	gate, and that IS checked below -- it is
				 *	the thing whose absence would send the
				 *	first x87 error to trapdefault.
				 *
				 *	Recorded rather than deleted: the
				 *	assertion looked right, and a future
				 *	reader deserves to know why it is gone.
				 */
				check("the legacy x87 path was selected, not native",
				    fpu_x87 == FPU_X87_IRQ13);
				/*
				 *	Vector 45 must point at the legacy
				 *	handler, as an interrupt gate, or the
				 *	first x87 error goes to trapdefault and
				 *	the machine dies in a way that names no
				 *	cause.
				 */
				off = ((unsigned)idt[45*2] & 0xffff) |
				    (((unsigned)idt[45*2+1] >> 16) << 16);
				check("the x87 error vector points at irq13",
				    off == (unsigned)irq13);
				check("the x87 error vector is an interrupt gate",
				    (((unsigned)idt[45*2+1] >> 8) & 0xff) ==
				    GATE_INT);
			}
		}
	}

	fpu_live = 0;
	u.u_fpsaved = 0;

	/*
	 * 1.5 + 2.25 = 3.75.  Multiplied by four so the comparison is on an
	 * exact integer: a float compare would need the x87 comparison path
	 * as well, and this test is about the handoff, not the comparison.
	 */
	d = dsum(1.5, 2.25);
	check("a double survives a call and return", (int)(d * 4.0) == 15);
	if ((int)(d * 4.0) != 15)
		DT("        dsum gave %d/4\n", (int)(d * 4.0));

	/* And a mixed argument list: a double and an int. */
	d = dscale(2.5, 3);
	check("a double survives a mixed argument list",
	    (int)(d * 2.0) == 15);
	if ((int)(d * 2.0) != 15)
		DT("        dscale gave %d/2\n", (int)(d * 2.0));

	/* And through a store to memory and back. */
	d = 0.0;
	d = dsum(d, 0.5);
	check("a double through a memory temporary", (int)(d * 8.0) == 4);

	/* A float rather than a double: a different x87 width. */
	check("a float survives a call and return",
	    (int)(fsum(1.25, 2.5) * 4.0) == 15);

	/*
	 * A call in the middle of an expression, which is where a result
	 * left in the wrong place stops looking like a number at all.
	 */
	check("a returned double is usable inside an expression",
	    (int)((dsum(1.0, 1.0) * 3.0 + 2.0) * 2.0) == 16);

	check("a forwarded return keeps its value",
	    (int)(drelay(3.0, 5.0) * 4.0) == 32);

	/*
	 *	The FPU is no longer this process's.  Mark it fresh and arm TS
	 *	so the next process to touch it starts from fninit rather than
	 *	from whatever this test left in the registers.
	 */
	u.u_fpsaved = 0;
	fpu_live = 0;
	(void)fpu_setts();
}



/*
 *	fpu_knum exists so that fpukern_divide()'s division has a runtime
 *	operand.  A constant expression would be folded and no x87
 *	instruction emitted, which would make the test below vacuous.
 */
double	fpu_knum;

double
fpukern_divide()
{

	return (fpu_knum / 2.0);
}

/*
 * fpukerneltest -- the safety net for kernel code that uses the x87 with
 *	no fpu_kenter() bracket around it.
 *
 *	fpu_kernel_nm() used to answer such a #NM by declaring the current
 *	process's saved state invalid, which was only defensible while
 *	nothing in the kernel touched the x87 after boot.  schedcpu(),
 *	updatepri() and swapper() do, and a fourth site -- a float field
 *	assigned in fork -- was found by exactly this path.  The net must
 *	preserve the state and let the kernel continue, so this asserts it
 *	does, and gives fpu_knm a reader instead of leaving it a counter
 *	nobody looks at.
 *
 *	Deliberately triggers a real #NM in kernel mode: arm TS, then do an
 *	x87 division the compiler cannot fold.
 */
void
fpukerneltest()
{
	extern int fpu_knm, fpu_getts(), fpu_nm();
	extern int fpu_clrts(), fpu_setts();
	int before, after;
	double d;

	(void)fpu_clrts();		/* so the setup below does not trap */
	fpu_knum = 22.0;
	before = fpu_knm;
	(void)fpu_setts();		/* arm TS: the next x87 op takes #NM */
	d = fpukern_divide();
	after = fpu_knm;

	check("a kernel #NM outside a bracket is recovered, not fatal",
	    after == before + 1);
	/*
	 *	And the instruction is RETRIED: the net clears TS rather than
	 *	aborting, so the division completes with its real answer.
	 */
	check("the retried x87 instruction completes", d == 11.0);
}

/*
 * ptracetest_k -- the ptrace scratch survives a switch.
 *
 *	_ptracefr (locore.s) applies the debugger's resume frame to the iret
 *	frame, and it runs AFTER userret() -- which may switch away.  So the
 *	values have to travel with the process, through the same
 *	sigstate_out()/sigstate_in() pair that carries the signal scratch.
 *
 *	While they were bare globals, a switch in that window handed them to
 *	an unrelated process: it had its eip, eflags and user esp overwritten
 *	with the tracee's, and the flag was cleared, so the tracee never got
 *	them at all.
 *
 *	This is the deterministic half of the test.  It simulates the window
 *	exactly: record what belongs to "this process", save the scratch the
 *	way a switch does, let a DIFFERENT set of values stand in (what the
 *	other process's switch-in would load), then restore and check that
 *	this process's values came back.  A stress test can only show the
 *	race is unlikely; this shows the mechanism is right.
 */
void
ptracetest_k()
{
	extern int ptrace_pending, ptrace_eip, ptrace_usp, ptrace_eflags;
	extern void sigstate_out(), sigstate_in();
	int sp, se, su, sf;

	sp = ptrace_pending;
	se = ptrace_eip;
	su = ptrace_usp;
	sf = ptrace_eflags;

	/* what the tracee's procxmt() records */
	ptrace_pending = 1;
	ptrace_eip = 0x02001234;
	ptrace_usp = 0x027ff000;
	ptrace_eflags = 0x246;

	sigstate_out();		/* the switch away */

	/* the other process's values, loaded by its sigstate_in() */
	ptrace_pending = 0;
	ptrace_eip = 0x11111111;
	ptrace_usp = 0x22222222;
	ptrace_eflags = 0x33333333;

	sigstate_in();		/* ...and this process's, on the way back */

	check("a switch keeps the ptrace resume frame with its process",
	    ptrace_pending == 1 && ptrace_eip == 0x02001234 &&
	    ptrace_usp == 0x027ff000 && ptrace_eflags == 0x246);

	/* leave the machine as it was found */
	ptrace_pending = sp;
	ptrace_eip = se;
	ptrace_usp = su;
	ptrace_eflags = sf;
}

/*
 * loadavtest -- the load average is a real average over a real count.
 *
 *	avenrun[] was read by schedcpu(), updatepri() and swapper() and
 *	written by NOTHING, so filter(avenrun[0]) was 0 for ever and three
 *	policy decisions were dead with it.  loadav() is upstream's Tenex
 *	filter and nrun() is upstream's runnable count; this checks that the
 *	filter reaches the next value its constants dictate, which is the
 *	half a unit test can settle.
 *
 *	The other half -- that vmmeter() calls it on the five-second boundary
 *	with the machine's real runnable count -- cannot be asserted here:
 *	it needs something RUNNING, and boot is not that.
 *
 *	It was measured instead, by instrumenting vmmeter() to print every
 *	feed: the feeds arrive on the second every five seconds, nrun()
 *	reports 1 while a compiled CPU loop runs, and avenrun[] reached
 *	0.12 / 0.03 / 0.01 -- the three averages in their correct order,
 *	which is what a one-minute average rising faster than a fifteen-
 *	minute one looks like.  A burst then decays about 8% per tick, so a
 *	reading taken late reads the tail of a spike and not the spike.
 *
 *	THERE IS STILL NO GATE CHECK FOR IT, and that is deliberate rather
 *	than an oversight.  A check needs a process that stays runnable
 *	across a five-second boundary without starving the console, and
 *	five attempts did not manage it: a shell loop shows as R in ps but
 *	was asleep at every boundary, `cc' and `sort' sleep on the emulated
 *	disk, and a compiled `for(;;);' starves the console so the reading
 *	never comes out.  MISCTODO carries it with the measurements.  What
 *	IS checked on the machine is the reader: uptime and w must print an
 *	uptime that is this boot's, which proves _boottime and _avenrun
 *	resolve and the three values have the shape avenrun has.  HISTORY has the t_enex average and the stride bug
 *	that was found in it.
 */
#define	CEXP0	0.9200444146293232	/* exp(-1/12), vm_sched.c's cexp[0] */

/*
 *	loadav() is given a scratch array, so this touches no kernel state
 *	and needs no save and restore.  That also avoids reading avenrun
 *	through an `extern' from this file: two tentative definitions of one
 *	object are how a check ends up testing a private copy.
 */
void
loadavtest()
{
	extern loadav();
	double want;
	double avg[3];

	avg[0] = avg[1] = avg[2] = 0.0;
	loadav(avg, 10);

	/*
	 *	From zero with ten runnable, each average moves
	 *	10 * (1 - cexp[i]) toward ten -- so the ONE-MINUTE average
	 *	moves furthest and the fifteen-minute one least.  The constant
	 *	is written here rather than read from vm_sched.c's cexp[]:
	 *	an extern double array read from another translation unit came
	 *	back as zeros, which made this check fail on a correct kernel
	 *	(measured: "FAIL the load average moves toward the runnable
	 *	count").  Writing the number down also makes the check fail if
	 *	somebody changes cexp[] without meaning to.
	 */
	want = 10.0 * (1.0 - CEXP0);
	/*
	 *	Compared as INTEGERS, deliberately.  The first version compared
	 *	doubles directly and failed on a correct kernel -- and this
	 *	compiler is known to be unhappy about parts of the floating
	 *	point path (CCOMPILER.md).  Scaling to an integer and comparing
	 *	that tests loadav()'s arithmetic without also trusting the
	 *	compiler's double comparison, and the values are printed so a
	 *	failure says what it computed instead of only that it failed.
	 */
	printf("loadav: %d %d %d want %d\n",
	    (int)(avg[0] * 1000.0), (int)(avg[1] * 1000.0),
	    (int)(avg[2] * 1000.0), (int)(want * 1000.0));
	check("the load average moves toward the runnable count",
	    (int)(avg[0] * 1000.0) / 10 == (int)(want * 1000.0) / 10);
	check("the three averages use different intervals",
	    (int)(avg[0] * 1000.0) > (int)(avg[1] * 1000.0) &&
	    (int)(avg[1] * 1000.0) > (int)(avg[2] * 1000.0));
}

selftest()
{
	int a, b;

#if defined(SELFTEST) && !defined(NOSELFTEST)
	printf("kernel self-test\n");
#endif

	swtchtest();
	fptest();
	fpukerneltest();
	loadavtest();
	ptracetest_k();

	/*
	 *	The u-area offset a debugger uses to reach the stopped
	 *	process's x87 state is published in <ptrace.h>, because a
	 *	debugger cannot include <user.h>.  A published offset drifts
	 *	silently -- a wrong one reads plausible garbage instead of
	 *	failing -- so it is checked here against the real struct, and
	 *	both numbers are printed when they disagree.
	 */
	{
		register int real;

		real = (int)((char *)&((struct user *)0)->u_fpsave);
		check("U_FPSAVE names the real u_fpsave offset",
		    real == U_FPSAVE);
		if (real != U_FPSAVE)
			DT("        U_FPSAVE is %d, struct user says %d\n",
			    U_FPSAVE, real);
	}
	codegentest();
	typeadvance();
	structtest();
	controltest();
	structtest2();
	arraytest();
	inodetest();
	bitfieldtest();
	optest();
	casttest();
	pfldtest();

	/* the loader did what it promised */
	check("text present", cdata[0] == 'd');
	check("data initialised", idone == 0x1234);
	check("bss zeroed", ibss == 0 && cbss[0] == 0 && cbss[15] == 0);

	/* arithmetic the code generator has been wrong about before */
	a = 7;
	b = -3;
	check("multiply", a * b == -21);
	check("divide truncates toward zero", a / b == -2);
	check("modulo", a % b == 1);
	check("shifts", (1 << 10) == 1024 && (-8 >> 1) == -4);

	/* bitfields, as a pte needs */
	bf.b_a = 1;
	bf.b_b = 2;
	bf.b_c = 17;
	bf.b_rest = 0x00abcdef;
	bf.b_tail = 0x5a5a5a5a;
	check("bitfield round trip",
	    bf.b_a == 1 && bf.b_b == 2 && bf.b_c == 17 &&
	    bf.b_rest == 0x00abcdef);
	if (!(bf.b_a == 1 && bf.b_b == 2 && bf.b_c == 17 &&
	      bf.b_rest == 0x00abcdef)) {
		/* say what it actually is; a wrong answer is the finding */
		DT("        a=%d b=%d c=%d rest=%x\n",
		    bf.b_a, bf.b_b, bf.b_c, bf.b_rest);
	}
	/*
	 * Assigning a bitfield must not write over what follows it.  The
	 * exact position within the word is the compiler's business; not
	 * corrupting the neighbour is not.
	 */
	check("bitfield does not corrupt the next member",
	    bf.b_tail == 0x5a5a5a5a);

	shortfence();
	traps();
	maps();
	console();
	proc0();
	clocktest();
}

/*
 * The console.
 *
 * The kernel prints through printf() to both COM1 and VGA, so by the time
 * this runs there is already text on the screen.  What is worth checking is
 * that the VGA half writes where it says: read the framebuffer back and
 * compare it with the row and column the driver thinks it is at.
 */
/*
 * Process 0 and the u area.
 *
 * This is the first point at which the kernel has a notion of "the current
 * process", so it is where a wrong struct layout would start mattering:
 * every later process copies this u area, and every u.u_procp dereference
 * goes through these pointers.
 */
proc0()
{
	register struct proc *p;

	/*
	 * The u area's initial values are set by main(), in 4.3BSD's place --
	 * the first few lines, before anything uses them.  They used to be
	 * set here, which was wrong twice over: proc0() is called from
	 * selftest(), and selftest() runs after the file system checks, so
	 * every write in them was measured against a zero RLIMIT_FSIZE.
	 * Read back below rather than written again.
	 */

	/*
	 * nproc is the table's size, from param.c; the number of live
	 * processes is however many slots are not free.  At this point that
	 * is exactly one -- proc[0].
	 */
	{
		register struct proc *q;
		register int live = 0;

		for (q = &proc[0]; q < procNPROC; q++)
			if (q->p_stat != 0)
				live++;
		check("the process table has param.c's number of slots",
		    nproc == 20 + 8 * MAXUSERS);
		check("only process 0 is live", live == 1);
	}
	p = &proc[0];
	check("process 0 is runnable", p->p_stat == SRUN);
	check("process 0 is resident and a system process",
	    (p->p_flag & (SLOAD|SSYS)) == (SLOAD|SSYS));
	check("u.u_procp points at process 0", u.u_procp == p);
	check("u.u_procp reads back", u.u_procp->p_stat == SRUN);

	/* the fields main() initialised, read back through the u area */
	check("u_cmask still holds its initial value", u.u_cmask == 022);
	check("u_lastfile is a usable descriptor", u.u_lastfile >= -1 &&
	    u.u_lastfile < NOFILE);
	/*
	 * Every limit, not just the first.  Testing only index 0 is what let
	 * a real bug through: the loop that sets these ran in the wrong
	 * place, so RLIMIT_FSIZE was 0 for everything before proc0() and an
	 * 8KB write failed with EFBIG while index 0 still read infinite.
	 */
	{
		register int li, lok;

		/*
		 *	The limits are the machine's, not the placeholder.
		 *
		 *	Every one used to be RLIM_INFINITY, and the check below
		 *	asserted exactly that -- which was the bug it thought
		 *	it was guarding against.  getrlimit(RLIMIT_DATA)
		 *	answered 2147483647 on a machine that could give 4MB,
		 *	and nothing enforced it.
		 *
		 *	What is true now, and what this asserts: data and
		 *	stack are bounded by the window, everything else is
		 *	infinite because nothing here enforces it.
		 */
		lok = 1;
		for (li = 0; li < RLIM_NLIMITS; li++) {
			if (li == RLIMIT_DATA || li == RLIMIT_STACK)
				continue;
			if (u.u_rlimit[li].rlim_cur != RLIM_INFINITY ||
			    u.u_rlimit[li].rlim_max != RLIM_INFINITY)
				lok = 0;
		}
		check("the limits no one enforces are still infinite", lok);
		check("RLIMIT_DATA is the window, not infinity",
		    u.u_rlimit[RLIMIT_DATA].rlim_cur == DFLDSIZ &&
		    u.u_rlimit[RLIMIT_DATA].rlim_max == MAXDSIZ);
		check("RLIMIT_STACK is the window, not infinity",
		    u.u_rlimit[RLIMIT_STACK].rlim_cur == MAXSSIZ &&
		    u.u_rlimit[RLIMIT_STACK].rlim_max == MAXSSIZ);
	}
	check("RLIMIT_FSIZE in particular",
	    u.u_rlimit[RLIMIT_FSIZE].rlim_cur == RLIM_INFINITY);

	/* the u area must not overlap anything else in .bss */
	/*
	 * Through locals, for the same reason as above: "&u != &calltodo"
	 * folds to "cmpl $_u,$_calltodo", two immediates in one instruction.
	 * A local pointer makes one side a loaded value, so this compares
	 * what the linker actually assigned.
	 */
	{
		register caddr_t pu = (caddr_t)&u;
		register caddr_t psw = (caddr_t)swapmap;
		register caddr_t pct = (caddr_t)&calltodo;

		check("u area is its own storage", pu != psw && pu != pct);
	}

	/*
	 * User mode's prerequisites: a DPL-3 code selector in the GDT, a TSS
	 * the CPU can find a ring 0 stack in, and a system call gate at DPL
	 * 3.  Any of these wrong means ring 3 either cannot be entered or
	 * cannot call back, and the failure looks like a protection fault in
	 * user code rather than a descriptor mistake.
	 */
	{
		extern	unsigned	int gdt[];
		extern	int		tss;
		unsigned		*e;
		unsigned short		tr;

		/*
		 *	The DPL is the top two bits of the access byte; bit 0 of
		 *	that byte is the CPU's ACCESSED flag, which the processor
		 *	sets itself the first time the descriptor is loaded and
		 *	nothing in software clears.  So the comparison masks it
		 *	off.
		 *
		 *	This check used to compare the whole byte, which passed
		 *	only as long as ring 3 had never been entered: on a
		 *	machine that reached ring 3 the data descriptor read
		 *	0xf3 rather than 0xf2 and the check failed.  Measured
		 *	exactly that way -- the message said "user data selector
		 *	is DPL 3", which is the one thing that was still true.
		 */
		e = &gdt[3*2];		/* selector 0x18, user code */
		check("user code selector is DPL 3",
		    ((e[1] >> 8) & 0xfe) == 0xfa);
		e = &gdt[4*2];		/* selector 0x20, user data */
		check("user data selector is DPL 3",
		    ((e[1] >> 8) & 0xfe) == 0xf2);

		str_read(&tr);
		check("task register holds the tss", tr == 0x28);

		/* the system call gate, and only it, is DPL 3 */
		check("syscall gate is DPL 3",
		    (((unsigned)idt[0x80*2+1] >> 8) & 0xff) == 0xee);
		check("timer gate is DPL 0",
		    (((unsigned)idt[32*2+1] >> 8) & 0xff) == 0x8e);
	}
}

console()
{
	extern int	vga_up, vga_row, vga_col;
	extern int	cons_init();
	register unsigned short *p = (unsigned short *)0xb8000;
	int	row, col;

	check("vga framebuffer is present", vga_up != 0);

	/*
	 * Pin the cursor to a known cell first.  The self-test has printed
	 * forty lines by now, so the screen has scrolled; taking "the current
	 * position" means the glyph can move out from under the check when
	 * writing it wraps to the last row.
	 */
	vga_row = 22;
	vga_col = 0;
	row = vga_row;
	col = vga_col;
	putchar('#');			/* one character, through the driver */
	check("vga driver advances the cursor",
	    row * 80 + col + 1 == vga_row * 80 + vga_col);
	check("vga wrote the glyph where it said",
	    p[row * 80 + col] == (0x0700 | '#'));

	/* the attribute byte is the driver's, not the character's */
	check("vga attribute is set", (p[row * 80 + col] & 0xff00) == 0x0700);


	/*
	 *	THE KEYBOARD, fed scan codes rather than keys.
	 *
	 *	A gate cannot type at the machine, so the translation is what
	 *	is tested: press, shift, control and caps lock through
	 *	pckbd.c's kbd_scan(), reading back the characters it produces.
	 *	That covers the tables and the modifier state machine, which is
	 *	where a keyboard driver is actually wrong; the 8042 delivery
	 *	path is the part only a real key press exercises, and it is
	 *	checked by the attach line and by intr_establish() above.
	 */
	{
		extern int kbd_scan();
		register int ok;

		/*
		 *	The codes are scan code set 1: 0x1e is 'a', 0x2e is
		 *	'c', 0x2a left shift, 0x1d control, 0x3a caps lock,
		 *	and a code with bit 7 set is that key going up.
		 */
		ok = kbd_scan(0x1e) == 'a';
		ok = ok && kbd_scan(0x9e) < 0;		/* key-up: nothing */
		ok = ok && kbd_scan(0x2a) < 0;		/* shift down */
		ok = ok && kbd_scan(0x1e) == 'A';
		ok = ok && kbd_scan(0xaa) < 0;		/* shift up */
		ok = ok && kbd_scan(0x1e) == 'a';	/* shift really released */
		check("the keyboard shift works and releases", ok);

		ok = kbd_scan(0x1d) < 0;		/* control down */
		ok = ok && kbd_scan(0x2e) == 03;	/* ^C */
		ok = ok && kbd_scan(0x9d) < 0;		/* control up */
		ok = ok && kbd_scan(0x2e) == 'c';
		check("control produces ^C and releases", ok);

		/*
		 *	Caps lock, including the two ways it is usually wrong:
		 *	it must not touch a non-letter, and its own key-up
		 *	must not toggle it back.
		 */
		ok = kbd_scan(0x3a) < 0;		/* caps down: toggles */
		ok = ok && kbd_scan(0xba) < 0;		/* caps up: no-op */
		ok = ok && kbd_scan(0x1e) == 'A';
		ok = ok && kbd_scan(0x02) == '1';	/* not '!' */
		ok = ok && kbd_scan(0x3a) < 0;		/* toggles back */
		ok = ok && kbd_scan(0x1e) == 'a';
		check("caps lock toggles on the press only", ok);
	}
}


/*
 * cpu_startup() -- the machine-dependent half of starting up.
 *
 * 4.3BSD splits startup this way: main() in sys/init_main.c does the
 * machine-independent sequence and calls here for anything that knows what
 * a bus is.  Right now there is no bus to configure and no memory to map --
 * the console loads the image at its physical address and it runs there --
 * so this is empty on purpose.  It exists so the split is in the right
 * place before there is anything to put in it.
 */
cpu_startup()
{
}

/*
 * System tables, allocated by bumping through physical memory above the
 * image.  These are the globals 4.3BSD's startup() fills with valloc, in
 * its order, and the names are its names.
 *
 * Only the ones with no dependencies are here so far: the resource maps
 * and the process table's storage.  inode, file, text, cblock and callout
 * need their headers before they can be allocated, and valloc requires the
 * type, so they come as their headers do.
 */
struct map	*swapmap;
struct map	*argmap;
struct map	*kernelmap;


/*
 * The u area: the per-process data that is swapped with the process.
 *
 * 4.3BSD keeps one `struct user u' and points u.u_procp at whichever
 * process is running; when a process is switched out its u area is copied
 * to its swap area.  There is one process so far, so this is the only u
 * area in existence and process 0 owns it.
 *
 * It lives in .bss rather than being allocated, because a process's u area
 * is addressed more often than anything else in the kernel and paying for
 * an indirect access to reach it buys nothing yet.
 */
struct user	u;

/*
 * Memory accounting.  physmem is what the machine has, maxmem is what the
 * kernel may use once its own tables are charged against it.  Both in
 * pages, as 4.3BSD has them.
 */
int	physmem;
int	maxmem;
int	firstaddr;		/* first free physical address, in pages */

/*
 * The memory a machine has, measured rather than believed.
 *
 * There is no E820 here -- that is a BIOS service and the console left real
 * mode long ago (vax386/docs/kernel-porting.md section 3).  So probe: write
 * two patterns a megabyte at a time and stop at the first address that does
 * not hold them.  Starting at 2MB skips the low megabyte, which belongs to
 * the console and its NVRAM, and the image, which is at 1MB.
 *
 * Returns the number of contiguous pages proven good, counting from 0 --
 * so it is a physmem a page allocator can be handed, not a guess.
 */
#define PROBESTART	(2*1024*1024)
#define PATTERN_A	0xa5a5a5a5
#define PATTERN_B	0x5a5a5a5a

memprobe()
{
	unsigned mb, good, a, b;
	register unsigned *p;

	good = PROBESTART / NBPG;
	for (mb = PROBESTART / (1024*1024); mb < 1024; mb++) {
		p = (unsigned *)(mb * 1024 * 1024);
		a = p[0];
		b = p[1];
		p[0] = PATTERN_A;
		p[1] = PATTERN_B;
		if (p[0] != PATTERN_A || p[1] != PATTERN_B) {
			p[0] = a;
			p[1] = b;
			break;
		}
		p[0] = a;		/* leave no marks */
		p[1] = b;
		good = (mb + 1) * (1024*1024) / NBPG;
	}
	return (good);
}

/*
 * maxdmap -- the largest data segment a process may have, in bytes.
 *
 * 4.3BSD sets this in vm_page.c from the DMAP resource map, which is how
 * the VAX sizes a paging segment: dmapsize(dmmin, dmmax), the number of
 * clicks the map can hand out.  getrlimit()/setrlimit() clamp
 * RLIMIT_DATA and RLIMIT_STACK to it, and the initial limits are MIN()s
 * against it.
 *
 * Here there is no DMAP.  A process's data lives in its own window, so the
 * largest segment it can have is bounded by the window, not by free
 * memory: an address past USER_VA + USER_SZ is not in the process at all,
 * however much RAM the machine has.  Setting this to ctob(maxmem) -- which
 * is what it did -- makes setrlimit accept a 60MB RLIMIT_DATA on a machine
 * whose largest possible data segment is 4MB, so the number the program is
 * told is not the number it will get.
 *
 * It is set in startup() to USER_SZ for that reason.
 */
unsigned	maxdmap;

/*
 * aston -- request an asynchronous trap.
 *
 * On the VAX this sets the AST level in the processor status word, and the
 * next return to user mode calls ast().  ASTs are how 4.3BSD delivers
 * signals and profiles a process.
 *
 * There is no AST mechanism here yet -- signals are not delivered and the
 * syscall path returns to user code with no hook on the way -- so this
 * records the request and does nothing with it.  The callers do not depend
 * on it: setpri() and the clock both call aston() to say
 * "something better may be runnable", and they set runrun as well, which is
 * what this machine's dispatcher actually reads.
 */
int	wantast;			/* set by aston(), read by nothing yet */

aston()
{

	wantast = 1;
}

/*
 * startup(firstaddr) -- 4.3BSD's machine-dependent half of main().
 *
 * `firstaddr' is the first free physical address above the image, in pages,
 * computed by locore as it does on the VAX.  Kernel virtual addresses are
 * physical here (see vax386/docs/kernel-porting.md), so the allocator is a
 * bump pointer and valloc() is three lines -- but the shape is 4.3BSD's, so
 * that a table moving in from 4.3BSD needs no change.
 */
/*
 * The buffer cache's memory: a static arena, NBUF headers of MAXBSIZE bytes
 * each, which is what ufs_bio.c's binit() expects.
 *
 *	THE REASON GIVEN HERE USED TO BE WRONG.  It said "this machine cannot
 *	map memory in later -- there are no page tables, so the buffer pool is
 *	a fixed size decided at build time".  There are page tables now, and
 *	the port maps memory for a living.  What is still true is the
 *	DECISION, which was never really about page tables: the pool is a
 *	fixed arena because it is carved out of the kernel image's BSS and
 *	never returned, so its size is a build-time constant and 16 buffers
 *	is what fits.  The distinction matters -- "cannot map" and "does not
 *	map" lead a reader to different conclusions about what would have to
 *	change to grow it.
 */
#define	NBUF	16
static	char	bufarena[NBUF * MAXBSIZE];
/*
 * The buffer *headers*, which 4.3BSD allocates with
 * valloc(buf, struct buf, nbuf) in startup() out of the kernel's virtual
 * memory.  There is no address-space allocator here, so buf had no
 * storage at all and stayed NULL: every binit() write landed at address
 * zero, and the "hash corruption" this port chased for a while was simply
 * the header array sitting in low memory and being overwritten by
 * whatever else lives there.  A static array is the honest equivalent.
 */
static	struct	buf bufheaders[NBUF];

startup(firstaddr)
	int firstaddr;
{
	register caddr_t v;
	caddr_t vstart;

	physmem = memprobe();
	printf("real mem  = %d\n", ctob(physmem));

	/*
	 * The spurious-interrupt test, and its polarity.
	 *
	 * With interrupts masked at boot nothing is in service, so the 8259's
	 * In-Service register reads zero and spuriousirq() must answer "yes,
	 * phantom".  Getting that backwards would swallow every real
	 * interrupt that reached the catch-all stub -- a system that runs
	 * until the first unexpected IRQ and then hangs with no message,
	 * which is worse than the intermittent trap the test exists to
	 * prevent.
	 */
	{
		extern int spuriousirq();

		check("nothing is in service with interrupts masked",
		    spuriousirq() == 1);

		/*
		 * And the handler that uses it, entered the way the CPU
		 * would enter it.  This path is otherwise reached only when
		 * the 8259 raises IRQ7 spuriously -- about one boot in ten --
		 * which is why its iret went wrong without anyone noticing:
		 * it took a general protection fault on the way out, and the
		 * boot simply died with no explanation.
		 */
		{
			extern int spurious_probe();

			check("a stray interrupt returns through trapdefault",
			    spurious_probe() == 0);
		}
	}

	/*
	 * Paging, before anything else that touches an address.
	 *
	 * pmap_bootstrap() fills a page directory that identity maps the low
	 * 16MB -- which covers the whole kernel image and every table carved
	 * from memory -- and maps the user region at USER_VA onto the same
	 * physical pages it already uses.  So this turns paging on without
	 * changing what any address means, and if the boot stays green the
	 * machinery is transparent and the next step can be judged alone.
	 */
	{
		extern int pmap_bootstrap(), pmap_va(), enable_paging();
		register int pa;

		pmap_bootstrap();
		enable_paging((int)IdlePTD);

		/*
		 * Verify through the tables the CPU now uses, not from the
		 * arithmetic that built them.  A mapping one entry off still
		 * resolves most addresses, so self-agreement proves nothing.
		 */
		pa = pmap_va((unsigned)pmap_bootstrap);
		check("the kernel's own code is mapped",
		    pa == (int)pmap_bootstrap);
		/*
		 *	THE WINDOW STARTS UNMAPPED.
		 *
		 *	It used to be identity-mapped -- USER_VA onto physical
		 *	USER_VA -- because it sat at 32MB inside RAM.  It is at
		 *	1GB now, above anything a physical address reaches, and
		 *	the idle context maps nothing there: a process's pages
		 *	appear only when its window is loaded.  Asking for the
		 *	address must therefore fail, and "fails" is the
		 *	property worth checking -- a mapping left behind by an
		 *	earlier context would be somebody else's memory.
		 */
		pa = pmap_va(USER_VA);
		check("the user window starts unmapped", pa == -1);
		pa = pmap_va((unsigned)IdlePTD);
		check("the page directory is mapped", pa == (int)IdlePTD);
		pa = pmap_va(0xb8000);
		check("the frame buffer is mapped", pa == 0xb8000);
	}

	/*
	 * The user region must not overlap the kernel.
	 *
	 * This was wrong and nothing noticed: USER_VA was 0x200000 and the
	 * image ends at about 0x20f000, so _kmemseg, _kmemmapent and
	 * _wdlabelread lived in the first 64K of the region the user program
	 * owns.  It survived because the program is 178 bytes and its stack
	 * is shallow -- luck that ends with the first larger program, and the
	 * symptom would have been malloc metadata corrupted by user code.
	 *
	 * The check is against the *real* end of the image, so it keeps
	 * working as the kernel grows rather than pinning a number.
	 */
	{
		/*
		 * Compared against a local, not against the macro.  "end" is
		 * a symbol, so "(unsigned)end <= USER_VA" is a comparison of
		 * two link-time constants, which ccom folds to
		 * "cmpl $_end,$33554432" -- an instruction the assembler
		 * cannot encode, and which as a comparison of constants
		 * cannot detect anything however it is encoded.  A local
		 * holding USER_VA makes the right side a real operand, so
		 * the check actually compares the linked address.
		 */
		{
			register unsigned uv = USER_VA;

			check("the user region is clear of the kernel image",
			    (unsigned)end <= uv);
			if ((unsigned)end > uv)
				DT("        kernel ends at %x, USER_VA is %x\n",
				    (unsigned)end, uv);
		}
	}

	/*
	 * The bump pointer starts above the image and walks up through
	 * physical memory as tables are carved out of it.
	 */
	v = (caddr_t)(firstaddr * NBPG);
	vstart = v;

#define	valloc(name, type, num) \
	(name) = (type *)v; v = (caddr_t)((name)+(num))

	/*
	 * The buffer cache's memory.  4.3BSD's startup() carves the buffer
	 * pages out of the memory left after the kernel and the tables, and
	 * sets nbuf to match.
	 *
	 *	The arena is static here, and the reason given for that used to
	 *	be "no page tables, so nothing can be mapped in later".  There
	 *	ARE page tables -- see pmap.c -- and the real reason is
	 *	different and older: the pool lives in the kernel image's BSS,
	 *	which is identity-mapped from boot and is never handed back,
	 *	so its size is fixed when the image is linked.  Growing it
	 *	would mean either a bigger static arena or a dynamic allocator
	 *	out of the page pool, and neither has been needed: NBUF is 16
	 *	because that is what fits.
	 *
	 * nbuf and bufpages are the numbers ufs_bio.c's binit() divides and
	 * multiplies by, so they have to agree with the arena: NBUF headers
	 * each holding MAXBSIZE bytes, which is NBUF * MAXBSIZE / NBPG pages.
	 */
	buf = bufheaders;
	buffers = bufarena;
	nbuf = NBUF;
	bufpages = NBUF * (MAXBSIZE / NBPG);

	/*
	 * The tables, in 4.3BSD's order and at 4.3BSD's sizes.  The sizes are
	 * the *variables* nproc, ninode, nfile and so on, not macros: those
	 * are set once, by sys/conf/param.c, from formulae over MAXUSERS, and
	 * this code only asks how big they came out.  vax/machdep.c reads
	 * exactly the same way.
	 *
	 * valloclim sets the end pointer as well as the base, because iget()
	 * walks to inodeNINODE and ihinit() threads a free list through the
	 * whole range.
	 */
#define	valloclim(name, type, num, lim) \
	(name) = (type *)v; v = (caddr_t)((lim) = ((name)+(num)))
	valloc(swapmap, struct map, nswapmap = nproc * 2);
	valloc(argmap, struct map, ARGMAPSIZE);
	valloc(kernelmap, struct map, nproc);
	valloc(cfree, struct cblock, nclist);
	valloc(callout, struct callout, ncallout);
	valloclim(inode, struct inode, ninode, inodeNINODE);
	valloc(namecache, struct namecache, nchsize);
	valloclim(file, struct file, nfile, fileNFILE);
	valloclim(proc, struct proc, nproc, procNPROC);
	valloclim(text, struct text, ntext, textNTEXT);
#ifdef QUOTA
	/*
	 *	The quota tables.  4.3BSD carves these in vax/locore.s next to
	 *	the rest; param.c sizes them (nquota, ndquot) and defines the
	 *	pointers, but nothing allocates them, so without this qtinit()
	 *	walks a free list built through a null pointer and the first
	 *	quota in the system fails with "quota: table is full" -- which
	 *	is what it said, on the first dqalloc, before this existed.
	 */
	valloclim(quota, struct quota, nquota, quotaNQUOTA);
	valloclim(dquot, struct dquot, ndquot, dquotNDQUOT);
#endif

	/*
	 * Clear the memory the tables were carved from.
	 *
	 * 4.3BSD's startup() does exactly this, a page at a time, right after
	 * the last valloc: "Clear space allocated thus far".  It is not
	 * housekeeping -- the initialisers downstream depend on it.  nchinit()
	 * ends with the comment "all else is zero already", ihinit() relies on
	 * the inode fields it does not set, and the resource maps start from
	 * zero.  Carving tables out of memory that the firmware happened to
	 * leave in some state gives a kernel whose behaviour depends on what
	 * was in RAM.
	 *
	 * That is not hypothetical: without this, namei() intermittently
	 * returned the wrong inode, because the name cache's nc_ip and nc_dev
	 * fields were stale and a lookup matched an entry that did not exist.
	 * The symptom moved when unrelated code changed, which is what
	 * uninitialised memory looks like.
	 */
	{
		register caddr_t p;

		for (p = vstart; p < v; p++)
			*p = 0;
	}

	/*
	 * Now that the memory is zero, the tables can be threaded.  Order
	 * matters: the clear above is what makes 4.3BSD's "all else is zero
	 * already" true, so anything that builds a list through the carved
	 * memory has to come after it.  Threading the callout free list
	 * before the clear left the queue empty and the first timeout()
	 * panicked with "timeout table overflow".
	 */
	{
		register int i;

		callfree = callout;
		for (i = 0; i < ncallout - 1; i++) {
			callout[i].c_next = &callout[i+1];
			callout[i].c_time = 0;
		}
		callout[ncallout-1].c_next = 0;
		calltodo.c_next = 0;
		calltodo.c_time = 0;
	}

	/*
	 * maxmem is what is left once the kernel's own allocations are
	 * charged against it, which is what the buffer cache is sized from.
	 */
	maxmem = physmem - btoc((int)v - firstaddr * NBPG);
	if (maxmem < 0)
		panic("startup: kernel does not fit in memory");

	/*
	 * The physical pages the kernel is not using, as a free list.
	 *
	 * `v' is where the carving stopped and `ctob(physmem)' is the top of
	 * usable memory, so those are the two ends of the pool.  Coherent
	 * builds the same list the same way in mchinit() and then hands all
	 * of user memory out of it.
	 */
	{
		extern int pmap_init_pages(), pmap_freecount();
		extern int pmap_alloc(), pmap_free();
		register int lo, hi, nfree, a, b, c;
		register unsigned *pa, *pb;

		lo = btoc((int)v);
		hi = btoc(ctob(physmem));
		nfree = pmap_init_pages(lo, hi);

		check("the page pool was built", nfree > 0);
		/*
		 *	THE POOL AS BUILT, before anything can take a frame
		 *	from it.  If the census here already shows a gap, the
		 *	reservation is part of pool construction; if it shows
		 *	none, ~2050 frames are taken by something during boot
		 *	and the trajectory says when.
		 */
		{
			extern void pmap_census();

			printf("boot: pool lo %x hi %x nfree %d\n",
			    ctob(lo), ctob(hi), nfree);
			pmap_census();
		}
		/*
		 *	And the swapper's thresholds, which are derived from
		 *	that pool: lotsfree, desfree and minfree are bytes in
		 *	4.3BSD's vmparam.h and page counts here.  vminit()
		 *	does the conversion and caps each at a fraction of
		 *	memory, so a small machine is not permanently below
		 *	its own high-water marks.
		 */
		{
			extern vminit();
			extern int lotsfree, desfree, minfree, maxslp, maxpgio;

			vminit();
			check("the swapper's thresholds are set",
			    lotsfree > 0 && desfree > 0 && desfree >= minfree
			    && minfree > 0);
			check("the swapper knows how long to wait",
			    maxslp > 0 && maxpgio > 0);
			printf("swapper: lotsfree %d desfree %d minfree %d maxslp %d\n", lotsfree, desfree, minfree, maxslp);
		}
		/*
		 *	The pageout daemon's threshold.  A full pool is above
		 *	it, which is what stops idle() paging out a machine
		 *	that has nothing to gain from it.
		 */
		{
			extern int pmap_needspageout();

			check("a full pool needs no pageout",
			    pmap_needspageout() == 0);
		}
		printf("page pool: %d pages free, %x..%x\n", nfree,
		    ctob(lo), ctob(hi));

		/*
		 * And the swap area, if the config named one.  This is the
		 * machine's own report -- "swap: 32512 blocks, 4064 pages"
		 * at boot is how you know the partition was found, and its
		 * absence is how you know it was not, without reading code.
		 */
		{
			extern swapinit();

			swapinit();
		}

		/*
		 * How many FULLY RESIDENT windows the pool could back.
		 *
		 * This number is a worst case and not a process limit, and
		 * the distinction is the whole of demand paging.  Before it,
		 * every page of a window had to be backed or the process
		 * faulted, so the pool bounded the process count and the
		 * number mattered: 15820 pages over 256 a window was 61
		 * processes against a table of 84.
		 *
		 * Now a window costs one page table and then only what the
		 * program touches (pmap_demand).  The pool bounds RESIDENT
		 * PAGES; nproc bounds processes.  The number is still
		 * reported, because "the machine can hold seven processes
		 * each using all of its 4MB" is worth knowing before
		 * somebody runs a build on it -- but a machine with 84
		 * processes each using 100KB is not in trouble, and the old
		 * threshold of 16 windows would have failed this build
		 * while the machine was fine.
		 *
		 * Four is the honest minimum: with USER_SZ at 4MB and a
		 * ~30MB pool, fewer than four fully-resident windows would
		 * mean the window really was too large for the machine.
		 */
		printf("page pool: room for %d fully resident windows of %d pages\n",
		    nfree / (USER_SZ / NBPG), USER_SZ / NBPG);
		printf("page pool: %d pages free, windows are demand-filled\n",
		    nfree);
		/*
		 *	Two, not four.  The window is 16MB now and the pool is
		 *	57MB, so three processes could each be FULLY resident
		 *	at once -- and since windows are demand-filled, three
		 *	fully resident ones is already a worst case nobody
		 *	hits.  What this check is for is that the pool can back
		 *	more than one window at all; asking for four would be
		 *	asserting a pool size rather than a working allocator.
		 */
		/*
		 *	What the machine must be able to do is CREATE a
		 *	process: one window's page table, plus a page to run
		 *	on.  "Several fully resident windows" was a pool-size
		 *	assertion that only held on a big machine, and it is
		 *	the wrong question now that the minimum size is a
		 *	design goal -- a 4MB machine with 202 frames is a
		 *	working machine, not a broken one.
		 */
		/*
		 *	A window needs one page-table page per 4MB chunk --
		 *	1024 entries of 4KB -- so two for the 8MB window.
		 *	Written out rather than named NCHUNK, which is
		 *	pmap.c's private spelling of the same arithmetic.
		 */
		check("the pool can back a window's page table",
		    nfree >= USER_SZ / (1024 * NBPG));

		/*
		 *	AND THE TOP OF RAM.
		 *
		 *	The pool must reach the last page of the machine, because
		 *	that page is RAM and the kernel reaches every pool page's
		 *	contents through the identity map.  This is a claim about
		 *	the page directory that nothing else tests: allocation
		 *	ascends from the bottom, so a small machine may never
		 *	allocate a page up here.
		 *
		 *	It goes straight there -- the last page of RAM, written
		 *	through the identity map and read back.  If the map stops
		 *	short, this is a kernel-mode fault at boot, which is the
		 *	answer worth having loudly rather than a panic later.
		 *
		 *	No window guard any more: the window was 32MB..40MB and
		 *	a 40MB machine had its last page inside it.  At 1GB there
		 *	is no such collision and the probe is unconditional.
		 */
		{
			extern int pmap_top();
			register int top = pmap_top();
			register unsigned *hp;
			unsigned hpa;

			check("the pool reaches the top of RAM",
			    top == btoc(ctob(physmem)));
			printf("page pool: top %d clicks, %d KB above RAM base\n",
			    top, ctob(top) / 1024);

			hpa = (unsigned)ctob(top - 1);
			hp = (unsigned *)hpa;
			*hp = 0xfeedface;
			check("the last page of RAM is addressable",
			    *hp == 0xfeedface);
			check("and it maps to itself",
			    pmap_va(hpa) == hpa);
			*hp = 0;
		}

		/*
		 * Allocate, prove the pages are distinct and writable, free,
		 * and get them back.  A free list that hands out the same
		 * page twice, or loses it, is the kind of bug that shows up
		 * later as two processes overwriting each other -- so it is
		 * worth asking directly.
		 */
		a = pmap_alloc(1);
		b = pmap_alloc(1);
		c = pmap_alloc(3);
		check("pages can be allocated", a != 0 && b != 0 && c != 0);
		check("allocated pages are distinct", a != b && b != c);
		if (a && b && c) {
			register int k;

			pa = (unsigned *)ctob(a);
			pb = (unsigned *)ctob(b);
			*pa = 0xa5a5a5a5;
			*pb = 0x5a5a5a5a;
			check("a page holds what was written to it",
			    *pa == 0xa5a5a5a5 && *pb == 0x5a5a5a5a);
			check("writing one page leaves the other alone",
			    *pa == 0xa5a5a5a5);

			/*
			 * Contiguity means the three clicks of the run are
			 * three consecutive physical pages, all writable and
			 * all distinct.  Writing a different word into each
			 * and reading them back is the only way to know:
			 * "c+1" is an address, not an assertion.
			 */
			for (k = 0; k < 3; k++)
				*(unsigned *)ctob(c + k) = 0xc0de0000 + k;
			check("a run of three is three writable pages",
			    *(unsigned *)ctob(c) == 0xc0de0000 &&
			    *(unsigned *)ctob(c + 1) == 0xc0de0001 &&
			    *(unsigned *)ctob(c + 2) == 0xc0de0002);

			check("the pool shrank by what was taken",
			    pmap_freecount() == nfree - 5);

			pmap_free(a, 1);
			pmap_free(b, 1);
			pmap_free(c, 3);
			/*
			 * Equality, not ">=": five taken and five given back
			 * is the whole of the accounting.  This check failed
			 * first because the test itself leaked a page, which
			 * is the useful direction for it to fail in.
			 */
			check("freeing returns every page taken",
			    pmap_freecount() == nfree);

			/*
			 *	PROCESS 0 GETS A WINDOW, now that there is one
			 *	to give it.
			 *
			 *	The bootstrap self-test drives syscall routines
			 *	directly, with user buffers at USER_VA, and it
			 *	used to be handed an identity mapping so those
			 *	buffers were real memory.  The window is at 1GB
			 *	and there is no such mapping, so process 0 gets
			 *	a slot like any process -- two pages present is
			 *	all its own code touches.
			 *
			 *	Failure is not fatal here: a machine too small
			 *	to hold two pages will fail the checks that
			 *	need them and say so, which is a better report
			 *	than a panic during startup.
			 */
			{
				extern int pmap_setup_idle();

				check("process 0 has a window",
				    pmap_setup_idle(2) == 1);
			}

			/*
			 * And the guard fork relies on.  Drain the pool --
			 * far cheaper than allocating dozens of windows --
			 * and confirm that fork would now refuse rather than
			 * create a process with nowhere to run.
			 */
			{
				extern pmap_canalloc();

				/*
				 *	Drained to ONE page free, not to a
				 *	hundred: fork is refused below the
				 *	reserve (pmap.c's PMRESERVE, which is a
				 *	policy number and does not belong here).
				 *	With copy-on-write a fork needs one page
				 *	-- the child's table -- so the boundary
				 *	is "is there room to start", and one
				 *	page is unambiguously not.
				 */
				check("fork is allowed while the pool is full",
				    pmap_canalloc() == 1);
				/*
				 *	The pool is ONE run now.  It used to
				 *	be two -- below the user window and
				 *	above it, with the window's 4MB chunk
				 *	excluded -- so draining it took two
				 *	allocations.  The window is at 1GB and
				 *	nothing is carved out, so one run of
				 *	the whole pool but its last page is
				 *	exactly what "drained" means, and it
				 *	makes "fork is refused" a question
				 *	about the reserve rather than about
				 *	arithmetic.
				 */
				{
					extern int pmap_bot(), pmap_freecount();
					register int bot = pmap_bot();
					register int top = pmap_top();
					int r1, n1, f0;

					/*
					 *	Count what is actually free:
					 *	process 0's window and the
					 *	test's own pages are already
					 *	taken, so "top - bot" is not
					 *	the number available.
					 */
					f0 = pmap_freecount();
					n1 = f0 - 1;
					r1 = (n1 > 0 && bot >= 0) ?
					    pmap_alloc(n1) : 0;
					check("the pool could be drained", r1 != 0);
					if (r1) {
						check("fork is refused when the pool is short",
						    pmap_canalloc() == 0);
						pmap_free(r1, n1);
						/*
						 *	Back to what was free
						 *	BEFORE the drain, not
						 *	to `nfree', which was
						 *	counted before
						 *	process 0's window
						 *	took its pages.
						 */
						check("the pool comes back after draining",
						    pmap_freecount() == f0);
					}
				}
			}

			/*
			 * And the mapping machinery itself: remapping an
			 * address must change what it means, which needs the
			 * TLB flushed.  Without this test "the child sees the
			 * parent's memory" is indistinguishable from a missing
			 * flush, a wrong window, or a shared page.
			 */
			{
				extern int pmap_maptest();
				register int ok;

				ok = pmap_maptest();
				check("remapping an address changes its meaning",
				    ok == 1);
				if (ok != 1)
					DT("        maptest returned %d\n", ok);
			}

			/*
			 *	Shared read-only text: two slots asking for the
			 *	same (inode, offset) must get the SAME physical
			 *	page, and the second ask must not read the file.
			 *
			 *	This is the table's contract and it is checked
			 *	directly rather than inferred from a shell
			 *	running `ls' twice: "the same page came back" is
			 *	one comparison, and "the reference count went
			 *	up" is one more.
			 */
			{
				extern int pmap_textmap(), pmap_textcount();
				extern unsigned pmap_slot_phys();
				extern pmap_useralloc(), pmap_freepages();
				extern pmap_uload_identity();
				int ndx1, ndx2, p1, p2, f1, f2, ok;

				/*
				 * Above the two the next test uses (80,
				 * 81), so the three do not fight over a
				 * slot.
				 */
				ndx1 = 82;
				ndx2 = 83;
				ok = 0;
				if (pmap_useralloc(ndx1) &&
				    pmap_useralloc(ndx2)) {
					/*
					 * A device and inode that no real
					 * file has, so this cannot collide
					 * with a program's own text.
					 */
					p1 = pmap_textmap(ndx1,
					    (unsigned)USRTEXT, -1, -1, 0,
					    NBPG, &f1, (struct text *)0);
					p2 = pmap_textmap(ndx2,
					    (unsigned)USRTEXT, -1, -1, 0,
					    NBPG, &f2, (struct text *)0);
					ok = (p1 > 0 && p1 == p2 &&
					    f1 == 1 && f2 == 0);
					check("two slots share one text page",
					    ok);
					if (!ok)
						DT("        p1 %x p2 %x fresh %d %d\n",
						    p1, p2, f1, f2);
					check("the shared text page is counted twice",
					    pmap_textcount(1) >= 1);
					/*
					 * And letting go must not free a
					 * page the other still maps.
					 */
					pmap_freepages(ndx1);
					pmap_uload_identity();
					check("text survives one of its sharers",
					    pmap_textcount(0) >= 1);
				} else {
					check("text sharing could be tested", 0);
				}
				pmap_freepages(ndx1);
				pmap_freepages(ndx2);
				pmap_uload_identity();
			}

			/*
			 *	The fault decision, and the thing it exists for.
			 *
			 *	A write to read-only text is a fault on a
			 *	PRESENT page.  The trap handler used to hand
			 *	that to pmap_demand(), which answers "present,
			 *	done" -- so the instruction was re-run for
			 *	ever and the machine hung with no output.  The
			 *	decision is pmap_fault() now, and it must say
			 *	NO for exactly that case so the process gets
			 *	SIGSEGV instead.
			 */
			{
				extern int pmap_fault(), pmap_textmap();
				extern int pmap_useralloc(), pmap_resetwindow();
				extern int pmap_freepages(), pmap_demand();
				extern pmap_uload(), pmap_uload_identity();
				int fndx, fpa, ffr;

				fndx = 75;
				if (pmap_useralloc(fndx)) {
					fpa = pmap_textmap(fndx,
					    (unsigned)USRTEXT, -5, 91, 0,
					    NBPG, &ffr, (struct text *)0);
					check("a text page is mapped for the fault test",
					    fpa > 0);
					/*
					 *	Error code 3: present, write.
					 *	Must be a real fault.
					 */
					check("a write to text is a real fault",
					    pmap_fault(fndx, (unsigned)USRTEXT,
					    3) == 0);
					/*
					 *	Error code 2: absent, write.  A
					 *	fresh anonymous page must still
					 *	be demand-paged.
					 */
					check("an absent page is still demand-paged",
					    pmap_fault(fndx,
					    (unsigned)(USRTEXT + NBPG),
					    2) == 1);
					pmap_freepages(fndx);
					pmap_uload_identity();
				} else
					check("the fault test could get a slot", 0);
			}

			/*
			 *	And the purge: once an inode's cached text is
			 *	retired, a later exec must read the file again
			 *	rather than be handed the old page.
			 *
			 *	This is what makes rewriting a binary safe.
			 *	Without it the text table is keyed by (device,
			 *	inode, page offset) and nothing else, so writing
			 *	a new /bin/cat over an old one and exec'ing it
			 *	runs the OLD program -- every page it already has
			 *	comes from cache.
			 */
			{
				extern int pmap_textmap(), pmap_textpurge();
				extern pmap_useralloc(), pmap_freepages();
				extern pmap_uload_identity();
				int ndx, q1, q2, g1, g2;

				/*
				 *	Slot 79, freed by the eviction test
				 *	above; 80 and 81 belong to the window
				 *	test below.
				 */
				ndx = 79;
				if (pmap_useralloc(ndx)) {
					q1 = pmap_textmap(ndx, (unsigned)USRTEXT,
					    -7, 1234, 0, NBPG, &g1,
					    (struct text *)0);
					check("a text page can be cached", q1 > 0 && g1 == 1);
					pmap_textpurge(-7, 1234);
					/*
					 *	Same key, different slot: the
					 *	cache must NOT serve the page
					 *	it just retired.
					 */
					pmap_freepages(ndx);
					if (pmap_useralloc(ndx)) {
						q2 = pmap_textmap(ndx,
						    (unsigned)USRTEXT,
						    -7, 1234, 0, NBPG, &g2,
						    (struct text *)0);
						check("purged text is not served from cache",
						    q2 > 0 && g2 == 1);
						if (q2 <= 0 || g2 != 1)
							DT("        q1 %x q2 %x fresh %d %d\n",
							    q1, q2, g1, g2);
					} else
						check("the purge test could get a slot", 0);
				} else
					check("the purge test could get a slot", 0);
				pmap_freepages(ndx);
				pmap_uload_identity();
			}

			/*
			 * And the property fork depends on: two slots' windows
			 * are separate memory.  Written through, in turn, with
			 * the load in between -- which is what a context
			 * switch does.
			 *
			 * Two high slots are used so that nothing else is
			 * running with them.
			 */
			{
				extern int pmap_useralloc(), pmap_uload();
				extern int pmap_demand();
				extern pmap_freepages(), pmap_uload_identity();
				int	s1, s2, a, b;

				s1 = 80;
				s2 = 81;
				/*
				 *	A fresh slot starts EMPTY -- there is no
				 *	identity fallback to copy from any more
				 *	-- so each page this test writes has to
				 *	be demanded first.  A bare store into an
				 *	unmapped window is a kernel write, and a
				 *	panic rather than a fault.
				 */
				if (pmap_useralloc(s1) && pmap_useralloc(s2) &&
				    pmap_demand(s1, (unsigned)USER_VA) == 1 &&
				    pmap_demand(s2, (unsigned)USER_VA) == 1) {
					pmap_uload(s1);
					*(char *)USER_VA = 0x41;	/* 'A' */
					pmap_uload(s2);
					*(char *)USER_VA = 0x42;	/* 'B' */
					pmap_uload(s1);
					a = *(char *)USER_VA;
					pmap_uload(s2);
					b = *(char *)USER_VA;
					check("writing one window leaves the other alone",
					    a == 0x41 && b == 0x42);
					if (a != 0x41 || b != 0x42)
						DT("        slot1 %x slot2 %x\n",
						    a, b);
					pmap_freepages(s1);
					pmap_freepages(s2);
				} else
					check("two windows could be allocated", 0);
				pmap_uload_identity();
			}

			/*
			 * (A probe that wrote test values into the live page
			 * table lived here and destroyed the identity mapping
			 * -- it faulted two checks later with CR2 pointing
			 * into the kernel's own text.  The mechanism it was
			 * asking about is already covered by pmap_maptest(),
			 * which allocates its own pages and restores the
			 * entry it changed.)
			 */
		}
	}

	/*
	 * Resource maps.  swapmap covers the swap area, which does not exist
	 * yet, so it is initialised empty; argmap and kernelmap are what
	 * 4.3BSD sizes them to.
	 */
	/*
	 * The process free list.  4.3BSD's main() calls pqinit() right after
	 * the tables are carved: it threads every slot but proc[0] onto
	 * freeproc and puts proc[0] at the head of allproc.  Without it
	 * freeproc is NULL and the first fork() finds nowhere to put a
	 * child -- which is what "the process table had room for the demo"
	 * reported last time this was tried.
	 *
	 * It also fills pidhash, which pfind() walks.
	 */
	{
		extern pqinit();
		pqinit();
		check("the process free list is threaded", freeproc != NULL);
		check("process 0 heads allproc", allproc == &proc[0]);
	}
	rminit(kernelmap, ARGMAPSIZE, 1, "kernelmap", nproc);
	rminit(argmap, ARGMAPSIZE, 1, "argmap", ARGMAPSIZE);

	printf("avail mem = %d\n", ctob(maxmem));
	/*
	 *	The window, not free memory: see maxdmap's comment.  A data
	 *	segment cannot be larger than the address space it lives in,
	 *	and RLIMIT_DATA is a promise about addresses.
	 */
	maxdmap = USER_SZ;

	/*
	 * Set up process 0, the swapper, exactly as 4.3BSD's main() does.
	 * There is no scheduler yet and no other process to schedule, but a
	 * kernel that cannot name its own process cannot grow one.
	 */
	{
		register struct proc *p;
		register int i;

		p = &proc[0];
		/*
		 * p_ndx indexes pcbtab[], usave[] and kstack[].  It is zero
		 * for the first slot because the slot *is* proc, but saying so
		 * is cheaper than relying on the table having been zeroed --
		 * and on a machine where a wrong index is a silent write into
		 * another process's context, it is worth saying.
		 */
		p->p_ndx = 0;
		p->p_szpt = 1;
		p->p_stat = SRUN;
		p->p_flag |= SLOAD|SSYS;
		p->p_nice = NZERO;
		/*
		 * NOT "nproc = 1".  nproc is the *size of the process
		 * table*, which sys/conf/param.c set from MAXUSERS; the
		 * variable that means "nothing is running" is noproc, and the
		 * count of live processes is the list allproc.  The port had
		 * nproc doing duty as a runnable count, which is why it
		 * disagreed with param.c's formula and was 1 instead of 84.
		 */
		noproc = 0;

		u.u_procp = p;
	}

		/*
		 * A user access that faults must come back as an
		 * error, and not as a panic.
		 *
		 * This is the property the rest of the kernel relies
		 * on and the one that used to be missing.  copyin,
		 * copyout and the byte primitives reach addresses
		 * they have *computed* -- a name buffer, an exec
		 * argument vector, a signal frame -- and until now a
		 * computed address that was wrong took the machine
		 * down with a register dump, because trap.c's
		 * kernel-mode arm ended in panic().
		 *
		 * The faults here are real.  USER_VA + USER_SZ is one
		 * page past the end of the window and nothing maps
		 * it, so this asks the page table exactly the
		 * question a user program asks it by lying, and the
		 * answer has to be an error either way.
		 */
		{
			extern int pmap_useralloc(), pmap_uload();
			extern int pmap_demand();
			extern pmap_freepages(), pmap_uload_identity();
			extern unsigned physaddr();
			extern int copyin(), copyout(), fubyte(), subyte();
			char	buf[4];
			int	slot, saved, i;

			slot = 82;
			saved = u.u_procp->p_ndx;
			/*
			 *	Demand the page before writing it: a fresh slot
			 *	has no pages, and a kernel write to an unmapped
			 *	window is a panic.
			 */
			if (pmap_useralloc(slot)) {
			    if (pmap_demand(slot, (unsigned)USER_VA) != 1) {
				check("the physaddr test could demand a page", 0);
				pmap_freepages(slot);
				pmap_uload_identity();
			    } else {
				pmap_uload(slot);
				/*
				 * physaddr() answers for the process
				 * that is running, which it identifies
				 * by p_ndx.  Point it at the test's
				 * slot for the duration and put it
				 * back afterwards -- the alternative
				 * is a physaddr() that answers about
				 * whatever mapping is loaded, which is
				 * the thing this check exists to
				 * distinguish.
				 */
				u.u_procp->p_ndx = slot;
				check("the window resolves to a physical address",
				    (int)physaddr(USER_VA) >= 0);
				if ((int)physaddr(USER_VA) < 0)
					DT("        USER_VA did not resolve\n");

				*(char *)USER_VA = 'Z';
				check("a valid user read still reads",
				    fubyte((caddr_t)USER_VA) == 'Z');

				{
					check("a faulted user read is an error",
					    fubyte((caddr_t)(USER_VA + USER_SZ)) == -1);
				}
				check("a faulted user write is an error",
				    subyte((caddr_t)(USER_VA + USER_SZ), 'X') == -1);

				/*
				 * And the machine is still here to ask
				 * the next question.  A fault caught
				 * badly would show up as either a
				 * panic above or as a valid access
				 * that no longer works.
				 */
				check("a valid read still works after a fault",
				    fubyte((caddr_t)USER_VA) == 'Z');

				for (i = 0; i < 4; i++)
					buf[i] = 'q';
				check("copyin past the window fails",
				    copyin((caddr_t)(USER_VA + USER_SZ - 2),
				    (caddr_t)buf, 4) == EFAULT);
				check("and it copied nothing",
				    buf[0] == 'q' && buf[1] == 'q' &&
				    buf[2] == 'q' && buf[3] == 'q');

				*(char *)USER_VA = 'K';
				buf[0] = 0;
				buf[1] = 0;
				check("copyin from the window works",
				    copyin((caddr_t)USER_VA, (caddr_t)buf, 2) == 0 &&
				    buf[0] == 'K');

				buf[0] = 'M';
				buf[1] = 'N';
				check("copyout into the window works",
				    copyout((caddr_t)buf, (caddr_t)USER_VA, 2) == 0 &&
				    *(char *)USER_VA == 'M' &&
				    *(char *)(USER_VA + 1) == 'N');

				u.u_procp->p_ndx = saved;
				pmap_freepages(slot);
				pmap_uload_identity();
			    }
			} else
				check("a window could be allocated for the test", 0);
		}

}


/*
 * dumpmag -- "this area holds a dump", for whoever reads it.
 *
 *	The dump is raw physical memory with no header (see
 *	vax386/docs/dump-format.md), so there is nothing in it that says
 *	whether it IS a dump: the area is the swap partition, and after a
 *	boot that did not panic it holds swap pages instead.  Upstream answers
 *	this with a constant variable whose dumped value a reader compares
 *	against -- sys/vax/machdep.c: `int dumpmag = 0x8fca0101;' -- and this
 *	port had none, which meant a reader could only guess from dumpsize.
 *
 *	The constant is written into memory by dumpsys() immediately before
 *	the pages are copied, so the copy carries it.  That is why it is a
 *	variable and not a header: the dump is a photograph of memory, and the
 *	cheapest place to put a marker in a photograph is in the subject.
 *
 *	Deliberately NOT cleared at boot: clearing it would have to write to
 *	the dump device, and a boot that has not yet run swapon may be
 *	sitting on the previous crash's dump.  swapon is what destroys it,
 *	which is why a reader must run before swapon does.
 */
int	dumpmag = 0x8fca0101;

/*
 * doadump -- take the dump, from the one place that asks for it.
 *
 *	On the VAX this is an SCB vector the console switch drops into, and
 *	vax/Locore.c's whole body is a call to dumpsys().  This machine has no
 *	such switch, so the caller is panic(): the case that matters, because
 *	a panic without a dump is a halt with a backtrace on the screen and
 *	nothing left to take away and read at leisure.
 */
doadump()
{

	dumpsys();
}

/*
 * boot -- flush the file systems and stop, after 4.3BSD's vax/machdep.c.
 *
 * Called from reboot(2), which is what /etc/halt and /etc/reboot exec into
 * (they sync and then make the syscall).  The order matters and is upstream's:
 *
 *	xumount(NODEV)	drop text segments, so their inodes are not pinned
 *	update()	write superblocks, inodes, and every dirty buffer
 *	drain		wait for buffers still busy -- see below
 *	resettodr()	put the clock back, if it has been adjusting it
 *
 * and only then stop the machine.
 *
 * Why this exists at all, and why it is not tidiness: this kernel used to
 * stop at the end of the boot self-test by calling halt() directly, and
 * `shutdown -h now' reached the same place by exec'ing /etc/halt -- which was
 * not on the medium, so the exec failed, shutdown killed init, and init
 * exiting halted the machine.  Three paths, none of which flushed anything.
 * The result was visible from outside: a cleanly shut down disk came back
 * with an orphaned inode and a wrong superblock summary, because those were
 * still in the buffer cache when the processor stopped.
 *
 * The drain loop is upstream's and is honest about our hardware.  Every
 * transfer this port does is synchronous -- wdstrategy() finishes the I/O in
 * the caller's context -- so no buffer is ever busy here and the first pass
 * reports zero.  It is kept because when the disk becomes interrupt-driven
 * this is the one place that would otherwise start losing writes quietly,
 * and because a loop that says "0 busy" is a check that the synchronous
 * claim is still true.  There is no DELAY() on this machine to sleep with,
 * so the wait between passes is a counted spin rather than a calibrated one.
 */
/*
 * dumppages -- how many pages of memory the dump area can hold.
 *
 *	4.3BSD does this arithmetic inside dumpsys() and nowhere else:
 *	`dumplo = psize - physmem', in 512-byte blocks, because on the VAX a
 *	page IS a block.  Two things are different here.  NBPG is 4096, so the
 *	page count has to be multiplied out before it meets a partition
 *	measured in sectors, and getting that wrong silently halves or
 *	octuples the area.  And when memory is bigger than the area, 4.3BSD
 *	lets dumplo clamp to zero and dumps every page anyway -- writing past
 *	the end of the partition into whatever follows it, which on this
 *	machine is the root file system.  Here the count is clamped to what
 *	fits and dumpsys() reports the shortfall, so the loss is a sentence
 *	in the console log instead of a corrupt file system.
 *
 *	Returns 0 when there is no usable area at all.
 */
int
dumppages(dev)
	dev_t dev;
{
	register long size;

	if (dev == NODEV || major(dev) < 0 || major(dev) >= nblkdev)
		return (0);
	if (bdevsw[major(dev)].d_psize == 0)
		return (0);
	size = (*bdevsw[major(dev)].d_psize)(dev);
	if (size <= 0)
		return (0);
	size = (size - dumplo) / (NBPG / 512);
	if (size > (long)physmem)
		size = (long)physmem;
	if (size <= 0)
		return (0);
	return ((int)size);
}

/*
 * dumpsys -- write memory to the dump device.
 *
 *	4.3BSD's, with the block arithmetic moved into dumppages() so that
 *	the boot self-test can ask the same question.  It is called from
 *	panic() with the machine already broken, so nothing here may sleep,
 *	allocate, or take a lock: the driver writes page by page in the
 *	caller's context and the buffer is on the stack.
 *
 *	The report says how much went to the disk and how much did not.  A
 *	bare "dump succeeded" after sixteen of thirty-two megabytes is the
 *	kind of true statement that costs somebody an afternoon of reading a
 *	truncated trace as if it were complete.
 */
dumpsys()
{
	register int err, pages;

	dumpsize = 0;
	if (dumpdev == NODEV) {
		printf("\ndump: no dump device\n");
		return;
	}
	if (major(dumpdev) >= nblkdev ||
	    bdevsw[major(dumpdev)].d_dump == 0) {
		printf("\ndump: dev %x has no dump entry\n", dumpdev);
		return;
	}
	if (dumplo == 0) {
		pages = dumppages(dumpdev);
		if (pages > 0)
			dumplo = (*bdevsw[major(dumpdev)].d_psize)(dumpdev) -
			    (long)pages * (NBPG / 512);
	}
	if (dumplo < 0)
		dumplo = 0;
	printf("\ndumping to dev %x, offset %d\n", dumpdev, dumplo);
	/*
	 *	The marker goes in before the copy, so the copy contains it.
	 *	It is set unconditionally -- including when the dump may then
	 *	fail -- because a partial dump should still be recognisable as
	 *	one, with dumpsize saying how much arrived.
	 */
	dumpmag = 0x8fca0101;
	printf("dump ");
	err = (*bdevsw[major(dumpdev)].d_dump)(dumpdev);
	switch (err) {

	case ENXIO:
		printf("device bad");
		break;

	case EFAULT:
		printf("device not ready");
		break;

	case EINVAL:
		printf("area improper");
		break;

	case EIO:
		printf("i/o error");
		break;

	default:
		printf("succeeded");
		break;
	}
	if (dumpsize > 0 && dumpsize < physmem)
		printf(", %d of %d pages", dumpsize, physmem);
	printf("\n");
}

boot()
{
	extern int xumount();
	extern int resettodr();
	int howto;

	/*
	 * reboot(2) is syscall 55, built like every other call: the
	 * dispatcher copies sy_narg words into u.u_arg and points u.u_ap
	 * there, and calls the handler with no arguments.  Reading the
	 * argument through u.u_ap is the 4.3BSD convention (the VAX's
	 * reboot() does the same through its own u.u_ap).
	 *
	 * This used to be boot(ap) and read ap[0], a shape from before the
	 * dispatcher passed arguments through u.u_arg.  With that call
	 * gone it read the uninitialised first parameter slot instead of
	 * the howto word, and the syscall stopped after doing nothing
	 * visible -- halt(8) and reboot(8) printed no "rebooting..." and
	 * the machine never reset.
	 */
	howto = u.u_ap[0];

	if ((howto & RB_NOSYNC) == 0 && bfreelist[0].b_forw != 0) {
		register struct buf *bp;
		register int i, iter, nbusy;

		splnet();
		printf("syncing disks... ");
		xumount(NODEV);
		update();

		nbusy = 0;
		for (iter = 0; iter < 20; iter++) {
			nbusy = 0;
			for (bp = &buf[nbuf]; --bp >= buf; )
				if ((bp->b_flags & (B_BUSY|B_INVAL)) == B_BUSY)
					nbusy++;
			if (nbusy == 0)
				break;
			printf("%d ", nbusy);
			for (i = 0; i < 10000; i++)
				;
		}
		if (nbusy)
			printf("giving up\n");
		else
			printf("done\n");
		resettodr();
	}
	splx(0);

	/*
	 * Stop.  RB_HALT is what /etc/halt asks for; everything else --
	 * including RB_AUTOBOOT -- is also a halt here, and the reason is
	 * worth stating rather than hiding: this machine has no reset the
	 * kernel can rely on.  The 8042's pulse-line command (0xFE to port
	 * 0x64) is the usual one and QEMU honours it, so RB_AUTOBOOT tries
	 * it and halts if the machine is still here afterwards.
	 */
	if ((howto & RB_HALT) == 0) {
		printf("rebooting...\n");
		outb(0x64, 0xfe);
	}

	printf("halted\n");
	halt();
}
