/*	head.h -- adb's globals, for this port	*/

ADDR	maxoff;
ADDR	localval;

struct	nlist *symtab, *esymtab;
struct	nlist *cursym;
struct	nlist *lookup();

struct	exec filhdr;

L_INT	var[36];

int	xargc;

MAP	txtmap;
MAP	datmap;
INT	wtflag;
INT	fcor;
INT	fsym;
L_INT	maxfile;
L_INT	maxstor;
INT	signo;

/*
 *	The u area, as read from the core file.  Upstream declares a union
 *	with a `char UU[ctob(UPAGES)]' arm because the VAX u area is a fixed
 *	16-page block.  Here the core's first object is one struct user, which
 *	is exactly what adb needs: the register block, the signal state, the
 *	command name.
 */
struct	user u;

char	*corfil, *symfil;
