/*
 * intr.c -- dispatch of the 8259 interrupt lines to drivers.
 *
 * WHAT THIS REPLACES.  Until now the kernel had exactly two hardware
 * interrupts it could take: the clock (vector 32) and the legacy x87 error
 * (vector 45).  Both had a bespoke assembly stub, and every other line's
 * vector pointed at trapdefault, which says "an interrupt with no handler".
 * So no device could raise one -- and because of that, every device was
 * serviced by being POLLED from the clock: `cnpoll' for the console,
 * `compoll' for the serial lines, `wepoll' for the ethernet -- all of
 * which are gone now that a line can be delivered to its driver.
 *
 * WHAT A DRIVER DOES NOW.  It calls
 *
 *	intr_establish(irq, func, name)
 *
 * with its interrupt line, an `int func(int irq)' handler, and a name for
 * the boot message.  That installs the line's IDT gate, records the handler,
 * and UNMASKS the line at the 8259 -- in that order, so the line cannot
 * deliver an interrupt before there is something to answer it.
 * intr_disestablish() masks the line again and forgets the handler.
 *
 * WHERE THE HANDLER RUNS.  From the line's stub in locore.s, through
 * irqdispatch(), with interrupts disabled (an interrupt gate clears IF) and
 * on the interrupt stack, which here is whichever stack the interrupted code
 * was on -- this port has no separate interrupt stack.  A handler must not
 * sleep; it wakes whatever was waiting with wakeup(), as 4.3BSD's do.
 *
 * THE EOI IS SENT HERE, not in each driver, and the order matters: a line on
 * the slave 8259 is acknowledged at the slave first and then at the master's
 * cascade input.  Getting that order wrong leaves the master's IRQ2 in
 * service and the machine takes no further interrupts below priority 2 --
 * which looks like every device dying at once.
 */

#include "param.h"
#include <machine/i386.h>
#include "systm.h"
#include "autoconf.h"
#include "errno.h"

#define	NIRQ	16

/*
 * One entry per line.  A NULL ih_func means the line is not established and
 * is masked at the 8259, so the stub cannot be reached for it.
 */
struct intrhand {
	int	(*ih_func)();	/* the handler, or 0 */
	char	*ih_name;	/* for the boot summary and the count */
	int	ih_count;	/* how many times it has run */
	int	ih_nohand;	/* times it fired with no handler: must be 0 */
};

struct intrhand intrhand[NIRQ];

/*
 *	THE SOFT PRIORITY LADDER.
 *
 *	4.3BSD on the VAX raises a priority level in the PSR: splbio blocks
 *	everything at or below disk level, splnet and spltty block their own
 *	classes, splclock blocks all.  This machine has no such register, so
 *	the same thing is done by masking 8259 lines, which is what
 *	386BSD's icu.s does: each spl name is a MASK of the lines that class
 *	of device uses, and raising a level is OR-ing that mask in.
 *
 *	A masked 8259 line is not lost -- it stays latched in the
 *	Interrupt Request Register and is delivered when the line is
 *	unmasked -- so no pending-interrupt bookkeeping is needed, which is
 *	why there is none here.
 *
 *	The masks are built as devices establish their lines, from the class
 *	the driver declares, rather than assumed: a machine with no network
 *	card must not put splnet's mask over a line some other device is
 *	using.
 */
int	cpl;			/* the classes blocked just now */
int	intr_enabled = 1;	/* lines that have a handler: bit 0 is the clock,
				 * which startrtclock() unmasks by hand */
int	ttymask;		/* lines used by tty-class devices */
int	biomask;		/* ... by block devices */
int	netmask;		/* ... by network devices */

#define	SPL_ALL		0xffff

extern	int	idt_set();	/* trap.c: install a gate */
extern	int	pic_enable();	/* trap.c: unmask one line */
extern	int	intrstubs[];	/* locore.s: the sixteen entry points */

/*
 * intr_classmask -- which spl level covers a device of this class.
 *
 *	The INTR_* class numbers are in autoconf.h, where every driver that
 *	establishes a line can see them.  Kept to three so a driver cannot
 *	invent a fourth class.  Upstream
 *	unions the net and tty masks, because a SLIP line is a tty carrying
 *	network traffic; the same union is made here, once the devices have
 *	declared themselves, in intr_configure().
 */
int
intr_classmask(class, irq)
	int class;
	int irq;
{

	switch (class) {
	case INTR_BIO:
		return (biomask |= 1 << irq);
	case INTR_NET:
		return (netmask |= 1 << irq);
	case INTR_TTY:
	default:
		return (ttymask |= 1 << irq);
	}
}

/*
 * intr_claim -- bring a line that does not go through intr_establish into
 *	the ladder.
 *
 *	The clock is the only one: its stub resumes user code and cannot be
 *	a generic handler, so intr_establish() refuses line 0 and
 *	startrtclock() unmasks it by hand.  spl_apply() opens only lines it
 *	believes exist, so without this the first spl call would mask the
 *	clock and stop time.
 */
int
intr_claim(irq)
	int irq;
{

	if (irq >= 0 && irq < NIRQ)
		intr_enabled |= 1 << irq;
	return (0);
}

/*
 * spl_apply -- program the 8259 masks from cpl.
 *
 *	A set bit in a mask register means MASKED.  A line is opened when it
 *	has a handler and its class is not blocked.  The cascade line, IRQ2,
 *	is opened only if some slave line is open, or the master would take
 *	IRQ2 for a slave that has nothing to deliver.
 */
static int
spl_apply()
{
	register int open, m1;

	/*
	 *	THE CLOCK LINE IS NEVER MASKED AT THE PIC.
	 *
	 *	splclock() and splhigh() clear IF, which defers the clock
	 *	interrupt in hardware just as effectively as masking it --
	 *	the 8259 holds it until IF is set again -- and unlike masking
	 *	it loses nothing.  A physically masked PIT does lose ticks:
	 *	the pending edge is gone by the time the line is opened, so
	 *	CPU accounting, interval timers and lbolt all fall behind.
	 *	Measured as every CPU-time check failing at once.
	 *
	 *	That is also why 386BSD's splclock is a SOFT mask: its
	 *	interrupt still arrives and is only deferred.  Here the
	 *	deferral is the CPU's own IF bit, which is simpler and exact.
	 */
	open = (intr_enabled & ~cpl) | 0x01;
	m1 = (~open) & 0xff;
	if (open & 0xff00)
		m1 &= ~0x04;		/* the cascade: slave lines are open */
	else
		m1 |= 0x04;
	outb(ICU1MASK, m1);
	outb(ICU2MASK, (~(open >> 8)) & 0xff);
	return (0);
}

/*
 * The spl functions.
 *
 *	Each returns a token that splx() can restore exactly: the blocked
 *	mask before the call, and whether interrupts were enabled.  The
 *	caller must not read the token -- that is the whole contract.
 *
 *	splhigh() additionally clears IF.  On the VAX that is what "block
 *	everything" means, and code here relies on it where it is protecting
 *	something the clock interrupt itself would corrupt.  The class
 *	levels do not: masking the line is enough, and leaving interrupts on
 *	lets unrelated devices keep working, which is the point of having a
 *	ladder at all.
 */
static int
spl_raise(mask)
	int mask;
{
	extern int cli(), sti(), getflags();
	register int s, old;

	s = getflags() & 0x200;		/* were interrupts on? */
	(void) cli();
	old = cpl;
	cpl |= mask;
	(void) spl_apply();
	if (s && mask != SPL_ALL)
		(void) sti();
	return ((old << 1) | (s ? 1 : 0));
}

int
splbio()
{

	return (spl_raise(biomask));
}

int
splnet()
{

	return (spl_raise(netmask));
}

int
splimp()
{

	return (spl_raise(netmask));
}

int
spltty()
{

	return (spl_raise(ttymask));
}

int
splclock()
{

	return (spl_raise(SPL_ALL));
}

int
splsoftclock()
{

	return (spl_raise(SPL_ALL));
}

int
splhigh()
{

	return (spl_raise(SPL_ALL));
}

int
spl0()
{
	extern int sti(), getflags();
	register int s, old;

	s = getflags() & 0x200;
	old = cpl;
	cpl = 0;
	(void) spl_apply();
	(void) sti();
	return ((old << 1) | (s ? 1 : 0));
}

/*
 * splx -- restore what an spl call reported.
 */
int
splx(v)
	int v;
{
	extern int cli(), sti();

	(void) cli();
	cpl = (v >> 1) & 0xffff;
	(void) spl_apply();
	if (v & 1)
		(void) sti();
	return (0);
}

/*
 * isr_spurious -- is the line in service really in service?
 *
 *	The 8259 raises IRQ7 (and the slave's IRQ15) when it has no interrupt
 *	in service at all.  Every REAL interrupt sets its bit in the
 *	In-Service register; a phantom does not.  Reading the ISR is the only
 *	way to tell, and the consequence is not cosmetic: sending an EOI for
 *	a phantom retires whatever interrupt is actually in service, and the
 *	interrupt that was owed is lost.
 *
 *	OCW3 command 0x0B selects the ISR for reading on whichever 8259 the
 *	command is written to.
 */
int
isr_spurious(irq)
	int irq;
{
	register int port, bit;

	if (irq == 15) {
		outb(ICU2, 0x0B);
		return ((inb(ICU2) & 0x80) == 0);
	}
	port = ICU1;
	bit = 0x80;			/* IRQ7 on the master */
	outb(port, 0x0B);
	return ((inb(port) & bit) == 0);
}

/*
 * irqdispatch -- run the handler for one line, then acknowledge it.
 *
 *	Called from locore.s's _intrcommon with the line number its stub
 *	pushed.  Everything here happens with IF clear.
 */
irqdispatch(irq)
	int irq;
{
	register struct intrhand *ih;

	if (irq < 0 || irq >= NIRQ)
		return;

	/*
	 *	A phantom is acknowledged by NOT being acknowledged: there is
	 *	nothing in service to end, and an EOI here would end somebody
	 *	else's interrupt.
	 */
	if ((irq == 7 || irq == 15) && isr_spurious(irq))
		return;

	ih = &intrhand[irq];
	if (ih->ih_func != 0) {
		ih->ih_count++;
		(*ih->ih_func)(irq);
	} else {
		/*
		 *	An established-then-removed line, or a shared one
		 *	that arrived after its driver left.  Count it: a
		 *	nonzero count here at boot is a fact worth having, and
		 *	it still gets its EOI so the controller does not wedge.
		 */
		ih->ih_nohand++;
	}

	/*
	 *	The EOI, slave first when the line lives on the slave.  IRQ2
	 *	is the cascade: a line 8..15 is acknowledged at ICU2 and then
	 *	at the master's IRQ2, or the master keeps IRQ2 in service and
	 *	stops delivering anything of lower priority.
	 */
	if (irq >= 8) {
		outb(ICU2, 0x20);
		outb(ICU1, 0x20);
	} else
		outb(ICU1, 0x20);
}

/*
 * intr_establish -- give a line a handler, a gate and an unmasked mask bit.
 *
 *	The order is load-bearing.  The gate is installed and the handler
 *	recorded BEFORE the line is unmasked, so the first interrupt to
 *	arrive already has somewhere to go; unmasking first would let a
 *	pending interrupt reach a line whose gate still points at
 *	trapdefault.
 *
 *	Lines 0 and 13 are refused.  The clock owns line 0 and its stub is
 *	not a generic one -- it resumes user code, which the generic stub
 *	cannot do correctly for the timer's semantics.  Line 13 is refused
 *	only while the legacy x87 path is compiled in, because that path's
 *	stub has to clear the coprocessor before anything else runs.
 *
 *	Returns 0, or a negative errno-ish value: EBUSY if the line already
 *	has a handler, EINVAL for a line that cannot be shared here or is out
 *	of range.
 */
int
intr_establish(irq, func, name, class)
	int irq;
	int (*func)();
	char *name;
	int class;
{

	if (irq <= 0 || irq >= NIRQ)
		return (EINVAL);
#ifdef	X87_IRQ13
	if (irq == 13)
		return (EINVAL);
#endif
	if (func == 0)
		return (EINVAL);
	if (intrhand[irq].ih_func != 0)
		return (EBUSY);

	intrhand[irq].ih_func = func;
	intrhand[irq].ih_name = name;
	intrhand[irq].ih_count = 0;
	intrhand[irq].ih_nohand = 0;

	idt_set(32 + irq, intrstubs[irq], GATE_INT);
	/*
	 *	The line joins its class's mask BEFORE it is opened, so an
	 *	spl that is already raised covers it too -- otherwise a device
	 *	that establishes while splbio() is held would be delivered
	 *	through that critical section.
	 */
	intr_enabled |= 1 << irq;
	(void) intr_classmask(class, irq);
	netmask |= ttymask;		/* a SLIP line is a tty: see above */
	ttymask |= netmask;
	(void) spl_apply();
	return (0);
}

/*
 * intr_disestablish -- stop delivering a line.
 *
 *	Mask first, then forget the handler, then put the catch-all gate
 *	back: a line that fires between masking and forgetting would run a
 *	handler its driver has already torn down.
 */
int
intr_disestablish(irq)
	int irq;
{
	register int port, bit;
	extern int trapdefault();

	if (irq <= 0 || irq >= NIRQ)
		return (EINVAL);
	if (intrhand[irq].ih_func == 0)
		return (EINVAL);

	if (irq < 8) {
		port = ICU1MASK;
		bit = irq;
	} else {
		port = ICU2MASK;
		bit = irq - 8;
	}
	outb(port, inb(port) | (1 << bit));

	intr_enabled &= ~(1 << irq);
	intrhand[irq].ih_func = 0;
	intrhand[irq].ih_name = 0;
	idt_set(32 + irq, (int)trapdefault, GATE_INT);
	return (0);
}

/*
 * intr_report -- one line per established handler, at boot.
 *
 *	The point is evidence.  A driver that says "interrupts are on" and a
 *	driver whose interrupt has actually FIRED are different claims, and
 *	the count is what distinguishes them.  Printing it at the end of boot
 *	means the gate can read it off the console rather than trusting that
 *	the code path was set up correctly.
 */
int
intr_report()
{
	register int i;
	register struct intrhand *ih;

	for (i = 0; i < NIRQ; i++) {
		ih = &intrhand[i];
		if (ih->ih_func == 0)
			continue;
		/*
		 *	Only lines that have actually FIRED are printed.  A line
		 *	that is established but silent says nothing at boot --
		 *	the driver has not been used yet -- and a column of
		 *	zeroes would train the reader to skip the one line that
		 *	matters.
		 */
		/*
		 *	NO WIDTH FLAGS: this kernel's printf has no %2d or
		 *	%-8s handling -- prf() skips an unknown format letter,
		 *	consumes an argument and prints the rest as text, so
		 *	"intr %2d %-8s %7d" came out as "intr d 8s d" with
		 *	the arguments misaligned.  Plain %d/%s is what it
		 *	understands.
		 */
		if (ih->ih_count != 0)
			printf("intr %d %s %d\n", i,
			    ih->ih_name != 0 ? ih->ih_name : "?",
			    ih->ih_count);
		if (ih->ih_nohand != 0)
			printf("intr %d fired %d times with no handler\n",
			    i, ih->ih_nohand);
	}
	return (0);
}

/*
 * intr_count -- how many times a line has run, for a test or a diagnostic.
 *	-1 for a line that is not established.
 */
int
intr_count(irq)
	int irq;
{

	if (irq < 0 || irq >= NIRQ || intrhand[irq].ih_func == 0)
		return (-1);
	return (intrhand[irq].ih_count);
}
