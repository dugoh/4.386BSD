/*
 * i386 fork — child returns 0, parent returns child pid.
 */
#include "SYS.h"

SYSCALL(fork)
	/* On i386: child gets 0 in %eax, parent gets pid. */
	/* No need to check r1 like Tahoe — %eax is already correct. */
	ret
