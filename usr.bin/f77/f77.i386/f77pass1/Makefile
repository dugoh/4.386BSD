#
# Copyright (c) 1987 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.4	(Berkeley)	6/18/87
#
#
#	HERE IS THE MACHINE THE COMPILER RUNS ON, AND IT IS I386.
#
#	HERE=VAX/I386 was the CROSS pairing: a VAX-hosted f77 producing
#	i386 code.  That was right while this compiler was being brought up
#	under the VAX toolchain.  It is wrong for a NATIVE build, and the
#	rest of this port already says so -- f77/f77/Makefile, in this same
#	directory tree, carries
#
#		-DHERE=I386 -DTARGET=I386
#
#	and the release's own variants agree with themselves: f77.vax has
#	HERE=VAX TARGET=VAX and f77.tahoe has HERE=TAHOE TARGET=TAHOE.
#	This file was the one left behind.
#
#	WHAT HERE=VAX ACTUALLY DID.  Fourteen `#if HERE == VAX' sites
#	selected VAX code, and two of them were not cosmetic:
#
#	  expr.c	#define setfpe()  ;asm("bispsw $0x60")
#		-- a VAX instruction in an i386 object, so the assembler
#		answered '"bispsw" is not followed by a : for a label
#		definition' four times and f77's whole directory failed.
#		(`#ifndef setfpe' already supplies an empty one for non-VAX.)
#
#	  conv.c	the constant-fold LIMITS, as VAX D-float bit patterns:
#			dmaxword {0xfeff47ff,0xffffffff} and five more.  Read as
#			IEEE 754 doubles on this machine, ALL SIX ARE NaN, so
#			every `x.d >= *minp && x.d <= *maxp' test is false and
#			the bounds the port wrote in the #else branch -- 32767,
#			-32768, 2147483647, 3.4028234663852886e38 -- were
#			never used.
#
#	Those #else branches are the port's own work: conv.c carries a long
#	comment there explaining the IEEE tables and why the VAX reserved-
#	operand test does not apply.  They have simply never been compiled.
#
CFLAGS=	-O -DHERE=I386 -DTARGET=I386 -DFAMILY=PCC \
	-DUCBPASS2 -DNAMELIST -I../include
LIBC=	/lib/libc.a
SRCS=	bb.c conv.c data.c equiv.c error.c exec.c expr.c fmt.c gram.c init.c \
	intr.c io.c lex.c main.c misc.c optcse.c optim.c optloop.c paramset.c \
	proc.c put.c putpcc.c regalloc.c setfmt.c stab.c i386.c i386x.c
OBJS=	bb.o conv.o data.o equiv.o error.o exec.o expr.o fmt.o gram.o init.o \
	intr.o io.o lex.o main.o misc.o optcse.o optim.o optloop.o paramset.o \
	proc.o put.o putpcc.o regalloc.o setfmt.o stab.o i386.o i386x.o

all: f77pass1

f77pass1: ${OBJS} ${LIBC}
	${CC} -o $@ ${CFLAGS} ${OBJS}

gram.c:	gram.head gram.dcl gram.expr gram.exec gram.io tokdefs.h
	( sed <tokdefs.h "s/#define/%token/"; \
		cat gram.head gram.dcl gram.expr gram.exec gram.io ) >gram.in
	${YACC} gram.in
	mv y.tab.c gram.c

gram.head: defs.h data.h

tokdefs.h: tokens
	grep -n . <tokens | sed "s/\([^:]*\):\(.*\)/#define \2 \1/" >tokdefs.h

clean: FRC
	rm -f ${OBJS} core f77pass1 gram.c gram.in

depend: ${SRCS} FRC
	mkdep ${CFLAGS} ${SRCS}

install: FRC
	install -s -o bin -g bin -m 755 f77pass1 ${DESTDIR}/usr/lib/f77pass1

lint: ${SRCS} FRC
	lint ${CFLAGS} ${SRCS}

