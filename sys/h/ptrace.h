/*
 * Copyright (c) 1980, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)ptrace.h	7.1 (Berkeley) 6/4/86
 */

#ifndef _PTRACE_
#define _PTRACE_

#define PT_TRACE_ME	0	/* child declares it's being traced */
#define PT_READ_I	1	/* read word in child's I space */
#define PT_READ_D	2	/* read word in child's D space */
#define PT_READ_U	3	/* read word in child's user structure */
#define PT_WRITE_I	4	/* write word in child's I space */
#define PT_WRITE_D	5	/* write word in child's D space */
#define PT_WRITE_U	6	/* write word in child's user structure */
#define PT_CONTINUE	7	/* continue the child */
#define PT_KILL		8	/* kill the child process */
#define PT_STEP		9	/* single step the child */

/*
 *	Where u_fpsave sits in struct user.
 *
 *	A debugger addresses the u area by BYTE OFFSET, so it has to know
 *	this number, and a debugger cannot include <user.h>.  Publishing it
 *	here means both sides agree -- but a hand-written offset is exactly
 *	the kind of thing that drifts silently, so the kernel itself checks
 *	this value against `&((struct user *)0)->u_fpsave' at boot and fails
 *	the gate if they disagree.  See init_main.c.
 *
 *	The offset names the first word of the 108-byte fnsave image, whose
 *	low half is the x87 control word.
 *
 *	2676 is what THIS kernel's compiler says.  A host compiler with the
 *	same headers computed 4168, because struct user's layout is not the
 *	same under the two -- which is why the boot check exists and why the
 *	number is not derived anywhere but there.
 */
#define U_FPSAVE	2676

#endif
