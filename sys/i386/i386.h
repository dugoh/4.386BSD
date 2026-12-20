/*
 * i386.h -- machine-dependent routines provided by locore.s.
 *
 * Everything privileged lives in the assembly, as it does on the VAX: the
 * machine-independent code calls a routine and does not know whether it is
 * `mtpr` or `outb` underneath.  That is also a hard requirement here --
 * this compiler has no inline assembly.
 */

/*
 * These are K&R definitions, which return int unless something says
 * otherwise.  Declaring them `void' here makes the declaration and the
 * definition disagree, and this compiler rejects that -- correctly.  When
 * the definitions gain explicit types, these can too.
 */
int	inb();			/* inb(port) */
int	outb();			/* outb(port, value) */
int	outl();			/* outl(port, value) */
int	halt();			/* hlt, and stay halted */
int	boot();			/* flush, then halt or reset (reboot(2)) */

int	start();		/* entry point, defined in locore.s */
int	breakpoint();		/* int3, for the self-test */

/*
 * Privileged instructions with no C equivalent.  Same reason as above:
 * this compiler has no inline assembly, so they live in locore.s.
 */
int	lidt();			/* lidt(ptr) */
int	sidt();			/* sidt(ptr) */
int	ltr();			/* ltr(sel) */
int	sti();
int	cli();

/*
 * Console, in cons.c.
 */
int	cons_init();
int	vga_init();
extern	int	vga_up;
extern	int	vga_row;
extern	int	vga_col;
int	putchar();
int	puts();
int	putn();
int	puthex();

/*
 * Traps, in trap.c.
 */
int	trap_init();
int	pic_mask_all();
int	pic_remap();

/*
 * Set before a deliberate trap: the handler records it and returns instead
 * of reporting a fault.  Cleared by the handler.
 */
extern	int	trapexpect;
extern	int	traptype;
extern	int	trappc;
extern	int	trapcount;

/*
 * machdep.c
 */
int	cpu_startup();
int	selftest();
int	startup();		/* startup(firstaddr), from main() */
int	startrtclock();
int	tss_install();
int	tss_set_esp0();
int	syscall_dispatch();
int	enter_user();
int	run_user();		/* clock.c: program the 8254, unmask IRQ0 */
int	sti();
int	cli();
