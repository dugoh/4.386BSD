#
# Makefile for usr/src -- the top of the source tree.
#
# setup.txt, section 6.4, gives the procedure for rebuilding everything:
#
#	# cd /usr/src
#	# make clean
#	# make depend
#	# make build
#	# make installsrc
#
# with the warning that the libraries must be installed before the rest, or
# "the loaded images will not contain the new routine from the library".
# `make build' is therefore two passes over the toolchain -- build it with
# the seed compiler, install it, then rebuild the libraries and compilers
# with the compiler just installed -- and only then the commands.
#
# THIS FILE DESCRIBES WHAT EACH STEP CAN DO HERE, and stops short where it
# must rather than failing with "no such directory".  A build that cannot
# finish should say which step is missing and why.
#
DESTDIR=
CFLAGS=	-O
SRC_MFLAGS=

#
#	THE TOOLS, for a build on the machine itself.
#
#	buildlib1 and buildlib2 pass CC, AS and LD to their sub-makes BY
#	NAME -- `make ... CC="${CC}" AS="${AS}" LD="${LD}"' -- because a
#	command-line assignment does not travel in MFLAGS.  So all three
#	must have values when the target does `make build' with no
#	arguments.  make's own defaults supply two: files.c has CC=cc and,
#	on a machine that is not a VAX, AS="as -".  LD is not in that table.
#
#	What its absence would cost, read off the sources: LD is what
#	libc's gen/gen.i386 .s.o rule uses --
#
#		@-${LD} -x -r $*.o
#
#	-- so an empty ${LD} makes that command start with `-x'.  The line
#	carries the ignore-error prefix, so make carries on to `mv a.out
#	$*.o' with no a.out to move: a failed build that never says the
#	word LD.  Setting it here costs a line.
#
#	The VAX guest build passes all three on its own command line, and
#	a command-line assignment overrides one in the file (misc.c:
#	setvar()'s noreset is inarglist's value).
#
CC=	cc
AS=	as -
LD=	ld

#
#	THE DIRECTORIES THIS TREE HAS.
#
#	The release's SRCDIR is `old man bin usr.bin etc ucb games'; old and
#	man come first there because their Makefiles install the man pages
#	the rest refer to.  This tree has the command directories, and the
#	four below are the ones the release's own Makefiles build.
#
LIBDIR=	lib
SRCDIR=	bin usr.bin etc ucb
#
HERE=	lib
#
#	WHAT IS NOT HERE, named rather than left to surprise a reader:
#
#	old man games	absent from this tree entirely.
#	usr.lib		holds libF77, libI77, libg and libm; no Makefile.
#	c2		no second pass; see lib/c2/c2.i386/README.
#
ABSENT=		old man games

all:	${HERE}

#
#	The four documented steps, in the documented order.
#
clean: FRC
	@echo "=== clean ==="
	for i in lib ${SRCDIR}; do \
		echo; \
		echo === cleaning $$i; \
		(cd $$i; make ${MFLAGS} clean); \
	done
	rm -f a.out core *.s *.o

depend: FRC
	@echo "=== depend ==="
	for i in lib ${SRCDIR}; do \
		echo; \
		echo === doing dependencies for $$i; \
		(cd $$i; make ${MFLAGS} DESTDIR=${DESTDIR} depend); \
	done

#
#	build is buildlib1 buildlib2 buildlib3 src in the release.  Here the
#	toolchain half runs and the command half reports itself.  The two
#	library passes are kept separate because that is the whole point of
#	the release's arrangement: the second pass is compiled by the
#	compiler the first pass installed.
#
build: buildlib1 buildlib2 src

#
#	buildlib1 installs /usr/include FIRST, in the release, and that is
#	load-bearing on a real machine: the rest of the build reads those
#	headers.  It is skipped when DESTDIR is set, because an install with
#	a DESTDIR is a different thing -- and because a check that runs this
#	from a staging directory must not write over the live /usr/include of
#	the machine running it.  Measured: without the guard the header
#	install rewrote the guest's own /usr/include/sys from /sys/h.
#
#
#	buildlib1 installs /usr/include FIRST, and on a real machine that is
#	load-bearing: the rest of the build reads those headers.
#
#	`make headers' is that step alone.  `build' does NOT run it, and the
#	reason is measured: `cd include; make install' rewrites
#	/usr/include/sys from /sys/h, and a build that runs from a staging
#	directory must not overwrite the live headers of the machine running
#	it.  On the machine being rebuilt, run `make headers' first; the
#	documented sequence is exactly that, with `make build' second.
#
headers: FRC
	@echo "=== installing /usr/include ==="
	cd include; make ${MFLAGS} DESTDIR=${DESTDIR} install

#
#	buildlib1 INSTALLS libc.a, and the order is the whole point:
#	setup.txt says the libraries must be installed before the rest "or
#	the loaded images will not contain the new routine from the library".
#	Measured here: `lib/pcc' links ccom with a bare cc and no -lc, so it
#	finds whatever libc is installed.  Without the install step ccom
#	fails with _exit, _printf and __iob undefined -- which reads as a
#	broken compiler and is a missing library.
#
#
#	libc.a, and the INSTALL is separate on purpose.
#
#	The release's buildlib1 installs /usr/include and /lib/libc.a before
#	it builds the compiler, and on the machine being rebuilt that is
#	correct.  It is NOT correct inside a check, because the check runs on
#	a machine whose own /lib/libc.a is the VAX's: installing an i386
#	archive there makes every later VAX program link i386 code, and the
#	symptom is `Illegal instruction - core dumped' from programs that
#	were fine.  Measured, and it cost a run to find.
#
#	So buildlib1 builds, and `install` is its own target for the machine
#	that is actually being rebuilt.
#
buildlib1: FRC
	@echo "=== buildlib1: libc.a and libc_p.a with the seed compiler ==="
	cd lib/libc; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" libc.a libc_p.a

installlib: FRC
	@echo "=== installing libc.a and crt0 ==="
	cd lib/libc; make ${MFLAGS} DESTDIR=${DESTDIR} install

buildlib2: FRC
	@echo "=== buildlib2: the compiler, from this tree ==="
	cd lib/pcc/pcc.i386; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" ccom

src: ${SRCDIR}

#
#	`src' is the release's rule: each command directory is a target
#	whose recipe is `cd $@; make ...'.  It was a message until the
#	release's Makefiles were in this tree; what it used to say is now
#	the list above.
#
${SRCDIR}: FRC
	@echo
	@echo === compiling $@
	cd $@; make ${MFLAGS} ${SRC_MFLAGS}

#
#	installsrc -- the release's own rule, with DESTDIR mandatory.
#
#	setup.txt: "The make installsrc installs all of the commands not
#	installed as part of the make build."  The rule is `cd $dir; make
#	install' over SRCDIR, exactly as the release writes it.
#
#	DESTDIR IS NOT OPTIONAL HERE, and the release's version does not say
#	so.  With it empty those recipes write /bin, /etc and /usr/ucb on the
#	MACHINE RUNNING THE BUILD, and on this port that is the build guest,
#	where an i386 /bin makes every later VAX program die with "Illegal
#	instruction".  That has been measured once in this tree already.
#
#	So the target refuses an empty DESTDIR and says what to pass.  On the
#	machine being rebuilt the caller passes DESTDIR=/mnt, where the new
#	disk is mounted; nothing about the release's rule changes.
#
installsrc: FRC
	@if test "$(DESTDIR)" = ""; then \
		echo "installsrc: DESTDIR must name the root to install into."; \
		echo "  e.g. make installsrc DESTDIR=/mnt"; \
		echo "  An empty DESTDIR writes /bin and /etc on the machine"; \
		echo "  running the build, which on the build guest is fatal."; \
		exit 1; \
	fi
	-for i in ${SRCDIR}; do \
		echo; \
		echo === installing $$i; \
		(cd $$i; \
		make ${MFLAGS} ${SRC_MFLAGS} DESTDIR=${DESTDIR} install); \
	done

FRC:
