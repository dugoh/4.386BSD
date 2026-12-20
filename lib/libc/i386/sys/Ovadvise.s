/*
 * The O prefix is 4.3BSD's: this is the obsolete entry kept for
 * compatibility with programs built before vadvise stopped being a
 * system call.  4.3BSD keeps the number alive on the VAX with a local
 * define, which is what this is.
 */
#include "SYS.h"

#define	SYS_vadvise	72

SYSCALL(vadvise)
	ret
