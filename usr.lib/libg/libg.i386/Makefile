#
# Copyright (c) 1987 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.3	(Berkeley)	6/19/87
#
# libg on the i386.
#
# dbxxx.s carries C comments, so it goes through cpp before the assembler --
# the same two-stage shape the VAX's Makefile gets for free by shipping plain
# assembly, and the one dbx's own Makefile uses in its .s.o rule.
#
CFLAGS=	-O
AS=	as
SRCS=	dbxxx.s
OBJS=	dbxxx.o

all: libg.a

#
# The archive is made with ar rather than by letting the assembler write a
# file called libg.a.  The VAX's Makefile does `as dbxxx.s -o libg.a', which
# produces an OBJECT named *.a; that happened to link because some historic
# ld opened a non-archive and treated it as one object, and it is not a
# property worth inheriting silently.  chkar in the gate proves ar and ranlib
# work on this machine.
#
libg.a: ${OBJS}
	ar rv libg.a ${OBJS}
	ranlib libg.a

dbxxx.o: dbxxx.s
	/lib/cpp dbxxx.s | ${AS} -o dbxxx.o -

clean: FRC
	rm -f ${OBJS} libg.a core

depend: FRC
	mkdep ${CFLAGS} ${SRCS}

install: FRC
	install -o bin -g bin -m 644 libg.a ${DESTDIR}/usr/lib/libg.a

lint: FRC

FRC:
