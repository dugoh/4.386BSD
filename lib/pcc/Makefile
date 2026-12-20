#
#	Makefile for lib/pcc -- the compiler, from lib/.
#
#	The release's file is
#
#		all:	FRC
#			cd pcc.${MACHINE}; make ${MFLAGS}
#
#	and every target is a `cd pcc.${MACHINE}'.  There is one machine
#	here, so this names it rather than reading ${MACHINE}: a build that
#	depends on an environment variable being set fails as "no such
#	directory pcc." -- which reads as a broken tree rather than as a
#	missing variable.  Setting MACHINE still overrides, for anyone who
#	wants to point it somewhere else.
#
MACHINE=	i386
DESTDIR=

#
#	`all' IS THE C COMPILER ONLY -- ccom -- AND NOT WHAT pcc.i386's OWN
#	`all' SAYS.
#
#	pcc.i386/Makefile has `all: ccom f1', and f1 is the f77 and pc code
#	generator.  It links fort.o and seven f* objects against ${LIBS},
#	and the f77 driver it feeds (usr.bin/f77/f77.i386/f77/drivedefs.h)
#	adds -lF77 -lI77 -lm.  Neither libF77 nor libI77 is in this tree
#	yet, so `make all' there fails on the missing libraries -- and it
#	fails AFTER building ccom, which is why buildlib2 names ccom
#	explicitly and always has.
#
#	So this target builds the compiler the release's `build' needs, and
#	f1 waits until the Fortran runtime is in the tree.  That is a gap
#	with a name, not a file that quietly is not there.
#
#
#	CC, AS AND LD ARE FORWARDED, and the release's file does not do that.
#	Its recipes are `make ${MFLAGS}' and nothing else, so a sub-make
#	inherits the command line only if the make in use propagates it --
#	and measured, here it did not: the pcc log read `cc -c -O -DONEPASS'
#	with no -B/usr/x86/ anywhere, so ccom was built by whatever `cc' the
#	PATH happened to hold rather than by the driver the caller named.
#	That is the silent-wrong-tool failure this port has been bitten by
#	before.  Naming them explicitly costs one line per target.
#
all:	FRC
	cd pcc.${MACHINE}; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" ccom

clean: FRC
	cd pcc.${MACHINE}; make ${MFLAGS} clean

depend: FRC
	cd pcc.${MACHINE}; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" depend

install: FRC
	cd pcc.${MACHINE}; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" DESTDIR=${DESTDIR} install

tags: FRC
	cd pcc.${MACHINE}; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" tags

FRC:
