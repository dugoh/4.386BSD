#
# Copyright (c) 1987 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	1.23	(Berkeley)	12/1/87
#
# i386 port: built by the port's cc, one plain archive, no profiled pass.
# The sources are the release's plus VWRITEF (4.4BSD-Lite's formatted-write
# entry point, which the portable px calls) and CTTOTA (in CTTOT.c).
#
CFLAGS= -I.
OBJS= \
	ACTFILE.o ADDT.o ARGV.o ASRT.o ASRTS.o ATAN.o BUFF.o CARD.o \
	CASERNG.o CHR.o CLCK.o COS.o CTTOT.o DATE.o DEFNAME.o \
	DFDISPOSE.o DISPOSE.o EXCEPT.o EXP.o EXPO.o FCALL.o FLUSH.o \
	FNIL.o FRTN.o FSAV.o GET.o HALT.o IN.o INCT.o LINO.o LLIMIT.o \
	LN.o MAX.o MULT.o NAM.o NEW.o NIL.o PACK.o PAGE.o PRED.o \
	PUT.o RANDOM.o RANG4.o READ4.o READ8.o READC.o READE.o \
	READLN.o RELEQ.o RELNE.o RELSGE.o RELSGT.o RELSLE.o RELSLT.o \
	RELTGE.o RELTGT.o RELTLE.o RELTLT.o REMOVE.o RESET.o \
	REWRITE.o ROUND.o RSNG4.o SCLCK.o SEED.o SIN.o SQRT.o STLIM.o \
	SUBSC.o SUBSCZ.o SUBT.o SUCC.o TEOF.o TEOLN.o TIME.o TRUNC.o \
	UNIT.o UNPACK.o VWRITEF.o WRITEC.o WRITEF.o WRITES.o WRITLN.o \
	ERROR.o GETNAME.o IOSYNC.o PCEXIT.o PCLOSE.o PCSTART.o \
	PFCLOSE.o PERROR.o PFLUSH.o PMFLUSH.o UNSYNC.o blkclr.o \
	blkcpy.o APPEND.o SEEK.o TELL.o

all: libpc.a

libpc.a: ${OBJS}
	rm -f libpc.a
	ar cr libpc.a ${OBJS}
	ranlib libpc.a

.c.o:
	${CC} ${CFLAGS} -c $*.c

clean: FRC
	rm -f ${OBJS} libpc.a core

# -c on every install: 4.3BSD install MOVES by default, which would take
# the archive out of the source tree before px is linked during the
# pascal install.  The makefile comments stay above the rule lines -- a
# comment inside a recipe is executed as a command by this make.
install: libpc.a
	install -c -m 644 libpc.a ${DESTDIR}/usr/lib/libpc.a

FRC:
