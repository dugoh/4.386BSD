/*	machine.h -- i386, for this port	*/

/*
 *	4.3BSD's adb.vax/machine.h in shape, for this machine instead.
 *
 *	A VAX address is classified by its top four bits -- 0x7... is a P0/P1
 *	address, 0x8... is system space -- and adb uses that to decide whether
 *	an address belongs to the process or to the kernel.  This machine has
 *	no such split: everything a process can reach is one window and the
 *	kernel is not in a core file at all, so the classification is by the
 *	window and the "kernel" answer is always no.
 */
#include <machine/vmparam.h>	/* USER_VA, USER_SZ */

/*
 *	THE PAGE SIZE now comes from the machine's own header.
 *
 *	This file used to `#undef NBPG' and redefine it 4096, and to redefine
 *	ctob/btoc with it, because userland was handed the VAX's
 *	machine/machparam.h where the page is 512 and the conversions have the
 *	511 baked in.  With the VAX's value every address adb computed was
 *	eight times too small and the symptom was `data address not found'
 *	for a global plainly in the core.
 *
 *	The workaround is gone because /usr/include/machine is now a link to
 *	usr/src/sys/i386, so <machine/machparam.h> here IS this machine's:
 *	NBPG 4096, and ctob/btoc written over NBPG rather than over a 512
 *	shift.  Nothing needs redefining, and the reason it could not be done
 *	before -- ps(1) dividing by (1024/NBPG) -- went with the same link.
 */

#define	PAGSIZ		NBPG
#define	TXTRNDSIZ	PAGSIZ

#define	DBNAME		"adb\n"
#define	LPRMODE		"%R"
#define	OFFMODE		"+%R"

#define	MAXINT		0x7fffffff
#define	MAXFILE		0xffffffff

/*
 *	WHERE A PROCESS'S ADDRESS SPACE STARTS AND ENDS -- also from the
 *	machine's own header now.
 *
 *	These were written out here because the medium handed userland the
 *	VAX's <machine/vmparam.h>, whose USRTEXT and USRSTACK are the VAX's,
 *	and adb builds its address maps out of them: with the VAX's values
 *	every absolute address -- every symbol, every saved register -- fell
 *	outside the maps.  This file includes <machine/vmparam.h>, which is
 *	usr/src/sys/i386/vmparam.h now, so they arrive already correct and
 *	agree with the kernel by construction rather than by a note saying
 *	that two files must be kept in step.
 */

/*
 *	The top of a process's stack, for the data map's second range.
 *	MAXSTOR is the VAX's 2GB and means nothing here; the stack lives at
 *	the top of the window and the map has to say so.
 */
#define	MAXSTOR		USRSTACK

/*
 *	WHERE THE KERNEL IS, and why adb needs to know.
 *
 *	The symbol file's text and data maps are built from ONE base address,
 *	and for a user program that base is USRTEXT -- ld adds it to every
 *	symbol, so a symbol's value, a saved %eip and a pointer in memory are
 *	all absolute in the user window.
 *
 *	The KERNEL IS NOT THERE.  It is linked at KERNEL_LOAD and runs at that
 *	PHYSICAL address, with no virtual mapping above it, so its symbols are
 *	absolute at 0x100000 and up.  With the user window as the base, adb's
 *	map covered 0x2000000..0x2071980 while every kernel symbol sat at
 *	0x1xxxxx -- outside it.  Data reads still worked, because the core map
 *	accepts any address, but `_main,4?ia' answered "text address not
 *	found" and no kernel code could be disassembled.
 *
 *	MEASURED, which is how this was found: `adb -k /vmunix /dev/mem' then
 *	`$m' printed `b1 = 2000000 e1 = 2071980' for /vmunix.
 *
 *	KERNEL_LOAD must equal i386/machparam.h's.  adb cannot include the
 *	kernel's machparam.h -- it pulls in struct pte and the whole kernel --
 *	so it is written here, and the two move together.
 */
#define	KERNEL_LOAD	0x100000
/*
 *	How much address space to call "the kernel" for the INKERNEL test.
 *	The kernel image sits in the first four megabytes, so this is
 *	generous, and it still cannot reach the user window -- which is at
 *	1GB, above every physical address the kernel maps.
 */
#define	KERNEL_MAXSZ	0x1000000

/*
 *	INKERNEL -- is this address in the kernel's own image?
 *
 *	On a VAX this asks whether the top bits are set.  Here the kernel and
 *	the user window are both low addresses in one flat space, and the only
 *	thing that separates them is which range the address falls in.  adb
 *	uses this to decide whether a symbol belongs to the kernel; with the
 *	map now based at KERNEL_LOAD it can answer from the image's own extent.
 */
#define	INKERNEL(x)	((x) >= KERNEL_LOAD && (x) < KERNEL_LOAD + KERNEL_MAXSZ)

#define	INSTACK(x)	(((x) >= USER_VA) && ((x) < USER_VA + USER_SZ))
#define	INUDOT(x)	(0)
#define	KVTOPH(x)	(x)
#define	KERNOFF		0
