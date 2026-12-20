#
# Makefile for lib/libc/compat-sys5/compat-sys5.i386 -- EMPTY BY DESIGN.
#
#	lib/libc/Makefile builds
#
#		cd compat-sys5/compat-sys5.i386; make ${MFLAGS} DEFS=${DEFS} link
#
#	and lists this directory in SUBDIR, so `make clean' and `make
#	depend' reach it too.  A machine with nothing to add still needs the
#	directory and a Makefile: without one, `make clean' fails at this
#	subdirectory and takes the rest of the libc build with it.
#
#	THIS IS THE RELEASE'S OWN ANSWER, not an invention.  The release
#	carries stdio/stdio.tahoe and compat-sys5/compat-sys5.tahoe as
#	exactly this -- SRCS= and OBJS= both empty, link and tags commented
#	out -- because Tahoe had nothing to add to those directories either.
#	The difference here is only that Tahoe DID have something to add
#	elsewhere: compat-4.1/compat-4.1.tahoe holds reset.c (VAX assembly for
#	setexit/reset), which Tahoe inherits for free by being VAX-family.
#
#	WHY THIS PORT ADDS NOTHING.
#
#	compat-4.1	The only machine file is reset.c, VAX assembly
#			implementing setexit()/reset().  Nothing on this
#			system links those symbols: adb defines its own
#			reset() and expands setexit() to setjmp, and the
#			release's csh macros both away in sh.h
#			(`#define reset() longjmp(reslab, 0)').  An i386
#			reset.c would be a file defining a symbol nothing
#			references.  setjmp/longjmp is what upstream itself
#			moved to, and this port has them.
#
#	stdio		No machine-dependent code at all.  The release's
#			stdio.vax is empty for the same reason.
#
#	compat-sys5	Likewise empty in the release, on both machines.
#
#	If a machine file is ever genuinely needed here, add SRCS/OBJS and
#	the rules beside it rather than editing this note away.
#
DEFS=	-DLIBC_SCCS
SRCS=
OBJS=
TAGSFILE=tags

all: ${OBJS}

link: ${OBJS}

tags:
	@echo "compat-sys5/compat-sys5.i386: no sources, nothing to tag"

clean:
	rm -f *.o a.out core ${TAGSFILE}

depend:
	@echo "compat-sys5/compat-sys5.i386: no sources, no dependencies"
