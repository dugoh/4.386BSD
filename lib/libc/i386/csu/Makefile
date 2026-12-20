#
# Makefile for lib/libc/i386/csu -- the C run-time startup code.
#
# Modelled on the release's tahoe/csu/Makefile, which is the file this one
# has to be substitutable for: lib/libc/Makefile builds
#
#	cd ${MACHINE}/csu; make ${MFLAGS} DEFS=${DEFS} link
#	cd ${MACHINE}/csu; make DESTDIR=... install
#
# with ${MACHINE} = i386.
#
# WHAT IS HERE, AND THE PROFILING RUNTIME.
#
#	crt0.o		the entry point the kernel execs first, which sets up
#			_environ and calls main.
#	mon.o, gmon.o	the two profiling runtimes: mon.c is `prof' (-p),
#			gmon.c is `gprof' (-pg).  Both are plain C for this
#			port; the compiler emits the mcount call (see
#			code.c's proflg block and gmon.c's header), and
#			SYS.h's PROF entry does the same in the assembly
#			stubs.  mon.c and gmon.c read selfpc/frompc from the
#			stack laid out by that call -- no asm().
#	moncrt0.o	the shared startup: crt0 with monstartup() before
#			main and monitor(0) on exit.  Linked relocatably with
#			each runtime to make the two entry objects.
#	mcrt0.o		moncrt0.o + mon.o   -> /lib/mcrt0.o    (-p)
#	gcrt0.o		moncrt0.o + gmon.o  -> /usr/lib/gcrt0.o (-pg)
#
#	The release's five installed objects, and moncrt0.o -- the
#	intermediate both mcrt0.o and gcrt0.o are linked from.  It stays in
#	the directory as the release's does, and is listed in OBJS so the
#	machine-object count in runner.sh (mwant) and this file agree.
#
# DIFFERENCES FROM tahoe/csu/Makefile, and why.
#
#	1. ${LD}, not bare `ld`, in the relocatable links.  A cross build
#	   must use the LD that matched the assembler; a bare `ld' there is
#	   the VAX linker holding i386 objects.
#
#	2. No -O.  There is no optimiser pass on this machine and the driver
#	   says so, once per invocation.
#
#	3. install uses -c: 4.3BSD's install MOVES by default, and the first
#	   install would remove the object before the next line or the next
#	   `make' wanted it.  (The release's crt0-only install had the same
#	   latent fault and never showed it because there was one file.)
#
DEFS=	-DLIBC_SCCS
CFLAGS=	${DEFS}
AS=	as
LD=	ld

ASRCS=	crt0.s moncrt0.s
OBJS=	crt0.o moncrt0.o mcrt0.o gcrt0.o mon.o gmon.o
TAGSFILE=tags

.s.o:
	/lib/cpp -E ${DEFS} $*.s | ${AS} -o $*.o -
	@-${LD} -x -r $*.o
	@mv a.out $*.o

all link: ${OBJS}

install:
	install -c -o bin -g bin -m 444 crt0.o ${DESTDIR}/lib/crt0.o
	install -c -o bin -g bin -m 444 mcrt0.o ${DESTDIR}/lib/mcrt0.o
	install -c -o bin -g bin -m 444 gcrt0.o ${DESTDIR}/usr/lib/gcrt0.o

clean:
	rm -f *.o a.out core ${TAGSFILE}

tags:
	(P=`pwd`; \
	egrep "^ENTRY(.*)|^SYSCALL(.*)" ${ASRCS} | /bin/sed \
"s;\([^:]*\):\([^(]*\)(\([^, )]*\)\(.*\);\3 $$P/\1 /^\2(\3\4$$/;" \
		>> ${TAGSFILE})

depend:
	@echo "i386/csu: no mkdep on this machine; crt0.s has no includes"

#
#	EXPLICIT .s RULES ALONGSIDE THE SUFFIX RULE.
#
#	The `.s.o' suffix rule above is the release's shape and it works when
#	make finds it.  Measured on the guest, inside a recursive build, it
#	was not applied: ldexp.c and modf.c compiled, abs.s bcopy.s and
#	setjmp.s did not, make said nothing about them, and the failure
#	surfaced four steps later as `ln: abs.o: No such file or directory'.
#	Whether that is the suffix list, the recursion or something else in
#	4.3BSD make was not established, and a rule whose application is
#	uncertain is not a rule.
#
#	So each `.s' object the archive needs is named with its own rule.
#	It duplicates the suffix rule's body deliberately: the suffix rule
#	stays so a plain `make foo.o' still works, and the explicit rules
#	guarantee that the objects libc.a actually requires get built no
#	matter how make resolves suffixes.
#
crt0.o: crt0.s
	/lib/cpp -E ${DEFS} $*.s | ${AS} -o $*.o -

moncrt0.o: moncrt0.s
	/lib/cpp -E ${DEFS} $*.s | ${AS} -o $*.o -

mon.o: mon.c
	${CC} ${CFLAGS} -c mon.c

gmon.o: gmon.c
	${CC} ${CFLAGS} -c gmon.c

mcrt0.o: moncrt0.o mon.o
	rm -f mcrt0.o
	${LD} -x -r -o mcrt0.o moncrt0.o mon.o

gcrt0.o: moncrt0.o gmon.o
	rm -f gcrt0.o
	${LD} -x -r -o gcrt0.o moncrt0.o gmon.o
