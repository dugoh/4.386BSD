/*
 * truss.h -- shared declarations for truss(1).
 *
 *	The system-call table itself lives in systab.c, which is GENERATED
 *	from the kernel's own sysent[] and syscall.h (see tools/trussgen.py).
 *	Keeping it generated is what makes truss describe the machine it is
 *	running on rather than the machine somebody remembered.
 */

struct systab {
	int	num;		/* the syscall number */
	int	nargs;		/* how many argument words it takes */
	char	*name;		/* "SYS_read" and friends, or "" if unnamed */
};

extern struct systab systab[];
extern int nsystab;
