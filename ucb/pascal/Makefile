#
# Copyright (c) 1980 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.4 (Berkeley) 10/27/87
#
# i386 port: pi, px, pxp and the two utilities that do not need the pcc
# inline pass (px_header and pmerge).  libpc is under usr.lib and is built
# here too so that px links against the same objects the distribution
# installs; the release's pc0 and pdx are not yet ported.
#
DESTDIR=
LIBPCDIR= ../../usr.lib/libpc
SUBDIR=	pi px pxp utilities

all: FRC
	(cd ${LIBPCDIR}; make ${MFLAGS}) || exit 1
	for i in ${SUBDIR}; do \
		(cd $$i; make ${MFLAGS}) || exit 1; \
	done

install: FRC
	(cd ${LIBPCDIR}; make ${MFLAGS} DESTDIR=${DESTDIR} install) || exit 1
	for i in ${SUBDIR}; do \
		(cd $$i; make ${MFLAGS} DESTDIR=${DESTDIR} install) || exit 1; \
	done

clean: FRC
	(cd ${LIBPCDIR}; make ${MFLAGS} clean)
	for i in ${SUBDIR}; do (cd $$i; make ${MFLAGS} clean); done

depend: FRC
	for i in ${SUBDIR}; do (cd $$i; make ${MFLAGS} depend); done

FRC:
