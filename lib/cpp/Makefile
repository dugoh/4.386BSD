#
# Makefile for usr/src/lib/cpp -- the C preprocessor.
#
# The release's version is
#
#	SRCS=	cpp.c cpy.c rodata.c
#	OBJS=	cpp.o cpy.o rodata.o
#	cpp:	${OBJS} ${LIBC}
#		${CC} -o $@ ${CFLAGS} ${OBJS}
#
# with a yacc step for cpy.c and a third object, rodata.o, compiled with
# `cc -R' from a rodata.c that the release does not ship.  This port has no
# such file and no such split: `-R' here asks the assembler to keep
# read-only data in the data segment, and nothing generates a rodata.c for
# the next command to compile.  So the object is left out, and cpp is two
# objects rather than three.
#
# What IS kept is the shape that matters: yacc generates cpy.c, and cpy.c
# #includes yylex.c itself, so the lexer needs no separate rule.
#
DEFS=	-Dunix=1 -DFLEXNAMES
CFLAGS=	${DEFS}
AS=	as
LD=	ld

SRCS=	cpp.c cpy.y
OBJS=	cpp.o cpy.o
TAGSFILE=tags

all: cpp

#
#	THE INCLUDE PATHS ARE EXPLICIT.  cpp.c does `# include "sys/param.h"'
#	and "stdio.h" with quotes, which cpp resolves against the including
#	file's directory first -- so from lib/cpp it would look for
#	lib/cpp/sys/param.h and fail.  The two -I paths put the real trees
#	first at the front of the list.
#
.c.o:
	${CC} -I/usr/include -I/usr/src/sys/h ${CFLAGS} -c $<

cpy.c:
	@rm -f cpy.c
	yacc cpy.y
	mv y.tab.c cpy.c

cpy.o: cpy.c yylex.c
	${CC} -I/usr/include -I/usr/src/sys/h ${CFLAGS} -c cpy.c

#
#	THE LINK NAMES THE LIBRARY, because this port's cc appends an
#	absolute /usr/lib/libc.a.  On the machine being rebuilt that is the
#	library just installed, which is the right one; in a staging tree it
#	would be the running machine's.  See usr/src/Makefile.
#
cpp: ${OBJS}
	${CC} ${LDFLAGS} -o cpp ${OBJS} ${LIBS}

install: cpp
	install -s -o bin -g bin -m 755 cpp ${DESTDIR}/lib/cpp

clean:
	rm -f ${OBJS} cpp core cpy.c y.tab.c ${TAGSFILE}

depend:
	@echo "lib/cpp: no mkdep on this machine"

tags:
	@echo "lib/cpp: generated TAGS is not built on this machine"
