/*
 * _exit.s -- terminate the process.
 *
 * PSEUDO, not SYSCALL: there is no error return to check, because the
 * call does not return.  This matches the VAX stub, which is
 *
 *     PSEUDO(_exit,exit)
 *
 * and stops there for the same reason.
 */

#include "SYS.h"

PSEUDO(_exit,exit)
			# _exit(status)
