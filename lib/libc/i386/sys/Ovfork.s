/*
 * vfork.  4.3BSD numbers this 66 and keeps the number alive with a
 * local .set, since the header calls it old; same here.
 *
 * The VAX version is intricate -- it does its ret before the chmk and
 * returns by jumping through a saved frame pointer, because the kernel
 * reports "am I the child" in r1 and only one process can pop that
 * stack.  None of that is needed on i386: fork and vfork put the pid in
 * %eax and 0 in the child, so the plain call is the whole story.
 */
#include "SYS.h"

#define	SYS_vfork	66

SYSCALL(vfork)
	ret
