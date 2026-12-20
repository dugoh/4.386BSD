#
# Copyright (c) 1980 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.6 (Berkeley) 10/26/87
#
# i386 port: px_header and pmerge are built; the native Pascal compiler
# (pc, pc2, pc3, pix, pxref, pcexterns) needs the pcc inline pass or the
# pdx debugger and is not buildable on this port.  px_header is linked
# OMAGIC at USER_VA by -N, and installed padded to HEADER_BYTES (the same
# constant pi reads from objfmt.h).
#
INSTALL = ${DESTDIR}/usr/ucb
INSTALLIB = ${DESTDIR}/usr/lib
SRCDIR = ../src
HOSTCC = /bin/cc
RM = rm -f
CFLAGS = -I${SRCDIR}
HEADER_BYTES = 16384

all: px_header pmerge

px_header: px_header.c config.o ${SRCDIR}/objfmt.h
	${CC} ${CFLAGS} -o px_header px_header.c config.o -N
	strip px_header

config.o: config.c
	${CC} ${CFLAGS} -c config.c

pmerge: pmerge.c
	${CC} ${CFLAGS} -o pmerge pmerge.c

install: all
	dd if=px_header of=temp bs=${HEADER_BYTES} conv=sync
	install -c -m 644 temp ${INSTALLIB}/px_header
	${RM} temp
	install -c -s -m 755 pmerge ${INSTALL}/pmerge
	install -c -m 644 how_pi ${INSTALLIB}/how_pi
	install -c -m 644 how_pxp ${INSTALLIB}/how_pxp

clean:
	${RM} px_header pmerge config.o temp temp.1 *.o core

depend: FRC
	@echo "depend: px_header/pmerge include paths are fixed"
FRC:
