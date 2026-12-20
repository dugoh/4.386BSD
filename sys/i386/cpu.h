/*
 * Copyright (c) 1982, 1986, 1988 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)cpu.h	7.7 (Berkeley) 5/3/03
 */

/*
 * i386/cpu.h -- CPU identification.
 *
 * On the VAX this header describes the SID register: one word that says
 * which model the kernel is running on, with a bit layout per machine
 * (8600, 8200, 780, 750, ...).  The kernel reads it to decide which bugs to
 * work around and how much memory management to use.
 *
 * There is no SID register here.  The i386's equivalent is CPUID, which
 * this port does not interrogate: the machine is a 486-or-later under an
 * emulator, the kernel makes no model-dependent decisions, and inventing a
 * structure to hold an answer nobody asks for would be the wrong kind of
 * porting.
 *
 * The header exists because machine-independent files include it --
 * vm_text.c does, and never uses anything from it, which is true of the VAX
 * build as well.  When the port needs to know which CPU it is on -- for
 * cache handling, or for a bug whose workaround is model-specific -- this
 * is where that goes, and the shape to copy is a small struct filled from
 * CPUID rather than the VAX's union.
 */

#ifndef _MACHINE_CPU_H_
#define _MACHINE_CPU_H_
#endif
