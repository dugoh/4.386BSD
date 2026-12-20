#
# Copyright (c) 1980 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.5 (Berkeley) 1/3/88
#
# i386 port: the 4.3BSD px was assembled through ${MACHINE}.sed, /lib/c2
# and /usr/lib/pc2, which exist to put the interpreter stack on the VAX
# hardware stack.  None of that has an i386 counterpart; the 4.4BSD-Lite
# interpreter this tree carries instead keeps the stack in its own array
# (machdep.h), so the build is plain C.  The generated tables are produced
# by the HOST compiler: /bin/cc is the VAX's cc in the cross build and the
# port's own cc on the i386.
#
DESTDIR =
BINDIR = /usr/ucb
LIBDIR = /usr/lib
SRCDIR = ../src
LIBPCDIR = ../../../usr.lib/libpc
HOSTCC = /bin/cc
CFLAGS = -I. -I${SRCDIR} -I${LIBPCDIR}
LIBM = -lm
RM = rm -f

PXSRC =	int.c interp.c utilities.c
PXOBJ =	int.o interp.o utilities.o
PXHDR =	vars.h machdep.h

.c.o:
	${CC} ${CFLAGS} -c $*.c

all: px

px: Version.c ${PXOBJ}
	${CC} ${CFLAGS} -o px Version.c ${PXOBJ} ${LIBPCDIR}/libpc.a ${LIBM}

Version.c: version.c
	${HOSTCC} ${CFLAGS} -o version version.c
	./version >Version.c
	${RM} version

h02opcs.h: ${SRCDIR}/OPnames.h ${SRCDIR}/opc.c
	${HOSTCC} ${CFLAGS} ${SRCDIR}/opc.c -o opc
	./opc >h02opcs.h
	${RM} opc

${PXOBJ}: h02opcs.h
interp.o: machdep.h vars.h
int.o: vars.h

install: px
	install -c -s -m 755 px ${DESTDIR}/usr/ucb/px

#	Version.c IS NOT REMOVED.  The release's own clean does not remove it
#	either: it is a shipped file (29 bytes, `long createtime = ...;`), and
#	the rule that regenerates it runs `./version >Version.c` where version.c's
#	main() falls off the end after printf -- the exit status is printf's
#	character count (30), so make stops with `*** Exit 30`.  Measured on
#	the installed disk: a clean that removed Version.c made `make build`
#	hit exactly that in ucb/pascal/px.
clean:
	${RM} *.o *.s px version opc opc.c h02opcs.h core

sources:
	@echo "px sources are in ${SRCDIR} and ${LIBPCDIR}"

depend: FRC
	@echo "depend: fixed includes are listed in this Makefile"
FRC:
