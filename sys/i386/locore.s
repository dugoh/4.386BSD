/*
 * locore.s -- i386 machine-dependent entry, trap entry, and the
 * instructions that have no C equivalent.
 *
 * The console hands control to `start' with:
 *
 *	CS=0x08 flat 32-bit code, DS/ES/SS=0x10 flat data
 *	A20 on, paging off, interrupts disabled, ring 0
 *	ESP=0x90000
 *
 * So the machine is already in the state a kernel entry wants, the same
 * way a VAX hands control to the kernel linked at KERNBASE.  There is no
 * real-mode trampoline to write here.
 *
 * C names carry a leading underscore because PCC prefixes every one.
 *
 * The trap stubs below are written out one by one rather than generated
 * with .macro: the assembler here is a port in progress, and a trap table
 * is not the place to find out that a macro form was not implemented.
 */

	.text
	.globl	start
start:
	/*
	 * The firmware hands us the address of its bootinfo block in EAX --
	 * the counterpart of the VAX boot program leaving the boot device in
	 * r10 and the flags in r11.  Save it before anything can clobber EAX,
	 * because the two words in it that the kernel needs are the ones
	 * 4.3BSD's locore saves: the boot device and the reboot flags.
	 *
	 *	4.3BSD vax/locore.s:	movl r10,_bootdev
	 *				movl r11,_boothowto
	 *
	 * The offset of dev_no in struct bootinfo is 20 and of bflg is 32;
	 * see vax386/fw/fw.h.  The magic is checked first, because EAX is
	 * not a contract this kernel can enforce -- an image started by
	 * something else would leave rubbish there, and setroot() must not
	 * decode rubbish into a root device.
	 */
	movl	%eax,%edx
	movl	$0x90000,%esp		/* our own stack, below the image */
	/*
	 * Switch to the kernel's own descriptor table.  The first two
	 * selectors are identical to the console's, so CS, DS and SS stay
	 * valid across the load and nothing has to be reloaded.
	 */
	lgdt	_gdtdesc
	testl	%edx,%edx
	jz	2f
	cmpl	$0x544F4F42,0(%edx)	/* 'BOOT', struct bootinfo's magic */
	jne	2f
	movl	20(%edx),%eax		/* bi->dev_no */
	movl	%eax,_bootdev
	movl	32(%edx),%eax		/* bi->bflg */
	movl	%eax,_boothowto
2:
	/*
	 * firstaddr: the first free physical page above the image, in
	 * pages.  ld defines _end as the first address past the bss, the
	 * same symbol 4.3BSD's locore uses for this, so the arithmetic is
	 * the same as on the VAX.
	 */
	movl	$_end,%eax
	addl	$4095,%eax
	shrl	$12,%eax		/* / NBPG, rounding up */
	pushl	%eax
	call	_main
1:	hlt
	jmp	1b

/*
 * Trap entry.
 *
 * The CPU pushes an error code for some vectors and not others.  Each stub
 * leaves the same four words on the stack -- vector, error code, and the
 * hardware frame -- so one common path can handle both.  A stub for a
 * vector that does supply a code must not push its own, or the common path
 * reads the frame one word out of step, which looks exactly like a fault in
 * the wrong place.
 */
	.globl	trap0
trap0:
	pushl	$0
	pushl	$0
	jmp	_trapcommon
	.globl	trap1
trap1:
	pushl	$0
	pushl	$1
	jmp	_trapcommon
	.globl	trap2
trap2:
	pushl	$0
	pushl	$2
	jmp	_trapcommon
	.globl	trap3
trap3:
	pushl	$0
	pushl	$3
	jmp	_trapcommon
	.globl	trap4
trap4:
	pushl	$0
	pushl	$4
	jmp	_trapcommon
	.globl	trap5
trap5:
	pushl	$0
	pushl	$5
	jmp	_trapcommon
	.globl	trap6
trap6:
	pushl	$0
	pushl	$6
	jmp	_trapcommon
	.globl	trap7
trap7:
	pushl	$0
	pushl	$7
	jmp	_trapcommon
	.globl	trap8
trap8:
	pushl	$8
	jmp	_trapcommon
	.globl	trap9
trap9:
	pushl	$0
	pushl	$9
	jmp	_trapcommon
	.globl	trap10
trap10:
	pushl	$10
	jmp	_trapcommon
	.globl	trap11
trap11:
	pushl	$11
	jmp	_trapcommon
	.globl	trap12
trap12:
	pushl	$12
	jmp	_trapcommon
	.globl	trap13
trap13:
	pushl	$13
	jmp	_trapcommon
	.globl	trap14
trap14:
	pushl	$14
	jmp	_trapcommon
	.globl	trap15
trap15:
	pushl	$0
	pushl	$15
	jmp	_trapcommon
	.globl	trap16
trap16:
	pushl	$0
	pushl	$16
	jmp	_trapcommon
	.globl	trap17
trap17:
	pushl	$17
	jmp	_trapcommon
	.globl	trap18
trap18:
	pushl	$0
	pushl	$18
	jmp	_trapcommon
	.globl	trap19
trap19:
	pushl	$0
	pushl	$19
	jmp	_trapcommon
	.globl	trap20
trap20:
	pushl	$0
	pushl	$20
	jmp	_trapcommon
	.globl	trap21
trap21:
	pushl	$21
	jmp	_trapcommon
	.globl	trap22
trap22:
	pushl	$0
	pushl	$22
	jmp	_trapcommon
	.globl	trap23
trap23:
	pushl	$0
	pushl	$23
	jmp	_trapcommon
	.globl	trap24
trap24:
	pushl	$0
	pushl	$24
	jmp	_trapcommon
	.globl	trap25
trap25:
	pushl	$0
	pushl	$25
	jmp	_trapcommon
	.globl	trap26
trap26:
	pushl	$0
	pushl	$26
	jmp	_trapcommon
	.globl	trap27
trap27:
	pushl	$0
	pushl	$27
	jmp	_trapcommon
	.globl	trap28
trap28:
	pushl	$0
	pushl	$28
	jmp	_trapcommon
	.globl	trap29
trap29:
	pushl	$29
	jmp	_trapcommon
	.globl	trap30
trap30:
	pushl	$30
	jmp	_trapcommon
	.globl	trap31
trap31:
	pushl	$0
	pushl	$31
	jmp	_trapcommon

/*
 * One stub for every vector the table does not otherwise name.  It reports
 * the vector it was reached through by pushing the one the table stored,
 * so a stray interrupt says something instead of faulting twice.
 */
	.globl	_trapdefault
_trapdefault:
	/*
	 * An interrupt with no handler.  The 8259 raises IRQ7 spuriously when
	 * nothing is in service, and that reaches here as vector 255 like any
	 * other stray.  Ask the PIC before deciding:
	 *
	 *	pusha		preserve the interrupted registers, which
	 *			trapcommon has not saved yet
	 *	call spuriousirq
	 *	popa
	 *	if spurious: iret without an EOI -- there is nothing in
	 *		     service to end
	 *
	 * The iret must see the untouched CPU frame.  An interrupt gate
	 * leaves exactly EIP, CS and EFLAGS on the stack: this stub has not
	 * pushed the error code and vector yet, which happens at label 1
	 * below for the non-spurious path.  An earlier version added 8 to
	 * %esp "to drop the error code and vector" first, so the iret took
	 * EFLAGS as EIP and whatever followed as CS and raised a general
	 * protection fault *inside the handler for a stray interrupt* -- a
	 * second fault on the way out of the first, which is worse than the
	 * panic it was meant to avoid.
	 *
	 * Without the check at all, the boot failed one run in twenty and
	 * passed on retry.
	 */
	pusha
	call	_spuriousirq
	testl	%eax,%eax
	popa
	jz	1f
	iret				/* the frame is intact: just return */
1:
	pushl	$0
	pushl	$255
	jmp	_trapcommon

/*
 * spurious_probe -- enter trapdefault with a synthetic interrupt frame.
 *
 * The spurious-IRQ path is the one part of this file that a normal boot
 * only reaches by luck: the 8259 raises IRQ7 spuriously about once in ten
 * runs, and until it does, the code that handles it is untested.  It had a
 * bug for exactly that reason -- an "addl $8,%esp" that made the iret take
 * EFLAGS as EIP -- and it surfaced as a general protection fault *inside*
 * the handler for a stray interrupt, which is a second fault on the way out
 * of the first.
 *
 * So build the frame the CPU would have pushed -- EIP, CS, EFLAGS -- and
 * jump in.  CS is the kernel's own code selector, 0x08 (see the GDT below),
 * so no segment-register instruction is needed.  With nothing in service,
 * spuriousirq() answers "phantom" and the iret returns to 1f.  If it ever
 * answers otherwise, trapdefault goes on to panic, which is the right
 * result: it means something was in service during a boot check.
 */
	.globl	_spurious_probe
_spurious_probe:
	pushfl
	pushl	$0x08			/* kernel code selector */
	pushl	$LLBSPR			/* return address */
	jmp	_trapdefault
LLBSPR:
	/*
	 * Return zero explicitly.
	 *
	 * This returned whatever %eax happened to hold, and the boot check
	 * that calls it asserts "spurious_probe() == 0" -- so the check was
	 * measuring the caller's leftover register, not the probe.  It passed
	 * for a long time because %eax was reliably zero at that call site,
	 * and failed the moment the code generator allocated differently.
	 *
	 * trapdefault's pusha/popa is why %eax survives the handler at all:
	 * popa restores the register block the CPU had on entry.  That is
	 * correct for a trap stub and useless as a return value, so the value
	 * is set here, where the probe's own contract is.
	 */
	xorl	%eax,%eax
	ret

/*
 * Common trap path.
 *
 * After pusha the stack is
 *
 *	+0 edi +4 esi +8 ebp +12 esp +16 ebx +20 edx +24 ecx +28 eax
 *	+32 vector  +36 error  +40 eip  +44 cs  +48 eflags
 *	+52 esp and +56 ss, present only when the trap crossed a ring
 *
 * trap(sp, type, code, pc, psl) is 4.3BSD's signature for vax/trap.c, and
 * the arguments are the same things in the same order.
 */
	.globl	_trapcommon
_trapcommon:
	pusha
	movl	32(%esp),%eax		/* type: the vector */
	movl	36(%esp),%ebx		/* code: the CPU's error code */
	movl	40(%esp),%ecx		/* pc */
	movl	48(%esp),%edx		/* psl: eflags */
	/*
	 * And cs, because it is the only record of which ring faulted.  trap()
	 * needs that to tell a process's own bad address from a kernel bug:
	 * the first is a signal, the second is a panic.  The RPL in cs is 3
	 * for user mode, and this is the same word the preemption test below
	 * reads at +44.
	 */
	movl	44(%esp),%esi		/* cs */
	pushl	%esi
	pushl	%edx
	pushl	%ecx
	pushl	%ebx
	pushl	%eax
	pushl	%esp			/* sp */
	call	_trap
	addl	$24,%esp

	/*
	 * A fault that came from *user* mode is a chance to preempt, and
	 * 4.3BSD takes it: trap() ends with the same block userret() holds,
	 * so a process that faults in a loop or runs long is switched out by
	 * the clock.  Without this, only a syscall can yield -- and a user
	 * process that never makes one runs forever, which is exactly how
	 * the shell stopped after its first fork.
	 *
	 * The saved CS is at +44 after pusha, and its RPL says which mode we
	 * came from: 3 is user.  userret() is called before popa because it
	 * may switch away, and the pusha frame has to still be on this
	 * process's kernel stack when it comes back.
	 */
	movl	44(%esp),%eax
	andl	$3,%eax
	cmpl	$3,%eax
	jne	1f
	pushl	48(%esp)		/* eflags, arg 3 */
	pushl	24(%esp)		/* edx, arg 2: the second result */
	pushl	36(%esp)		/* eax, arg 1 */
	call	_saveuresult
	addl	$12,%esp
	call	_userret
	leal	40(%esp),%eax		/* eip, in this path's frame */
	pushl	%eax
	call	_ptracefr
	addl	$4,%esp
	movl	%esp,%eax		/* the pusha frame base */
	pushl	$40			/* eip offset: vector+error sit above pusha */
	pushl	%eax
	call	_sigdispatch
	addl	$8,%esp
1:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	popa
	addl	$8,%esp			/* drop vector and error code */
	iret

/*
 * THE DEVICE INTERRUPTS.
 *
 * Sixteen stubs, one per 8259 line, and one common path.  Each stub pushes
 * its line number and joins _intrcommon, which saves the registers, asks the
 * C dispatcher to run that line's handler, and sends the EOI.
 *
 * WHY A TABLE OF STUBS RATHER THAN ONE.  A hardware interrupt carries no
 * line number of its own -- an interrupt gate pushes only eip, cs and
 * eflags, and unlike the VAX there is no SCB word to say which line it was.
 * The dispatch key has to come from the entry point, so each line needs its
 * own.
 *
 * irq0 AND irq13 ARE NOT HERE.  The clock has its own stub because it does
 * work no generic stub can: it resumes user code through userret(), which
 * is where roundrobin()'s runrun is honoured.  The legacy x87 path has its
 * own because it must clear the coprocessor's error state before anything
 * else can run, or the line stays asserted and it re-enters for ever.  Both
 * keep their bespoke stubs; everything else is generic.
 *
 * THIS IS THE POSITION OF EVERY WORD BELOW, and it is not obvious because
 * the stubs push a vector where the timer stub pushes nothing:
 *
 *	+0 .. +28	pusha: edi esi ebp esp ebx edx ecx eax
 *	+32		the line number, pushed by the stub
 *	+36		eip        } the CPU's frame, pushed by the
 *	+40		cs         } interrupt gate: no error code,
 *	+44		eflags     } because an interrupt supplies none
 *	+48		user esp
 *	+52		user ss
 *
 * so cs is at +40 here and at +36 in the timer stub.  Getting that wrong
 * sends every device interrupt down the ring-3 path or none of them, which
 * is why it is written down.
 */
	.globl	_intrstub0
_intrstub0:
	pushl	$0
	jmp	_intrcommon
	.globl	_intrstub1
_intrstub1:
	pushl	$1
	jmp	_intrcommon
	.globl	_intrstub2
_intrstub2:
	pushl	$2
	jmp	_intrcommon
	.globl	_intrstub3
_intrstub3:
	pushl	$3
	jmp	_intrcommon
	.globl	_intrstub4
_intrstub4:
	pushl	$4
	jmp	_intrcommon
	.globl	_intrstub5
_intrstub5:
	pushl	$5
	jmp	_intrcommon
	.globl	_intrstub6
_intrstub6:
	pushl	$6
	jmp	_intrcommon
	.globl	_intrstub7
_intrstub7:
	pushl	$7
	jmp	_intrcommon
	.globl	_intrstub8
_intrstub8:
	pushl	$8
	jmp	_intrcommon
	.globl	_intrstub9
_intrstub9:
	pushl	$9
	jmp	_intrcommon
	.globl	_intrstub10
_intrstub10:
	pushl	$10
	jmp	_intrcommon
	.globl	_intrstub11
_intrstub11:
	pushl	$11
	jmp	_intrcommon
	.globl	_intrstub12
_intrstub12:
	pushl	$12
	jmp	_intrcommon
	.globl	_intrstub13
_intrstub13:
	pushl	$13
	jmp	_intrcommon
	.globl	_intrstub14
_intrstub14:
	pushl	$14
	jmp	_intrcommon
	.globl	_intrstub15
_intrstub15:
	pushl	$15
	jmp	_intrcommon
_intrcommon:
	pusha
	/*
	 *	The line number is the argument.  irqdispatch() owns the
	 *	handler table and decides whether to send an EOI, because a
	 *	phantom IRQ7/15 must NOT be acknowledged -- there is nothing
	 *	in service to end, and saying otherwise retires an unrelated
	 *	interrupt on the same controller.
	 */
	pushl	32(%esp)
	call	_irqdispatch
	addl	$4,%esp
	/*
	 *	If the interrupt landed in RING 3, this is a return to user
	 *	mode and everything that implies has to happen: userret() opens
	 *	the preemption window, sigdispatch() turns a pending signal
	 *	into a handler entry by rewriting the iret frame, and
	 *	ptracefr() resumes a traced process where its debugger said.
	 *
	 *	This is the same three calls irq0 makes, for the same reasons,
	 *	and it is not optional: a console interrupt that reads ^C
	 *	sets a signal, and without sigdispatch() the handler would
	 *	never be entered -- the process would carry the signal until
	 *	its next system call, which is exactly the bug sigspin found
	 *	on the timer path.
	 */
	movl	40(%esp),%eax		/* cs of the interrupted frame */
	andl	$3,%eax
	cmpl	$3,%eax
	jne	1f
	call	_userret
	leal	36(%esp),%eax		/* the interrupted eip */
	pushl	%eax
	call	_ptracefr
	addl	$4,%esp
	movl	%esp,%eax		/* the pusha frame base */
	pushl	$40			/* where eip is in THIS frame */
	pushl	%eax
	call	_sigdispatch
	addl	$8,%esp
1:
	/*
	 *	DELIVER THE SOFTWARE INTERRUPT on the way out.  This is where
	 *	the VAX's `rei' delivers one: after the hardware handler has
	 *	finished and before the machine resumes what it interrupted.
	 *	A driver's handler queues a packet and sets netisr; this is the
	 *	moment it is processed.  The ring-3 path above reaches the same
	 *	call through userret().
	 */
	call	_softintr
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	popa
	addl	$4,%esp			/* drop the line number */
	iret

/*
 * intrstub -- the sixteen entry points as a table, which is what
 * intr_establish() installs in the IDT.
 */
	.globl	_intrstubs
_intrstubs:
	.long	_intrstub0
	.long	_intrstub1
	.long	_intrstub2
	.long	_intrstub3
	.long	_intrstub4
	.long	_intrstub5
	.long	_intrstub6
	.long	_intrstub7
	.long	_intrstub8
	.long	_intrstub9
	.long	_intrstub10
	.long	_intrstub11
	.long	_intrstub12
	.long	_intrstub13
	.long	_intrstub14
	.long	_intrstub15

/*
 * Timer interrupt.  Vector 32 after the 8259 is remapped to 0x20.
 * An interrupt gate has already cleared IF, so this cannot be re-entered.
 */
	.globl	_irq0
_irq0:
	pusha
	/*
	 *	Was the interrupted frame in RING 3?  That is the only thing
	 *	hardclock() needs to charge the tick to the right side of the
	 *	process's time, and it is only knowable HERE: the CPU's frame
	 *	is above the pusha block -- an interrupt gate pushes no error
	 *	code, so eip is at +32, cs +36, eflags +40 -- and CS's low two
	 *	bits are the privilege level it was executing at.
	 *
	 *	It must be read at the interrupt, not later: by the time
	 *	hardclock() runs, the kernel is executing with its own CS and
	 *	the user value is gone.  Measured the hard way -- a first
	 *	attempt to test the current CS inside hardclock() charged
	 *	every tick to system time.
	 */
	movl	36(%esp),%eax
	andl	$3,%eax
	pushl	%eax
	call	_clkintr
	addl	$4,%esp
	movb	$0x20,%al
	outb	%al,$0x20		/* EOI to the master PIC */

	/*
	 * This is the clock, and it is the only thing that can preempt user
	 * code: roundrobin() has just set runrun, and the return to user mode
	 * is where 4.3BSD honours it.  EOI first -- the interrupt is
	 * acknowledged before the switch, so a switch that lasts longer than
	 * a tick does not leave the PIC waiting.
	 *
	 * The CPU's frame sits directly above the pusha block here, because
	 * an interrupt gate pushes no error code: eip +32, cs +36,
	 * eflags +40.
	 */
	movl	36(%esp),%eax
	andl	$3,%eax
	cmpl	$3,%eax
	jne	1f
	/*
	 * A tick that interrupted USER code records the pc it interrupted,
	 * for profil(2).  Only that case: a tick that landed in the kernel
	 * was not executing the program.  profmark() ignores it unless the
	 * process asked to be profiled, so this costs two instructions on a
	 * path that already does far more.
	 */
	movl	32(%esp),%eax		/* the interrupted eip */
	pushl	%eax
	call	_profmark
	addl	$4,%esp
	call	_userret
	/*
	 * A traced process can be resumed out of THIS path too, because the
	 * timer interrupt returns through userret() and that is where it
	 * stopped.  Its frame has no vector and no error code, so eip is at
	 * +32 here and not +40 -- which is why this takes the address of
	 * eip rather than an offset from a fixed place.
	 */
	leal	32(%esp),%eax
	pushl	%eax
	call	_ptracefr
	addl	$4,%esp
	/*
	 * And the signal frame, which this path used to skip.
	 *
	 *	userret() above calls sendsig(), and sendsig() CONSUMES the
	 *	signal: it clears it, records where the handler is, and
	 *	expects the assembly to rewrite the iret frame.  The syscall
	 *	and trap paths do that by calling _sigdispatch; the timer
	 *	path did not, so a process that was computing -- and made no
	 *	system call -- had its signal eaten and its handler never
	 *	entered.  Every signal test received its signal from a
	 *	blocked syscall, so none of them could see it.
	 *
	 *	Measured by sigspin: 3 seconds of pure computation with
	 *	alarm(1) armed, and the handler had not run.
	 *
	 *	The eip offset is 32 here, not 40: the timer interrupt pushes
	 *	no vector and no error code above pusha.
	 */
	movl	%esp,%eax		/* the pusha frame base */
	pushl	$32			/* eip offset in this path's frame */
	pushl	%eax
	call	_sigdispatch
	addl	$8,%esp
1:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	popa
	iret

/*
 *	IRQ13 -- the LEGACY x87 exception path, vector 45 (0x2d).
 *
 *	On a 386 with a 387 there is no CR0.NE and no #MF.  An unmasked x87
 *	error asserts the coprocessor's FERR# pin, which the machine routes
 *	to IRQ13 through the slave 8259, and it arrives here as an ordinary
 *	hardware interrupt.  Everything the modern path gets from the CPU it
 *	has to be reconstructed from:
 *
 *	  - the interrupt is ASYNCHRONOUS, so the saved eip is after the
 *	    faulting instruction, not at it.  Nothing here can restart it;
 *	    the process is signalled instead, which is the honest answer and
 *	    the one 386 Unix gave.
 *
 *	  - the 387 does not clear its own error state, so the handler must.
 *	    Without the fnclex the line stays asserted and this fires again
 *	    immediately, for ever -- a livelock, not a missed signal.
 *
 *	EOI order matters and is slave-first: IRQ13 is on the slave, so the
 *	slave must be acknowledged before the master's cascade line is.
 */
	.globl	_irq13
_irq13:
	pusha
	call	_fpu_irq13		/* fnclex + psignal in C */
	movb	$0x20,%al
	outb	%al,$0xa0		/* EOI to the SLAVE first */
	movb	$0x20,%al
	outb	%al,$0x20		/* then the master's cascade */
	/*
	 *	If the error was raised by USER code the signal has to be
	 *	delivered on the way out, and only this path knows where the
	 *	user frame is.  cs is at +36 above the pusha block, as in
	 *	irq0; CPL 3 means the interrupted frame was the program's.
	 */
	movl	36(%esp),%eax
	andl	$3,%eax
	cmpl	$3,%eax
	jne	1f
	movl	%esp,%eax
	pushl	$32
	pushl	%eax
	call	_sigdispatch
	addl	$8,%esp
1:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	popa
	iret

/*
 * The trap vector table, so C does not have to build an array of function
 * pointers: this compiler warns about casting a function to an integer, and
 * the addresses are just data.  trap.c reads trapvec[i] and installs it.
 */
	.align	2
	.globl	_trapvec
_trapvec:
	.long	trap0,  trap1,  trap2,  trap3
	.long	trap4,  trap5,  trap6,  trap7
	.long	trap8,  trap9,  trap10, trap11
	.long	trap12, trap13, trap14, trap15
	.long	trap16, trap17, trap18, trap19
	.long	trap20, trap21, trap22, trap23
	.long	trap24, trap25, trap26, trap27
	.long	trap28, trap29, trap30, trap31

/*
 * lidt(ptr) -- load the interrupt descriptor table.
 */
	.globl	_lidt
_lidt:
	movl	4(%esp),%eax
	lidt	(%eax)
	ret

/*
 * getebp -- the frame pointer the caller is running with.
 *
 *	One instruction, and it exists so a C routine can walk the frame
 *	chain without depending on where this compiler happens to put a
 *	local variable.  panic() uses it; nothing else does.
 */
	.globl	_getebp
_getebp:
	movl	%ebp,%eax
	ret

/*
 * sidt(ptr) -- read the interrupt descriptor table register back.
 */
	.globl	_sidt
_sidt:
	movl	4(%esp),%eax
	sidt	(%eax)
	ret

/*
 * System call entry: int $0x80.
 *
 * Arguments stay on the user stack.  Results go back into the saved
 * register frame that iret restores -- the VAX's locr0[] trick.
 *
 * pusha frame: +0 edi +4 esi +8 ebp +12 esp +16 ebx +20 edx +24 ecx
 *              +28 eax +32 vector +36 error +40 eip +44 cs
 *              +48 eflags +52 user esp +56 user ss
 */
	.globl	_syscall_entry
	.globl	_syscall_dispatch
	.globl	_sys_ret0
	.globl	_sys_ret1
_syscall_entry:
	pushl	$0
	pushl	$0x80
	pusha

	/*
	 * Save the user's trap frame into the process's pcb before anything
	 * else.  That is where 4.3BSD keeps it, and it is what fork() needs:
	 * the child is the parent's user state with a zero in the result
	 * register, so the frame has to outlive this call rather than living
	 * only on this kernel stack.
	 *
	 * The frame, after pusha, is
	 *	+32 vector  +36 error  +40 eip  +44 cs
	 *	+48 eflags  +52 user esp  +56 user ss
	 *
	 * cs and ss are not stored: in user mode they are fixed by the GDT
	 * (0x18 and 0x20) and a process that got here was in user mode.
	 */
	/*
	 * The frame base, and nothing else.
	 *
	 * This used to push seven arguments one at a time, each offset
	 * recomputed as the pushes moved the stack -- a comment here
	 * enumerated all seven because it had already been got wrong by one
	 * word once.  %esp after pusha IS the frame base, so the pointer is
	 * the whole argument and the offsets now exist in exactly one place:
	 * the table in saveuframe(), which trap.c feeds with the same layout.
	 *
	 * E+0 edi  E+4 esi  E+8 ebp  E+12 saved esp
	 * E+16 ebx  E+20 edx  E+24 ecx  E+28 eax
	 * E+32 vector  E+36 error  E+40 eip  E+44 cs
	 * E+48 eflags  E+52 user esp  E+56 ss
	 */
	movl	%esp,%eax		/* E: the pusha frame base */
	pushl	%eax
	call	_saveuframe
	addl	$4,%esp

	movl	28(%esp),%eax		/* call number */
	movl	52(%esp),%edx		/* user ESP */
	addl	$4,%edx			/* skip the return address */
	pushl	%edx
	pushl	%eax
	call	_syscall_dispatch
	addl	$8,%esp

	testl	%eax,%eax
	jz	1f
	movl	%eax,28(%esp)		/* errno into saved eax */
	orl	$1,48(%esp)		/* carry set */
	jmp	2f
1:
	movl	_sys_ret0,%edx
	movl	%edx,28(%esp)
	movl	_sys_ret1,%edx
	movl	%edx,20(%esp)
	andl	$0xfffffffe,48(%esp)
2:
	/*
	 * The last chance to give up the processor before user mode, which is
	 * where 4.3BSD's trap.c does the same thing.  If it switches away, it
	 * comes back here with this frame untouched -- the frame is on this
	 * process's own kernel stack -- and the iret below returns to exactly
	 * the user state the syscall was told to produce.
	 */
	/*
	 * exec has replaced the image: return to the *new* program, not to
	 * the instruction after the old one's int $0x80.  There is nowhere
	 * else this can be done -- the iret's operands are this frame, and
	 * only this code can reach them.  The offsets are the ones the carry
	 * handling above already uses: eip at +40, eflags at +48, user esp at
	 * +52, counting from %esp after pusha.
	 */
	cmpl	$0, _exec_pending
	je	3f
	movl	_exec_eip,%eax
	movl	%eax,40(%esp)		/* eip */
	movl	_exec_usp,%eax
	movl	%eax,52(%esp)		/* user esp */
	movl	_exec_eflags,%eax
	movl	%eax,48(%esp)		/* eflags */
	movl	$0,_exec_pending
3:
	/*
	 * A system call that must run again.  The C side has already
	 * rewound u_pcb.pcb_eip, which is what a signal frame saves; this
	 * is the same rewind for the case where no signal is delivered, so
	 * that the iret returns to the int $0x80 instruction and executes
	 * it again.  4.3BSD does this in trap.c (`pc = opc') before it
	 * delivers anything; here the frame is only reachable from here.
	 *
	 * In practice a RESTARTSYS always has a signal behind it, so the
	 * signal path is the one that matters -- but a syscall that returns
	 * through this path with no signal must not silently resume after
	 * the instruction it was supposed to re-run.
	 */
	cmpl	$0, _restart_pending
	je	4f
	subl	$2,40(%esp)		/* back to CD 80 (int $0x80) */
	/*
	 * And the number, because the instruction re-reads it from eax.
	 * Without this the re-executed call asks for syscall 0 -- the
	 * result of the abandoned call is not a syscall number -- and the
	 * dispatcher answers EINVAL.  Measured: the restarted wait() came
	 * back with errno 22 instead of blocking.
	 */
	movl	_restart_sysno,%eax
	movl	%eax,28(%esp)
	movl	$0,_restart_pending
4:
	/*
	 * The registers the process will actually see, recorded for
	 * sendsig(): a signal delivered on the way out builds the handler's
	 * sigcontext from the pcb, and a system call reports through eax
	 * and the carry flag.  The pcb was snapshotted at entry, so without
	 * this the handler's frame carries the pre-call eax and a pre-call
	 * carry -- and a call that failed and was interrupted reports
	 * success to whoever made it.
	 */
	pushl	48(%esp)		/* eflags, arg 3 */
	pushl	24(%esp)		/* edx, arg 2: the second result */
	pushl	36(%esp)		/* eax, arg 1 */
	call	_saveuresult
	addl	$12,%esp
	call	_userret

	/*
	 * Signals, after userret() and not before: sendsig() is called from
	 * there, and only then is it known whether a handler is to be
	 * entered or a sigreturn has just finished.  _sigdispatch owns both
	 * cases, and the trap path calls it too -- a process whose own fault
	 * it must be able to catch has to reach its handler from a trap and
	 * not only from a syscall.
	 */
	/*
	 * A traced process resuming from a stop: the debugger may have set
	 * the pc, the stack pointer or the flags, and procxmt() recorded
	 * them.  Before _sigdispatch, so that a signal the debugger asked
	 * to deliver still wins and gets its handler frame.
	 */
	leal	40(%esp),%eax		/* eip, in this path's frame */
	pushl	%eax
	call	_ptracefr
	addl	$4,%esp
	movl	%esp,%eax		/* the pusha frame base */
	pushl	$40			/* eip offset: vector+error sit above pusha */
	pushl	%eax
	call	_sigdispatch
	addl	$8,%esp
5:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	popa
	addl	$8,%esp
	iret

/*
 * _sigdispatch -- enter a handler, or finish a sigreturn, in the frame that
 * is about to be ireted.
 *
 * Called after userret() from both ways into user mode, with the pusha frame
 * at 4(%esp): the syscall return, and the trap return.  Both have to do it,
 * and the reason is not symmetry.  A fault is a signal like any other from
 * the process's point of view -- it must be able to catch its own SIGSEGV --
 * but sendsig() can only say *where* the handler is; changing the iret frame
 * is the assembly's job, and the trap path was not doing it.  The handler
 * was therefore never entered and the faulting instruction was resumed, so a
 * process that caught SIGSEGV span at the fault for as long as the machine
 * was left on.
 *
 * Entering a handler changes eip and the user esp to what sendsig() built.
 * A sigreturn puts back every register, because the handler's own pushes and
 * pops must not leak into the interrupted code.
 *
 * Nothing here needs to preserve registers: popa reloads all eight from the
 * frame, which is the point of the frame.
 */
/*
 * _ptracefr -- resume a traced process where the debugger said to.
 *
 * 4(%esp) is the address of the CPU's iret frame, taken at eip.  From eip
 * the hardware's frame is fixed: eip, cs, eflags, user esp, user ss.  So
 * this writes eip at +0, eflags at +8 and the user stack pointer at +12,
 * and the caller only has to say where eip is -- which differs between the
 * return paths (the syscall and trap paths have pushed a vector and an
 * error code above pusha; the timer interrupt path has not).
 *
 * procxmt() sets _ptrace_pending in the tracee's own context; the tracee
 * then returns through here.  The pcb already holds the same values, so
 * this is not a second copy of the truth -- it is the one place the iret
 * frame can be reached from C's side of the wall, and it is the same
 * arrangement exec uses for the same reason.
 */
	.globl	_ptracefr
_ptracefr:
	cmpl	$0,_ptrace_pending
	je	1f
	movl	4(%esp),%edx		/* the iret frame, from eip */
	movl	_ptrace_eip,%eax
	movl	%eax,0(%edx)		/* eip */
	movl	_ptrace_eflags,%eax
	movl	%eax,8(%edx)		/* eflags */
	movl	_ptrace_usp,%eax
	movl	%eax,12(%edx)		/* user esp */
	movl	$0,_ptrace_pending
1:
	ret

	.globl	_sigdispatch
_sigdispatch:
	/*
	 *	_sigdispatch(frame, eipoff)
	 *
	 *	`frame' is the pusha block -- edi at +0 ... eax at +28 -- and
	 *	`eipoff' is where the CPU's iret frame begins inside it.  That
	 *	offset is NOT the same on every return path, which is why it is
	 *	a parameter: the syscall and trap paths have pushed a vector and
	 *	an error code, so eip is at +40; the timer interrupt pushes
	 *	neither, so eip is at +32.  Computing it here as a constant is
	 *	what made the timer path skip this call entirely, and a process
	 *	computing rather than blocked lost its signal.
	 *
	 *	eflags is 8 bytes past eip and the user stack pointer 12, on
	 *	every path, because the hardware's frame is fixed from eip on.
	 */
	movl	4(%esp),%edx		/* the pusha frame base */
	movl	8(%esp),%ecx		/* offset of eip within it */
	addl	%edx,%ecx		/* %ecx -> eip */
	cmpl	$0,_sig_received
	je	8f
	cmpl	$0,_sig_returning
	jne	8f
	movl	_sig_eip,%eax
	movl	%eax,0(%ecx)
	movl	_sig_esp,%eax
	movl	%eax,12(%ecx)
	/*
	 *	THE FRAME HAS BEEN APPLIED, SO IT MUST NOT BE APPLIED AGAIN.
	 *
	 *	`_sig_received' used to stay set until the process executed
	 *	sigreturn.  So as soon as the handler made a system call --
	 *	and 4.3BSD's update(8) installs sync(), itself a blocking
	 *	syscall, as its SIGALRM handler -- the next return to user
	 *	mode re-entered this block and jumped the process back to
	 *	the handler's entry, discarding whatever the handler was
	 *	doing.  Worse, this code runs on *every* return to user mode
	 *	and the state is global, so a different process returning
	 *	while a handler was in flight had its eip and esp replaced
	 *	with that handler's: measured, an idle shell corrupted about
	 *	thirty seconds after boot, every time.
	 *
	 *	`sigreturn' still has to know a handler is running, so it
	 *	asks a separate flag that this block does not touch.
	 */
	movl	$0,_sig_received
	ret
8:
	cmpl	$0,_sig_returning
	je	9f
	movl	$0,_sig_returning
	movl	$0,_sig_received
	movl	_sigret_frame+0,%eax
	movl	%eax,0(%edx)		/* edi */
	movl	_sigret_frame+4,%eax
	movl	%eax,4(%edx)		/* esi */
	movl	_sigret_frame+8,%eax
	movl	%eax,8(%edx)		/* ebp */
	movl	_sigret_frame+12,%eax
	movl	%eax,16(%edx)		/* ebx */
	movl	_sigret_frame+16,%eax
	movl	%eax,20(%edx)		/* edx */
	movl	_sigret_frame+20,%eax
	movl	%eax,24(%edx)		/* ecx */
	movl	_sigret_frame+24,%eax
	movl	%eax,28(%edx)		/* eax */
	movl	_sig_eip,%eax
	movl	%eax,0(%ecx)
	movl	_sig_eflags,%eax
	movl	%eax,8(%ecx)
	movl	_sig_esp,%eax
	movl	%eax,12(%ecx)
9:
	ret

/*
 * str_read(p) -- read the task register.
 */
	.globl	_str_read
_str_read:
	movl	4(%esp),%edx
	str	%ax
	movw	%ax,(%edx)
	ret

/*
 * ltr(sel) -- load the task register.
 */
	.globl	_ltr
_ltr:
	movl	4(%esp),%eax
	ltr	%ax
	ret

/*
 * The spl functions are in intr.c now, in C.
 *
 *	They used to live here, and all but splhigh() were `jmp _splhigh':
 *	the machine had one interrupt-enable bit and the kernel modelled two
 *	levels, so there was nothing to tell them apart.  There is now a real
 *	ladder -- each level is the set of 8259 lines its class of device
 *	uses, and raising it masks exactly those -- and a ladder needs the
 *	per-device masks, which are built as devices establish their lines.
 *	That is data, not instructions, so the functions moved to intr.c
 *	where the masks live.
 *
 *	What could NOT move: cli(), sti() and getflags(), below, because
 *	C has no way to say them.
 */

	/*
	 *	pagemove -- move n bytes between kernel addresses, page
	 *	alignment not required.
	 *
	 *	On the VAX this walks page tables, because a kernel virtual
	 *	address is not its physical address and moving data has to
	 *	carry the frame numbers with it.  This machine identity-maps
	 *	the kernel, so there is nothing to walk: the bytes are the
	 *	whole job.  It stays a locore routine rather than becoming a
	 *	bcopy() call at each site because it is a machine primitive
	 *	and 4.3BSD's allocbuf() calls it by that name.
	 */
	.globl	_pagemove
_pagemove:
	jmp	_bcopy

/*
 * cli() / sti() -- interrupt enable, which C cannot say.
 */
	.globl	_getflags
_getflags:
	/*
	 *	EFLAGS, with only IF left set or clear.  The kernel has no
	 *	inline assembly, so the one thing C cannot ask -- "are
	 *	interrupts on?" -- has to be a function, the same way cli()
	 *	and sti() are.  splhigh() cannot answer it, because asking
	 *	it changes the answer.
	 */
	pushfl
	popl	%eax
	andl	$0x200,%eax
	ret

	.globl	_cli
_cli:
	cli
	ret

	.globl	_sti
_sti:
	sti
	ret

