#
# i386 assembler Makefile — fully independent, no Tahoe dependencies
#
DESTDIR=
DFLAGS= -DAS
CFLAGS= -O ${DFLAGS}

#
#	asjxxx.o and floattab.o used to be here.  Neither was referenced by
#	anything: the branch work (initijxxx/jxxxfix, called from asmain) lives
#	in stubs.c, and the float packing is asparse.c's, which now writes the
#	IEEE bytes as_atof() produced.  Both files read as live -- one had a
#	"TODO: stubbed out" header describing exactly the job people would
#	assume it was doing -- and neither was doing anything at all.  Gone,
#	so the next reader is not misled.  chkas is what proves the float path.
#
OBJS= aspseudo.o bignum.o natof.o assizetab.o \
      stubs.o asscan1.o asscan2.o asscan3.o asscan4.o \
      asexpr.o asio.o asmain.o asparse.o assyms.o

all: as

as: astoks.h instrs.as ${OBJS}
	${CC} -o $@ ${OBJS}

# Generated files
astoks.h: astoks.H astokfix.awk
	awk -f astokfix.awk astoks.H > astoks.h

instrs.as: instrs
	(echo "FLAVOR AS"; cat instrs) | awk -f instrs > instrs.as

# MD compilation
#
# ascode.c used to be here: a 600-line i386 encoder written for the port and
# then superseded by stubs.c, which reimplements all of it.  Only one function
# in it was ever called -- outab(), the function form of the outb macro --
# and that now lives in asio.c where the other output primitives are.  Two
# encoders in one tree is how the .byte/.quad byte-order bugs survived: the
# fixes went into stubs.c and the abandoned copy kept the big-endian offsets.

aspseudo.o: aspseudo.c as.h instrs.as
	${CC} ${CFLAGS} -c aspseudo.c

bignum.o: bignum.c as.h asnumber.h
	${CC} ${CFLAGS} -c bignum.c

natof.o: natof.c as.h
	${CC} ${CFLAGS} -c natof.c


assizetab.o: assizetab.c as.h
	${CC} ${CFLAGS} -c assizetab.c

stubs.o: stubs.c as.h
	${CC} ${CFLAGS} -c stubs.c

# MI compilation
asscan1.o: asscan1.c as.h asscan.h asscanl.h
	${CC} ${CFLAGS} -c asscan1.c

asscan2.o: asscan2.c as.h asscan.h asscanl.h
	${CC} ${CFLAGS} -c asscan2.c

asscan3.o: asscan3.c as.h asscan.h asscanl.h
	${CC} ${CFLAGS} -c asscan3.c

asscan4.o: asscan4.c as.h asscan.h asscanl.h
	${CC} ${CFLAGS} -c asscan4.c

asexpr.o: asexpr.c as.h asexpr.h
	${CC} ${CFLAGS} -c asexpr.c

asio.o: asio.c as.h
	${CC} ${CFLAGS} -c asio.c

asmain.o: asmain.c as.h assyms.h asscan.h asexpr.h
	${CC} ${CFLAGS} -c asmain.c

asparse.o: asparse.c as.h asscan.h assyms.h asexpr.h
	${CC} ${CFLAGS} -c asparse.c

assyms.o: assyms.c as.h asscan.h assyms.h
	${CC} ${CFLAGS} -c assyms.c

#	SRCS for mkdep.  The release's as.vax Makefile has the same pair
#	(`depend: astoks.h instrs.as FRC' + `mkdep ${CFLAGS} ${SRCS}'); this
#	Makefile had no depend target at all, so bin/Makefile's depend loop
#	stopped at `cd as.i386; make depend' with
#	"Make: Don't know how to make depend. Stop." -- the first failure
#	after mkdep was installed (nc43).
SRCS= aspseudo.c bignum.c natof.c assizetab.c stubs.c \
	asscan1.c asscan2.c asscan3.c asscan4.c asexpr.c \
	asio.c asmain.c asparse.c assyms.c

depend: astoks.h instrs.as FRC
	mkdep ${CFLAGS} ${SRCS}

clean:
	rm -f *.o as instrs.as astoks.h

install:
	install -s -o bin -g bin -m 755 as ${DESTDIR}/bin/as

FRC:
