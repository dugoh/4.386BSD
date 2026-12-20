#
# Makefile for lib/libc/gen/gen.i386 -- the machine routines for the i386.
#
# Modelled on the release's gen/gen.vax/Makefile, which is the file this one
# has to be substitutable for: lib/libc/Makefile builds
#
#	cd gen/gen.${MACHINE}; make ${MFLAGS} DEFS=${DEFS} link
#
# and `${MACHINE}` is `i386`, so this directory is what upstream's rule
# reaches.  The targets, the object names and the `link` contract are the
# release's; the differences are listed below and each one is a fact about
# this machine or this compiler, not a preference.
#
# WHY THESE FIVE AND NOT gen.vax's TWENTY-SEVEN.
#
#	Most of gen.vax's 27 routines are assembly because the VAX has the
#	instruction -- movc3 does bcopy, cmpc3 does bcmp, the string
#	instructions do strcpy/strcat/strcmp/strlen, ashq and the divide
#	instructions do the arithmetic.  On the i386 those are ordinary C, and
#	the port builds them from libc/portable/, unmodified from the release.
#	A machine directory holding a C file that is byte-identical to the
#	portable one would be two copies to drift apart.
#
#	What is left is what the machine really must contribute:
#
#	  abs.s		a call, not a macro, because ps(1) calls it
#	  alloca.s	the caller's frame, which C cannot reach
#	  bcopy.s		rep movsb, with the overlap rule movc3 gave for free
#	  setjmp.s		the register set is the machine's; also `_setjmp'
#	  ldexp.c		exponent assembly is arithmetic, not an instruction
#	  modf.c		likewise
#	  fabs.c	sign-clearing is a bit mask, and it is C rather than
#			.s so the mask can be tested on the host; see the
#			file's header.
#
#	gen.vax also has nargs.s (a VAX calling-convention concern with no
#	i386 meaning), udiv.s and urem.s (i386 has divl).  None of the three
#	is needed, and a file that cannot be called is worse than no file.
#
# DIFFERENCES FROM gen.vax/Makefile, and why.
#
#	1. No -O anywhere.  This compiler has no optimiser pass; the driver
#	   accepts -O, prints "cc: warning: -O has no effect" once per
#	   invocation and clears it (bin/cc.c).  On a 121-stub build that
#	   is 121 identical warnings for a flag that changed nothing.
#
#	2. ${LD}, not bare `ld`.  The relocatable link that strips the symbol
#	   table has to be the LD THAT MATCHED THE ASSEMBLER.  Upstream can
#	   say `ld' because it is building natively; this tree is normally
#	   built by a cross driver, where a bare `ld' is the VAX linker and
#	   would be handed i386 objects.  With ${LD} the cross build passes
#	   LD=/usr/x86/ld and the native build gets the default.
#
#	3. `dirs` creates profiled/.  Upstream ships gen/gen.vax/profiled/ as
#	   an empty directory (it holds only a .MAP artifact), and git does
#	   not keep empty directories.  A rule that assumes it exists would
#	   fail on a fresh clone in a way that looks like a linker bug.
#
DEFS=	-DLIBC_SCCS

#
#	-I points at i386/sys for SYS.h, which abs.s, bcopy.s and setjmp.s
#	all include.  The path is relative to THIS directory because make
#	runs here: gen/gen.i386 -> ../../i386/sys.
#
INC=	-I../../i386/sys
FLAGS=	${INC} ${DEFS}
CFLAGS=	${FLAGS}
AS=	as
LD=	ld

SRCS=	abs.s alloca.s bcopy.s fabs.c ldexp.c modf.c setjmp.s
OBJS=	abs.o alloca.o bcopy.o fabs.o ldexp.o modf.o setjmp.o
TAGSFILE=tags

#
#	The assembly is preprocessed, which is not optional: SYS.h is where
#	ENTRY() lives, and without cpp the assembler would see the literal
#	word ENTRY.
#
#	`${AS}' is `as -' by default.  make's own default for a non-VAX,
#	non-Tahoe machine is exactly that (bin/make/files.c: "AS=as -"),
#	because these rules feed the assembler a pipe rather than a file.
#	An assembler reading stdin needs the dash; without it `as -o x.o'
#	with no file operand waits for the terminal.
#
#
#	`-@mkdir profiled', AND BOTH HALVES ARE LOAD BEARING.
#
#	4.3BSD's mkdir takes no options at all -- bin/mkdir.c is
#	`mkdir(dir, 0777)' in a loop -- so `mkdir -p dir' tries to create a
#	directory literally called "-p" and then fails on the real one with
#	"File exists".  Upstream never met this because it ships profiled/ as
#	a real, if empty, directory; git keeps none.
#
#	The `-' prefix is make's own "ignore this command's exit status"
#	(doname.c: "for(s = string; *s=='-' || *s=='@'; ++s)").  It is the
#	release's mechanism and it works regardless of what userland is on
#	PATH.
#
#	The first version wrote `[ -d profiled ] || mkdir profiled' instead,
#	which needs an external `[' program.  On a medium without one that
#	fails as `[: not found', the `||' then runs mkdir, mkdir says "File
#	exists" and exits 1, and make stops the build with "*** Exit 1"
#	after printing nothing at all -- a silent failure whose only symptom
#	was a build that did not happen.  Depending on a test(1) this tree
#	does not install, to decide whether to create a directory, was the
#	mistake.
#
.s.o:
	-@mkdir profiled
	/lib/cpp -E ${FLAGS} -DPROF $*.s | ${AS} -o profiled/$*.o -
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
	@-${LD} -x -r $*.o
	@mv a.out $*.o

.c.o:
	${CC} ${CFLAGS} -c $<

dirs:
	-@mkdir ../../library
	-@mkdir profiled

all: dirs ${OBJS}

profiled: dirs
	-@mkdir profiled
	@for f in ${SRCS}; do \
		b=`echo $$f | sed -e 's/\.[cs]$$//'`; \
		case $$f in \
		*.c) ${CC} -p ${CFLAGS} -c -o profiled/$$b.o $$f || exit 1 ;; \
		*.s) /lib/cpp -E ${FLAGS} -DPROF $$f | ${AS} -o profiled/$$b.o - || exit 1 ;; \
		esac; \
	done

#
#	PROFILED OBJECTS: built in the separate `profiled' target that
#	`make libc_p.a' calls.  The .s files are assembled with -DPROF (which
#	turns every ENTRY into the mcount call in SYS.h), and the .c files
#	are compiled with -p.  The release's `.c.o' rule does both copies in
#	one step; keeping the second copy out of `.c.o' means `make libc.a'
#	does not pay for it.
#
#
#	THE PROFILED LINK IS THE UPSTREAM FIX, NOT THE RELEASE'S LINE.
#
#	The release writes
#
#		(cd profiled; ln ${OBJS} ../../profiled)
#
#	which changes into profiled/ and THEN asks ln to link objects that
#	live in the directory it just left.  Every one is "No such file or
#	directory".  That is not a mistake in this port: 4.3BSD-Quasijarus
#	carries the same two lines in every machine Makefile, and the fix
#	is upstream commit 715baec4, "Messy hack to get libc to build", by
#	b4, 2017-03-17, which replaces them with
#
#		ln ${OBJS} ../profiled
#
#	in lib/libc/cal/Makefile, cal/cal.vax/Makefile and stdio/Makefile.
#
#	WHAT IT COST NOT TO KNOW THIS.  The failures were reported by ln
#	from inside profiled/, whose output goes to stderr while make's
#	echoed commands go to stdout -- so in a redirected log the two
#	interleave only by luck, and the "No such file" lines appeared
#	against the *library* link several commands earlier.  Hours went
#	into the wrong command.  The upstream fix is one line per file and
#	is reproduced exactly here.
#

#
#	`cp', NOT `ln', AND THE REASON IS MEASURED.
#
#	The release links the objects into library/ rather than copying them,
#	to save space in a tree that is nearly full.  On this machine `ln
#	${OBJS} ../library' exits 1 inside a recursive build while printing
#	nothing, and the build stops there.  The same command from a shell,
#	in the same directory, with the same 122 names, exits 0 and places
#	every file.  The difference was not identified; what was established
#	is that ln's exit status is the thing that stops the build, and that
#	appending `; echo $?' hid it -- which is why the instrumentation
#	reported status 0 and the build still died.
#
#	cp cannot fail that way: it opens the destination for writing and
#	overwrites.  It costs 308 copies of small objects, which is nothing.
#	This is a deviation from the release's Makefile and it is recorded
#	as one, not presented as an improvement.
#

link: dirs ${OBJS}
	(cd ../../library; rm -f ${OBJS})
	cp ${OBJS} ../../library

tags:
	(P=`pwd`; \
	egrep "^ENTRY(.*)|^SYSCALL(.*)" ${SRCS} | sed \
"s;\([^:]*\):\([^(]*\)(\([^, )]*\)\(.*\);\3 $$P/\1 /^\2(\3\4$$/;" \
	>> ${TAGSFILE})

clean:
	rm -f *.o profiled/* a.out core ${TAGSFILE}

#
#	There is no mkdep on this system, so `depend' cannot regenerate the
#	list below.  That is upstream's situation too -- the shipped
#	dependency block is the record -- and the hand-written list is short
#	because every .s here needs SYS.h and nothing else.
#
depend:
	@echo "gen.i386: no mkdep on this machine; the dependencies below are hand-kept"

# DO NOT DELETE THIS LINE -- mkdep uses it.
# DO NOT PUT ANYTHING AFTER THIS LINE, IT WILL GO AWAY.

abs.o: abs.s ../../i386/sys/SYS.h
alloca.o: alloca.s ../../i386/sys/SYS.h
bcopy.o: bcopy.s ../../i386/sys/SYS.h
setjmp.o: setjmp.s ../../i386/sys/SYS.h
ldexp.o: ldexp.c
modf.o: modf.c

# IF YOU PUT ANYTHING HERE IT WILL GO AWAY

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
abs.o: abs.s
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
alloca.o: alloca.s
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
bcopy.o: bcopy.s
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setjmp.o: setjmp.s
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