tags: ${SRCS} FRC
	ctags ${SRCS}

FRC:

# DO NOT DELETE THIS LINE -- mkdep uses it.
# DO NOT PUT ANYTHING AFTER THIS LINE, IT WILL GO AWAY.

bb.o: bb.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
bb.o: ../include/defines.h ../include/machdefs.h optim.h
conv.o: conv.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
conv.o: ../include/defines.h ../include/machdefs.h conv.h
data.o: data.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
data.o: ../include/defines.h ../include/machdefs.h data.h
equiv.o: equiv.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
equiv.o: ../include/defines.h ../include/machdefs.h /usr/include/a.out.h
equiv.o: /usr/include/sys/exec.h /usr/include/stab.h
error.o: error.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
error.o: ../include/defines.h ../include/machdefs.h
exec.o: exec.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
exec.o: ../include/defines.h ../include/machdefs.h optim.h
expr.o: expr.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
expr.o: ../include/defines.h ../include/machdefs.h /usr/include/signal.h
expr.o: /usr/include/machine/trap.h /usr/include/setjmp.h
fmt.o: fmt.c format.h
gram.o: gram.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
gram.o: ../include/defines.h ../include/machdefs.h data.h /usr/include/a.out.h
gram.o: /usr/include/sys/exec.h /usr/include/stab.h
init.o: init.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
init.o: ../include/defines.h ../include/machdefs.h io.h /usr/include/sys/file.h
intr.o: intr.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
intr.o: ../include/defines.h ../include/machdefs.h
io.o: io.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
io.o: ../include/defines.h ../include/machdefs.h io.h
lex.o: lex.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
lex.o: ../include/defines.h ../include/machdefs.h tokdefs.h
main.o: main.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
main.o: ../include/defines.h ../include/machdefs.h /usr/include/signal.h
main.o: /usr/include/machine/trap.h /usr/include/a.out.h
main.o: /usr/include/sys/exec.h /usr/include/stab.h
misc.o: misc.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
misc.o: ../include/defines.h ../include/machdefs.h
optcse.o: optcse.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
optcse.o: ../include/defines.h ../include/machdefs.h optim.h
optim.o: optim.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
optim.o: ../include/defines.h ../include/machdefs.h optim.h
optloop.o: optloop.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
optloop.o: ../include/defines.h ../include/machdefs.h optim.h
paramset.o: paramset.c defs.h /usr/include/stdio.h /usr/include/ctype.h
paramset.o: ftypes.h ../include/defines.h ../include/machdefs.h data.h
proc.o: proc.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
proc.o: ../include/defines.h ../include/machdefs.h /usr/include/a.out.h
proc.o: /usr/include/sys/exec.h /usr/include/stab.h
put.o: put.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
put.o: ../include/defines.h ../include/machdefs.h /usr/include/pcc.h
putpcc.o: putpcc.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
putpcc.o: ../include/defines.h ../include/machdefs.h /usr/include/pcc.h
regalloc.o: regalloc.c defs.h /usr/include/stdio.h /usr/include/ctype.h
regalloc.o: ftypes.h ../include/defines.h ../include/machdefs.h optim.h
setfmt.o: setfmt.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
setfmt.o: ../include/defines.h ../include/machdefs.h format.h
stab.o: stab.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
stab.o: ../include/defines.h ../include/machdefs.h /usr/include/sys/types.h
stab.o: /usr/include/a.out.h /usr/include/sys/exec.h /usr/include/stab.h
i386.o: i386.c defs.h /usr/include/stdio.h /usr/include/ctype.h ftypes.h
vax.o: ../include/defines.h ../include/machdefs.h /usr/include/a.out.h
vax.o: /usr/include/sys/exec.h /usr/include/stab.h /usr/include/pcc.h
i386x.o: i386x.c /usr/include/stdio.h ../include/defines.h ../include/machdefs.h

# IF YOU PUT ANYTHING HERE IT WILL GO AWAY