/*
 * The data segments, on the way INTO and OUT OF ring 3.
 *
 *	Intel's iret, returning to a LESS privileged level, checks ES, DS, FS
 *	and GS: a data segment whose DPL is lower than the new CPL is loaded
 *	with a NULL selector and its descriptor cache invalidated.  That is
 *	not an emulator quirk -- it is what the manual says the instruction
 *	does -- and after it, any access through DS faults with #GP.
 *
 *	This kernel left DS and ES alone: they stayed on the kernel's own
 *	data selector (0x10, DPL 0) all the way through the iret into ring 3.
 *	QEMU's CPU let that pass, so the port booted and ran an installed
 *	system.  Bochs built as a strict 386 does what the manual says, so
 *	the first DS access inside the first system call took a #GP, the #GP
 *	handler needed DS too, and the machine triple-faulted at "entering
 *	ring 3" -- measured, and the reason `bochsrun.sh` could never reach
 *	a shell.
 *
 *	So every path that irets to ring 3 loads the USER data selector
 *	(0x23, DPL 3) first.  The kernel does not have to restore its own on
 *	the way back in: the two descriptors are identical apart from the DPL
 *	-- base 0, limit 4G, read/write -- so 0x23 is usable at CPL 0 as
 *	well, and ring 0 keeps working with whatever the user had.
 *
 *	Written as bytes because this assembler has no segment-register
 *	class, the same reason the cr0/cr3 writes below are bytes:
 *
 *		8E /r	MOV Sreg, r/m16
 *		0xD8 = mod 11, reg 3 (DS), r/m 0 (EAX)
 *		0xC0 = ... ES    0xE0 = ... FS    0xE8 = ... GS
 *
 *	%eax is dead at every one of these sites: the iret frame's copy is
 *	what popa restores, and enter_user and forkret load it themselves.
 */
/*
 * enter_user(eip, esp, edi) -- drop to ring 3 and do not come back.
 *
 * The kernel stack pointer is saved so a system call that never returns
 * (exit) can put it back and resume the caller.
 *
 * The third argument is loaded into %edi before the iret.  The iret sets
 * the user stack and %eip; the general registers are left as the kernel
 * has them, so that is the one channel there is for handing the entry
 * program a value.  run_user() passes the address of the boot-flags
 * string (what argv[1] of init will be), and the template carries it in
 * %edi, untouched, to the exec at its end.
 */
	.globl	_enter_user
	.globl	_k_saved_esp
_enter_user:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	movl	4(%esp),%eax		/* user eip */
	movl	8(%esp),%edx		/* user esp */
	movl	12(%esp),%edi		/* user %edi: boot-flags string */
	movl	%esp,_k_saved_esp

	pushl	$0x23			/* user ss, RPL 3 */
	pushl	%edx
	pushl	$0x202			/* eflags: IF, bit 1 */
	pushl	$0x1b			/* user cs, RPL 3 */
	pushl	%eax
	iret

	resume_kernel:
	movl	_k_saved_esp,%esp
	ret

/*
 * swtch(from, to) -- switch from one kernel stack to another.
 *
 * 4.3BSD's swtch() takes no arguments and works through u.u_procp; the
 * argument form is Jolitz's, and it is used here because it lets a switch
 * be tested at boot with two stacks that belong to no process at all.
 *
 * What must be saved is only what the C compiler treats as callee-saved:
 * ebp, ebx, esi and edi.  Everything else -- eax, ecx, edx, the flags --
 * is scratch across a call to swtch() by the compiler's own rules, and the
 * interrupt entry path has already put the user's registers on this stack.
 * That is the whole economy of an i386 context: the context is the stack.
 *
 * The saved value is the stack pointer *after* the pushes, so a switch back
 * in pops the four registers and returns to the instruction after the call.
 * A process that has never run is primed to look exactly like that -- see
 * procsetup() in machdep.c.
 */
	/*
	 *	pcbswitch, not swtch.  4.3BSD's swtch() takes no arguments -- it
	 *	means "give up the processor, pick the next process" -- and lives
	 *	in kern_synch.c here.  This is the mechanism one level below:
	 *	save this stack, load that one.  K&R C accepts a mismatched call
	 *	silently, so two different functions with one name is how a stack
	 *	gets corrupted and nobody sees it.
	 */
	.globl	_pcbswitch
_pcbswitch:
	movl	4(%esp),%edx		/* from: struct pcb * */
	movl	8(%esp),%ecx		/* to:   struct pcb * */

	pushl	%ebp
	pushl	%ebx
	pushl	%esi
	pushl	%edi
	movl	%esp,0(%edx)		/* pcb_ksp is the first field */
	movl	0(%ecx),%esp
	popl	%edi
	popl	%esi
	popl	%ebx
	popl	%ebp
	ret

/*
 * enable_paging(pdir) -- load cr3 and set cr0.PG.
 *
 * The last step of pmap_bootstrap() and the only one that cannot be undone.
 * cr3 takes the directory's physical address; the kernel is identity mapped,
 * so `&IdlePTD[0]' is that address.  cr0's high bits (PSE, etc.) are left as
 * they are by writing back what was read.
 */
	.globl	_enable_paging
_enable_paging:
	movl	4(%esp),%eax		/* page directory physical address */

	/*
	 * Control registers are written as bytes because THIS ASSEMBLER HAS
	 * NO CONTROL-REGISTER CLASS.  `movl %eax,%cr3' is a parse error --
	 * "Illegal register" -- because cr0/cr2/cr3 are not in its register
	 * table, and adding them needs a new operand type threaded through
	 * the size tables, not just three table entries.
	 *
	 * So the three encodings, which are fixed and documented:
	 *
	 *	0F 22 D8	movl %eax,%cr3
	 *	0F 20 C0	movl %cr0,%eax		(and 0F 22 C0 back)
	 *
	 * This is the escape hatch, and it is recorded in MISCTODO as a
	 * toolchain gap rather than presented as the right way to write it.
	 */
	.byte	0x0F, 0x22, 0xD8	/* movl %eax,%cr3 */

	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	orl	$0x80000000,%eax	/* cr0.PG */
	.byte	0x0F, 0x22, 0xC0	/* movl %eax,%cr0 */

	jmp	1f			/* the next instruction sees paging on */
1:	ret

/*
 * cr2read() -- the faulting address of the last page fault.
 *
 * Read with the byte encoding for the same reason _enable_paging writes cr3
 * that way: this assembler has no control-register operand class.  Without
 * it a page fault inside user code is nearly undiagnosable -- the trap output
 * says "page fault, code 5" and nothing about which address, so every
 * candidate cause has to be guessed at.
 */
	.globl	_cr2read
_cr2read:
	.byte	0x0F, 0x20, 0xD0	/* movl %cr2,%eax */
	ret

/*
 * The x87 primitives.
 *
 *	Written as raw bytes for the same reason _enable_paging writes the
 *	control registers that way: this assembler has no control-register
 *	operand class and its x87 table stops at the synthetic 0x60-0x6D
 *	opcodes (flds .. fildl).  fnsave, frstor and fninit are not in it,
 *	and neither is anything that touches cr0.
 *
 *	The encodings are fixed by the architecture and are the whole of
 *	what is needed:
 *
 *		DD /6	fnsave	mem108		save state, then re-initialise
 *		DD /4	frstor	mem108		load a saved state
 *		DB E3	fninit			initialise, no check of pending
 *
 *	With the operand address in %eax, ModRM with mod=00 and rm=000 is
 *	0x30 for /6 and 0x20 for /4.
 *
 *	CR0.TS (bit 3) is the lazy-switch bit: with it set, the FIRST x87
 *	instruction after a context switch raises #NM instead of running, so
 *	the kernel learns which process actually uses the FPU and saves the
 *	108 bytes only for those.
 */
	.globl	_fpu_fnsave
_fpu_fnsave:
	movl	4(%esp),%eax
	.byte	0xDD, 0x30		/* fnsave (%eax) */
	ret

	.globl	_fpu_frstor
_fpu_frstor:
	movl	4(%esp),%eax
	.byte	0xDD, 0x20		/* frstor (%eax) */
	ret

	.globl	_fpu_fninit
_fpu_fninit:
	.byte	0xDB, 0xE3		/* fninit */
	ret

/*
 *	The rest of CR0, for the 386/387 question.
 *
 *	CR0.NE (bit 5) is a 486 AND LATER BIT.  On a 386 it is reserved, and
 *	writing a one there is not "ignored politely" -- the architecture says
 *	reserved bits must be zero and a 386 may raise #GP.  So a kernel that
 *	writes NE unconditionally is a kernel that cannot run on the hardware
 *	it claims to target, which is why these three exist: EM must be
 *	cleared before the unit can be used at all, NE must only be set where
 *	it exists, and ET says whether the coprocessor is a 287 or a 387.
 */
	.globl	_fpu_getcr0
_fpu_getcr0:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	ret

	.globl	_fpu_getem
_fpu_getem:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	andl	$4,%eax			/* cr0.EM, bit 2 */
	ret

	.globl	_fpu_clearem
_fpu_clearem:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	/*
	 *	andl $0xFFFFFFFB,%eax -- opcode 25 is AND eAX, imm32; see the
	 *	note on _fpu_clrts for why it is written out.
	 */
	.byte	0x25, 0xFB, 0xFF, 0xFF, 0xFF
	.byte	0x0F, 0x22, 0xC0	/* movl %eax,%cr0 */
	ret

	.globl	_fpu_getet
_fpu_getet:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	andl	$16,%eax		/* cr0.ET, bit 4: 1 = 387, 0 = 287 */
	ret

/*
 *	fnclex -- clear the x87 exception flags without touching the state.
 *
 *	This is what the legacy interrupt path is built on: an unmasked x87
 *	error asserts FERR#, IRQ13 arrives, and the handler must CLEAR the
 *	condition before returning or the line is still asserted and the
 *	interrupt fires again for ever.  fninit would also clear it, but it
 *	would also wipe the register stack, and the process that is about to
 *	be signalled has a right to have its core dumped with real values in
 *	it.
 */
/*
 *	fpu_status -- the x87 status word, as fnstsw %ax leaves it.
 *
 *	fnstsw without `fwait' is the no-wait form, which matters here: called
 *	on a machine whose coprocessor is not responding, a `wait' prefix
 *	blocks for ever on the 386, and this is exactly the probe that has to
 *	survive that.
 */
	.globl	_fpu_status
_fpu_status:
	.byte	0xDF, 0xE0		/* fnstsw %ax */
	ret

	.globl	_fpu_fnclex
_fpu_fnclex:
	.byte	0xDB, 0xE2		/* fnclex */
	ret

	.globl	_fpu_setts
_fpu_setts:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	orl	$8,%eax			/* cr0.TS */
	.byte	0x0F, 0x22, 0xC0	/* movl %eax,%cr0 */
	ret

/*
 *	_fpu_setne -- CR0.NE, so an x87 error becomes a #MF TRAP.
 *
 *	With NE clear (the reset default) an unmasked x87 exception raises
 *	the legacy external interrupt on IRQ13 instead, which this machine
 *	does not wire and does not want: the error would appear as a
 *	spurious interrupt from a device that does not exist, and the
 *	process that caused it would never hear about it.
 *
 *	With NE set the CPU raises vector 16, #MF, which trap() turns into
 *	SIGFPE.  Set once at boot, before any user process can use the
 *	FPU.
 */
	.globl	_fpu_setne
_fpu_setne:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	orl	$0x20,%eax		/* cr0.NE, bit 5 */
	.byte	0x0F, 0x22, 0xC0	/* movl %eax,%cr0 */
	ret

	.globl	_fpu_getne
_fpu_getne:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	andl	$0x20,%eax		/* cr0.NE alone */
	ret

	.globl	_fpu_getts
_fpu_getts:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	andl	$8,%eax			/* cr0.TS alone */
	ret

	.globl	_fpu_clrts
_fpu_clrts:
	.byte	0x0F, 0x20, 0xC0	/* movl %cr0,%eax */
	/*
	 *	andl $0xFFFFFFF7,%eax -- written out, because a 32-bit
	 *	immediate on `andl' is an assembler path nothing else in this
	 *	tree exercises, and getting it wrong here would silently leave
	 *	cr0 alone.  Opcode 25 is "AND eAX, imm32".
	 */
	.byte	0x25, 0xF7, 0xFF, 0xFF, 0xFF
	.byte	0x0F, 0x22, 0xC0	/* movl %eax,%cr0 */
	ret

/*
 * procsetup(pcb, kstack_top, entry) -- prime a stack for its first switch.
 *
 * The layout a switch expects, from the top down, is the return address
 * above the four saved registers.  Building it here rather than in
 * assembly at the call site means the order lives in one place, and the
 * matching pop order in swtch() is three lines above it.
 */
	.globl	_procsetup
_procsetup:
	movl	4(%esp),%eax		/* pcb */
	movl	8(%esp),%edx		/* kstack_top */
	movl	12(%esp),%ecx		/* entry */

	leal	-20(%edx),%edx		/* 5 slots: ret, ebp, ebx, esi, edi */
	movl	%ecx,16(%edx)		/* return address: where 'ret' lands */
	movl	$0,12(%edx)		/* ebp */
	movl	$0,8(%edx)		/* ebx */
	movl	$0,4(%edx)		/* esi */
	movl	$0,0(%edx)		/* edi */
	movl	%edx,0(%eax)		/* pcb_ksp */
	ret

/*
 * forkret -- the first thing a forked child executes in kernel mode.
 *
 * A child is primed so that pcbswitch's "ret" lands here, with an iret frame
 * laid out immediately above.  The two things it must do are the two halves
 * of fork's return-value rule:
 *
 *	eax = 0		-- the child's fork() returns 0
 *	iret		-- back to the instruction after the parent's int $0x80
 *
 * Nothing else has to happen.  The child shares the parent's address space,
 * so the code and stack its iret returns to are already correct; and it is
 * the same instruction stream, so there is no call chain to resume.
 *
 * Carry is cleared by the primed eflags rather than here, because iret
 * restores eflags from the frame and would overwrite anything set below it.
 */
	.globl	_forkret
_forkret:
	movl	$0x23,%eax
	.byte	0x8E, 0xD8		/* movl %eax,%ds */
	.byte	0x8E, 0xC0		/* movl %eax,%es */
	.byte	0x8E, 0xE0		/* movl %eax,%fs */
	.byte	0x8E, 0xE8		/* movl %eax,%gs */
	xorl	%eax,%eax
	iret

/*
 * procsetupuser(pcb, kstack_top, eip, eflags, usp, edi, esi, ebx, ebp) --
 * prime a kernel stack so
 * that a switch into it returns to *user* mode.
 *
 * procsetup() above primes a stack to begin at a C function; this primes one
 * to leave the kernel.  The difference is what sits above the five slots
 * pcbswitch pops: instead of an entry address, the address of the iret stub,
 * and above that the frame iret consumes.
 *
 * From kstack_top downward:
 *
 *	-4  ss
 *	-8  user esp
 *	-12 eflags
 *	-16 cs
 *	-20 eip		(iret pops in this order: eip, cs, eflags, esp, ss)
 *	-24 forkret		<- pcbswitch's ret lands here
 *	-28 ebp
 *	-32 ebx
 *	-36 esi
 *	-40 edi		<- pcb_ksp points here
 *
 * so pcbswitch pops edi..ebp, rets to forkret, forkret zeroes eax, and iret
 * consumes the five words above it.  The selectors are fixed by the GDT,
 * which is why cs and ss are constants here and not arguments -- and they
 * carry RPL 3 (0x1b, 0x23), not the bare GDT indices (0x18, 0x20).  An iret
 * whose target cs has the wrong privilege level faults with the selector as
 * its error code, which is how this was found: "type 13 general protection,
 * code 18".
 */
	.globl	_procsetupuser
_procsetupuser:
	movl	4(%esp),%eax		/* pcb */
	movl	8(%esp),%edx		/* kstack_top */
	movl	12(%esp),%ecx		/* eip */
	movl	16(%esp),%ebx		/* eflags */
	movl	20(%esp),%esi		/* user esp */

	leal	-40(%edx),%edx		/* ten slots */
	movl	%ecx,20(%edx)		/* eip */
	movl	$0x1b,24(%edx)		/* cs: user code selector, RPL 3 */
	movl	%ebx,28(%edx)		/* eflags */
	movl	%esi,32(%edx)		/* user esp */
	movl	$0x23,36(%edx)		/* ss: user data selector, RPL 3 */
	movl	$_forkret,16(%edx)	/* where pcbswitch's ret lands */
	/*
	 * The four registers pcbswitch pops.  Arguments are at 24, 28, 32 and
	 * 36 -- 20 is usp, the fifth, and reading one slot early once put the
	 * user stack pointer into edi and the parent's edi into esi.
	 */
	movl	36(%esp),%ecx		/* the parent's ebp */
	movl	%ecx,12(%edx)
	movl	32(%esp),%ecx		/* the parent's ebx */
	movl	%ecx,8(%edx)
	movl	28(%esp),%ecx		/* the parent's esi */
	movl	%ecx,4(%edx)
	movl	24(%esp),%ecx		/* the parent's edi */
	movl	%ecx,0(%edx)
	movl	%edx,0(%eax)		/* pcb_ksp */
	ret

/*
 * outb(port, value) and inb(port).
 */
	.globl	_outb
_outb:
	movl	4(%esp),%edx		/* port */
	movl	8(%esp),%eax		/* value */
	outb	%al,%dx
	ret

/*
 * inl(port) -- one 32-bit read.
 *
 * Used by the ATA driver to take two data words at once; see the comment
 * there for why a 16-bit read is wanted and a byte read will not do.
 */
	.globl	_inl
_inl:
	movl	4(%esp),%edx
	inl	%dx,%eax
	ret

	.globl	_inb
_inb:
	movl	4(%esp),%edx
	inb	%dx,%al
	movzbl	%al,%eax
	ret

/*
 * inw(port, ...) -- one 16-bit read, and outw(port, value).
 *
 *	THE ATA DATA REGISTER IS SIXTEEN BITS WIDE, and until now nothing
 *	could say so: the assembler's table has inb/inl/outb/outl and no
 *	inw/outw (as.i386/instrs, "Port I/O 0x4C-0x4F"), so wd.c took every
 *	ATAPI/ATA word 32 bits at a time and relied on the chipset splitting
 *	the access into two data cycles.  That is true of a chipset that
 *	collapses the whole dword into the device FIFO -- QEMU and Bochs both
 *	do -- and FALSE of a real 16-bit ISA IDE card, where the second cycle
 *	lands at 0x1F2, the SECTOR COUNT register.  On such a card every
 *	second word of a sector comes back as the sector count.
 *
 *	The opcode is emitted as bytes because the mnemonic does not exist.
 *	0x66 is the operand-size override and ED/EF are IN AX,DX and
 *	OUT DX,AX, so 0x66 0xED is `inw %dx,%ax` and 0x66 0xEF is
 *	`outw %ax,%dx`.  This file already uses .byte for encodings the
 *	assembler has no mnemonic for (the segment loads above); teaching the
 *	table a 16-bit port form is the tidier eventual fix and is a change
 *	to the assembler, not to this file.
 *
 *	The zero-extension in _inw is not decoration: the ATA data port
 *	advances its FIFO by WORD, so the caller must get 16 bits and treat
 *	them as 16, not inherit whatever was in the upper half of eax.
 */
	.globl	_inw
_inw:
	movl	4(%esp),%edx		/* port */
	.byte	0x66, 0xED		/* inw %dx,%ax */
	movzwl	%ax,%eax
	ret

	.globl	_outw
_outw:
	movl	4(%esp),%edx		/* port */
	movl	8(%esp),%eax		/* value */
	.byte	0x66, 0xEF		/* outw %ax,%dx */
	ret

/*
 * outl(port, value) -- one 32-bit write.
 *
 * The counterpart of inl().  Kept because other drivers want a dword port
 * write; the ATA driver does NOT use it any more for data.
 *
 * The comment here used to justify the ATA driver's dword transfers:
 * "an ISA chipset turns a 32-bit write into two 16-bit cycles, low word
 * first, which is the same property inl() relies on".  That is true of a
 * chipset that folds the access into the device FIFO and false of a real
 * 16-bit ISA card, where the second cycle lands on the next register --
 * for the ATA data port, the sector count.  wd.c writes words with outw()
 * now; see _inw above and the note in wd_read().
 */
	.globl	_outl
_outl:
	movl	4(%esp),%edx		/* port */
	movl	8(%esp),%eax		/* value */
	outl	%eax,%dx
	ret

/*
 * breakpoint() -- execute int3 and come back.
 *
 * Used by the self-test to prove the trap path works end to end: without a
 * working IDT this does not return, and without a correct stub the handler
 * reads the wrong words off the stack.
 */
	.globl	_breakpoint
_breakpoint:
	int3
	ret

/*
 * halt() -- stop the machine, for good.
 *
 * This used to be "hlt; ret" on the reasoning that there were no interrupts
 * to return from.  That stopped being true when the scheduler was real: the
 * boot now ends in an ordinary process with interrupts enabled, so the clock
 * woke the processor out of hlt and it ran on into whatever followed --
 * an invalid-opcode trap at address 0x1e, after "KERNEL PASS" had been
 * printed.  A verb that means "stop" must not return.
 *
 * cli, then hlt in a loop: the interrupt cannot arrive, and if it somehow
 * does the processor comes back here instead of falling through.
 */
	.globl	_halt
_halt:
	cli
1:	hlt
	jmp	1b

/*
 * hlt -- stop until an interrupt arrives, and come back.
 *
 * Different from halt() above only in returning: idle() calls this, and a
 * processor that never returned from idle would never run anything the
 * clock woke.  Interrupts must be enabled by the caller.
 */
	.globl	_hlt
_hlt:
	hlt
	ret

/*
 * ===================================================================
 * Protected mode segments
 * ===================================================================
 *
 * The console enters with a GDT of its own -- flat code at 0x08, flat data
 * at 0x10 -- which is enough to run a kernel and nothing else.  User mode
 * needs two more selectors at DPL 3 and a TSS to hold the ring 0 stack the
 * CPU switches to on a trap, so the kernel builds its own table.
 *
 * The layout follows the console's for the first two entries, so the
 * selectors already in CS and DS stay valid across the change.
 *
 *	0x00  null
 *	0x08  flat 32-bit code, DPL 0
 *	0x10  flat 32-bit data, DPL 0
 *	0x18  flat 32-bit code, DPL 3
 *	0x20  flat 32-bit data, DPL 3
 *	0x28  TSS (filled in at run time by tss_install)
 */
	.data
	.align	2
	.globl	_gdt
_gdt:
	.long	0x00000000, 0x00000000		/* 0x00 null */
	.long	0x0000ffff, 0x00cf9a00		/* 0x08 code, DPL 0 */
	.long	0x0000ffff, 0x00cf9200		/* 0x10 data, DPL 0 */
	.long	0x0000ffff, 0x00cffa00		/* 0x18 code, DPL 3 */
	.long	0x0000ffff, 0x00cff200		/* 0x20 data, DPL 3 */
	.long	0x00000000, 0x00000000		/* 0x28 TSS, set later */

	.globl	_k_saved_esp
_k_saved_esp:
	.long	0

	.globl	_gdtdesc
_gdtdesc:
	.word	47				/* 6 entries x 8, minus 1 */
	.long	_gdt

/*
 * tlbflush() -- drop every cached translation.
 *
 * Reloading cr3 is the portable way: the CPU discards the TLB when cr3 is
 * written, and it needs no knowledge of which pages changed.  The control
 * register is written as bytes for the reason given in enable_paging().
 */
	.globl	_tlbflush
_tlbflush:
	.byte	0x0F, 0x20, 0xD8	/* movl %cr3,%eax */
	.byte	0x0F, 0x22, 0xD8	/* movl %eax,%cr3 */
	ret

/*
 * Space for the page directory and page tables.
 *
 * They must be 4KB-aligned: cr3 holds the directory's address with its low
 * 12 bits ignored, so a misaligned directory maps nothing.  And this
 * assembler CANNOT express that -- `.align 12' is downgraded to `.align 2'
 * with a warning, because an a.out data segment has no way to describe a
 * 4KB boundary:
 *
 *	WARNING: .align 12 is NOT preserved by the loader
 *	WARNING: .align 12 converted to .align 2
 *
 * So the alignment is done at run time instead: each block is declared one
 * page larger than it needs and pmap_bootstrap() rounds the address up.  The
 * slack costs 12KB and removes the dependency on a toolchain feature that
 * does not exist.
 *
 * Sizes must match pmap.c's KIDENT_PT.  The "identity map covers the image"
 * check is what notices if they stop agreeing.
 */
	/*
	 * In .text, not .data, and that is not an oversight: this image's
	 * data-segment symbols do not agree with where the data bytes land
	 * (a 176-byte discrepancy, recorded under "the data-symbol vs
	 * data-content mismatch in ld").  A table whose address comes from a
	 * data symbol would be filled at one address and used at another, and
	 * the page directory would be garbage.  Text symbols are exact.
	 *
	 * They are zeroed by pmap_bootstrap() before use, because .text is
	 * loaded with the file's bytes, not cleared.
	 */
	.text
	.align	2
	.globl	_pmap_ptd_space
_pmap_ptd_space:
	.space	8192			/* 4096 + one page of slack */

	.globl	_pmap_kpt_space
_pmap_kpt_space:
	/*
	 *	One page table per 4MB of identity-mapped memory.  32MB needs 8,
	 *	32768 bytes; this was 16384 + slack, i.e. 16MB and not a page
	 *	more.
	 *
	 *	That mattered because the page pool runs from the end of the
	 *	kernel image to the top of RAM, which on a 64MB machine is
	 *	~2.4MB to 64MB.  Every page above 16MB was outside the identity
	 *	mapping, so `ctob(pa)' -- which is how the kernel reaches the
	 *	CONTENTS of a pool page: to zero it, to copy a fork's memory,
	 *	to read a text page from an inode -- would fault in kernel mode
	 *	for any page up there.  Nothing had hit it because allocation
	 *	ascends from the bottom and no test used 13.6MB of user pages.
	 *
	 *	The map now covers the whole machine, not just the memory below
	 *	the window.  The window occupies exactly one 4MB chunk -- the
	 *	one at USER_VA, 32MB -- and the identity map skips that chunk
	 *	and carries on above it, so physical memory from 36MB to the
	 *	top of RAM is addressable again.  Before this, 34MB of a 64MB
	 *	machine could not be used at all: the pool stopped at 32MB
	 *	because every page past it had no identity mapping to be
	 *	reached through.
	 *
	 *	16 tables of 4KB is 64MB, plus a page of slack for pround().
	 *	The kernels of pmap.c's KIDENT_PT bound how much of it is
	 *	filled: whatever RAM there is, up to 64MB.
	 */
	.space	69632			/* 65536 + slack: 16 tables, 64MB */

	.globl	_pmap_upt_space
_pmap_upt_space:
	/*
	 *	The identity table spans the whole window: one page table per
	 *	4MB chunk, so NCHUNK pages.  With an 8MB window that is 8192
	 *	bytes, plus a page of slack for pround() to align into.
	 */
	.space	12288			/* 8192 + slack: 2 tables, 8MB */

/*
 * The first user program.
 *
 * Copied to USER_VA and run there, so the address it executes at and the
 * address the kernel validated against are the same thing.  It writes one
 * line through int $0x80 and exits; the kernel's checks are on the far side.
 */
	.data
	.align	2
	.globl	_uprog
_uprog:					/* same code, whichever address */
	/*
	 * Four local labels, because this assembler has ten and a program
	 * with a failure path per syscall uses them up.  The trick that keeps
	 * it to four: `movl' and `lea' do not touch the flags, so a failure
	 * code can be planted in %ebp AFTER the int $0x80 and BEFORE the jb
	 * that tests carry.  %ebp is restored by the syscall's popa, so it
	 * survives, and one exit path serves every failure.
	 *
	 *	1  write the character in %edx, then exit(0)
	 *	2  exit with the code in %ebp
	 *	3  the vfork child	4  vfork join
	 *	5  the forked child	6  fork join
	 */
	movl	$0x4f4b2021,%edx	/* '!', ' ', 'K', 'O' */
	pushl	%edx
	movl	%esp,%ecx
	pushl	$4
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	leal	20(%esp),%esp
	movl	$10,%ebp
	jb	2f

	/* chdir("/etc"): terminator pushed first, so %esp names the string */
	movl	$0,%eax
	pushl	%eax
	movl	$0x6374652f,%eax
	pushl	%eax
	movl	%esp,%ecx
	pushl	%ecx
	pushl	$0
	movl	$12,%eax
	int	$0x80
	/*
	 *	FOUR words were pushed, so FOUR must come back.  This said
	 *	12 and left four bytes on the stack -- invisible while the
	 *	identity map made the memory above USRSTACK real, and a
	 *	fault now that the window ends there.
	 */
	leal	16(%esp),%esp
	movl	$11,%ebp
	jb	2f

	/* open("passwd") -- relative, so this only works if chdir took */
	movl	$0x00006477,%eax
	pushl	%eax
	movl	$0x73736170,%eax
	pushl	%eax
	movl	%esp,%ecx
	pushl	$0
	pushl	$0
	pushl	%ecx
	pushl	$0
	movl	$5,%eax
	int	$0x80
	leal	24(%esp),%esp	/* six pushes, six words back */
	movl	$12,%ebp
	jb	2f
	movl	%eax,%ebx

	pushl	$0			/* read 4 bytes */
	movl	%esp,%ecx
	pushl	$4
	pushl	%ecx
	pushl	%ebx
	pushl	$0
	movl	$3,%eax
	int	$0x80
	leal	16(%esp),%esp
	movl	$13,%ebp
	jb	2f

	movl	%esp,%ecx		/* write them */
	pushl	$4
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	leal	16(%esp),%esp
	movl	$14,%ebp
	jb	2f

	pushl	$0			/* lseek(fd, 0, L_SET) */
	pushl	$0
	pushl	%ebx
	pushl	$0
	movl	$19,%eax
	int	$0x80
	leal	16(%esp),%esp
	movl	$15,%ebp
	jb	2f

	pushl	$0			/* read again */
	movl	%esp,%ecx
	pushl	$4
	pushl	%ecx
	pushl	%ebx
	pushl	$0
	movl	$3,%eax
	int	$0x80
	leal	16(%esp),%esp
	movl	$13,%ebp
	jb	2f

	movl	%esp,%ecx		/* write again */
	pushl	$4
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	leal	16(%esp),%esp
	movl	$14,%ebp
	jb	2f

	pushl	%ebx			/* close */
	pushl	$0
	movl	$6,%eax
	int	$0x80
	leal	8(%esp),%esp
	movl	$16,%ebp
	jb	2f
	leal	4(%esp),%esp		/* drop the read buffer */

	/*
	 * creat() was exercised here and found a real bug: the allocator
	 * panics with "ialloc: dup alloc" because the free-inode bitmap
	 * offers inode 32, which is a live directory (mode 0100755).  That is
	 * recorded in MISCTODO rather than worked around, and creat/unlink
	 * stay wired in the syscall table -- the table entry is right and the
	 * index check covers it; it is the allocator underneath that is not.
	 */

	/*
	 * vfork: the child shares the parent's memory and the parent is
	 * suspended until it exits, so 'V' then 'P' with no wait() in
	 * between is the whole proof.
	 *
	 * Then fork, with the memory test that makes it mean something: a
	 * byte on the parent's stack is 'A', the child sets it to 'B', the
	 * parent waits and reads it back.  'A' means the child had memory of
	 * its own; 'B' would mean the two shared one address space.
	 *
	 * The 'A' is pushed as an immediate, not through %edi: %edi arrived
	 * from enter_user() as the address of the boot-flags string and is
	 * not used by the template until the exec at its end.
	 */
	pushl	$0x41			/* 'A' on the stack */
	movl	%esp,%esi		/* esi = &byte */

	pushl	$0
	movl	$66,%eax		/* vfork */
	int	$0x80
	leal	4(%esp),%esp
	movl	$19,%ebp
	jb	2f
	testl	%eax,%eax
	jz	7f
	movl	$0x50,%edx		/* 'P': the parent */
	jmp	4f

	/*
	 * The vfork child prints 'V' and exits, and it must not fall through
	 * into the fork below -- a vfork child that continued would run the
	 * rest of the program and the transcript would say so twice.  It has
	 * its own copy of the write so that no label has to distinguish the
	 * two roles afterwards.
	 */
7:	movl	$0x56,%edx		/* 'V' */
	pushl	%edx
	movl	%esp,%ecx
	pushl	$1
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	pushl	$0
	pushl	$0
	movl	$1,%eax
	int	$0x80

4:	pushl	%edx			/* the parent's 'P' */
	movl	%esp,%ecx
	pushl	$1
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	leal	20(%esp),%esp
	movl	$14,%ebp
	jb	2f

	pushl	$0			/* fork */
	movl	$2,%eax
	int	$0x80
	leal	4(%esp),%esp
	movl	$17,%ebp
	jb	2f
	testl	%eax,%eax
	jz	5f

	pushl	$0			/* parent: wait for the child */
	movl	$7,%eax
	int	$0x80
	leal	4(%esp),%esp
	movl	$18,%ebp
	jb	2f

	movl	$0x6d,%edx		/* 'm': the byte changed - shared */
	cmpl	$0x42,(%esi)
	je	1f
	movl	$0x4d,%edx		/* 'M': unchanged - separate memory */
	jmp	6f

5:	movl	$0x42,(%esi)		/* the forked child's write */
	pushl	$0
	pushl	$0
	movl	$1,%eax
	int	$0x80

6:	nop				/* the parent joins here */

1:	pushl	%edx			/* write the verdict, then exit(0) */
	movl	%esp,%ecx
	pushl	$1
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax
	int	$0x80
	leal	20(%esp),%esp

	movl	$19,%ebp		/* the verdict write failed */
	jb	2f

	/*
	 * Back to the root directory before handing over.
	 *
	 * This program chdir'd to /etc above, to prove chdir(2) works: the
	 * open that follows is relative, so it only succeeds if the chdir
	 * took.  But the working directory survives exec(2) -- correctly; that
	 * is 4.3BSD's behaviour -- so the init program inherited /etc as its cwd, and so
	 * did everything init started.  On a real 4.3BSD the kernel starts
	 * process 1 with u_cdir = root, so "/" is what a freshly booted
	 * machine must have, and `pwd` at a shell prompt said /etc instead.
	 *
	 * chdir("/") here puts the machine in the state the kernel would have
	 * handed a real init.
	 */
	movl	$0,%eax
	pushl	%eax
	movl	$0x0000002f,%eax	/* "/" */
	pushl	%eax
	movl	%esp,%ecx
	pushl	%ecx
	pushl	$0
	movl	$12,%eax		/* chdir */
	int	$0x80
	leal	16(%esp),%esp		/* four pushes, four words back */

	/*
	 * execv("/etc/init", argv).
	 *
	 * The last thing this template does is hand the machine over to a
	 * program on the file system -- which is what init is: the process
	 * that outlives boot.  The path is 4.3BSD's own, /etc/init (the VAX
	 * template's asciz at locore.s's init), not a root-level /init: the
	 * medium decides which program is planted there, as with the VAX,
	 * and the kernel needs no change when the harness changes the program.
	 *
	 * It also keeps this file free of build-time switches: assembly is
	 * not preprocessed here, so #ifdef does not apply, and a symbol that
	 * the harness flips would have to be threaded through the assembler.
	 *
	 * "/etc/init" -- three words, one NUL after the name: "/etc" =
	 * 0x6374652f, "/ini" = 0x696e692f, "t\0\0\0" = 0x00000074.
	 */
	movl	$0x00000074,%eax	/* "t\0\0\0" */
	pushl	%eax
	movl	$0x696e692f,%eax	/* "/ini" */
	pushl	%eax
	movl	$0x6374652f,%eax	/* "/etc" */
	pushl	%eax
	movl	%esp,%ecx		/* -> "/etc/init" */

	/*
	 * argv = { "init", <boot flags>, 0 }.
	 *
	 * On a VAX init reads the flags from r11; here there is no register
	 * the kernel can hand an exec'd program, so the flags travel the
	 * way this init reads them -- argv[1], a '-' followed by 's' for
	 * RB_SINGLE and 'a' for RB_ASKNAME.  run_user() writes that string
	 * at the top of the user window and enter_user() puts its address
	 * in %edi, which the template has carried untouched since it
	 * started.  A normal boot (RB_AUTOBOOT, 0) is the bare "-".
	 *
	 * This used to pass "autoboot", which looked right and was not:
	 * init only reads flags after a leading '-', so any other first
	 * argument falls through to RB_SINGLE.  init then ran single() --
	 * a shell on the console -- and never reached /etc/rc.  See
	 * MISCTODO.
	 */
	movl	%edi,%ebx		/* -> "-", "-s", "-a" or "-sa" */
	pushl	$0			/* argv[2] */
	pushl	%ebx			/* argv[1] = boot flags */
	pushl	%ecx			/* argv[0] = "/etc/init" */
	movl	%esp,%edx		/* -> argv */
	pushl	$0			/* envp, written by execv() */
	pushl	%edx			/* argv */
	pushl	%ecx			/* fname */
	pushl	$0			/* dummy: ap = esp+4 */
	movl	$11,%eax
	int	$0x80
	leal	40(%esp),%esp		/* three-word path, argv, four args */
	movl	$20,%ebp		/* execv failed */
	jb	2f

	pushl	$0
	pushl	$0
	movl	$1,%eax
	int	$0x80

	/*
	 *	THE ERROR PATH EXITS.  It used to write the diagnostic code and
	 *	jump BACK to the verdict block, which ends with `jb 2f' -- so a
	 *	failure that kept the carry set re-entered itself for ever,
	 *	printing one character per pass and pushing five words each
	 *	time.  The stack climbed until it walked off the top of the
	 *	address space; with the window ending at USRSTACK that is a
	 *	fault rather than a silent crawl into physical memory, which is
	 *	how it was found.
	 */
2:	pushl	%ebp			/* the code, as one character */
	movl	%esp,%ecx
	pushl	$1
	pushl	%ecx
	pushl	$1
	pushl	$0
	movl	$4,%eax			/* write(1, &code, 1) */
	int	$0x80
	pushl	%ebp			/* exit(code) */
	pushl	$0
	movl	$1,%eax
	int	$0x80
	nop
	nop

	.globl	_uprog_end
_uprog_end:

/*
 *	setjmp, longjmp -- non-local goto.
 *
 *	4.3BSD uses these for the restart path of system calls: read() and
 *	write() set a label before sleeping, an interrupt does the longjmp,
 *	and the loop retries or returns EINTR.  On the VAX they are assembly
 *	in locore.s; sys/<machine>/Locore.c has only stubs there, for the
 *	debugger's benefit.
 *
 *	label_t is six ints (h/types.h), and this code is the definition of
 *	that: EBX, ESI, EDI, EBP, the stack pointer and the return address,
 *	in that order.  The first four are what the C calling convention says
 *	a callee must preserve; the last two are what "go back to that point"
 *	means.  The comment here used to say "eight ints", which matched
 *	neither this code nor the header, and the boot now asserts the size
 *	so the three cannot disagree again.
 *
 *	The saved ESP is the value it will have *after* setjmp returns, so
 *	longjmp can restore it and then "return" by jumping to the saved
 *	address.  Saving the pre-return ESP would leave the return address
 *	on the stack and longjmp would land one frame too deep.
 *
 *	longjmp's return value is 1, so a caller can tell a fresh setjmp
 *	(which returns 0) from a jump.
 */
	.text
	.globl	_setjmp
_setjmp:
	movl	4(%esp),%eax		/* eax = label */
	movl	%ebx,0(%eax)
	movl	%esi,4(%eax)
	movl	%edi,8(%eax)
	movl	%ebp,12(%eax)
	leal	4(%esp),%ecx		/* esp as it will be after ret */
	movl	%ecx,16(%eax)
	movl	(%esp),%ecx		/* return address */
	movl	%ecx,20(%eax)
	xorl	%eax,%eax		/* setjmp returns 0 */
	ret

	.globl	_longjmp
_longjmp:
	movl	4(%esp),%eax		/* eax = label */
	movl	0(%eax),%ebx
	movl	4(%eax),%esi
	movl	8(%eax),%edi
	movl	12(%eax),%ebp
	movl	16(%eax),%ecx		/* target esp */
	movl	20(%eax),%edx		/* target eip */
	movl	$1,%eax			/* longjmp "returns" 1 */
	movl	%ecx,%esp
	jmp	*%edx
