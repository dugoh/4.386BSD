#
# Makefile for usr/src/lib -- the libraries, built the release's way.
#
# The release's lib/Makefile is
#
#	SUBDIR=	c2 cpp libc pcc
#	all:	${SUBDIR}
#	${SUBDIR}: FRC
#		cd $@; make ${MFLAGS}
#
# This one names the subdirectories this tree actually has, and says what is
# absent and why.  That distinction is the point: a `SUBDIR' listing a
# directory that does not exist fails as "no such directory", which reads as
# a broken tree rather than a decision somebody made.
#
DESTDIR=
CFLAGS=	-O
TAGSFILE=tags

#
#	PRESENT.  libc is this port's own -- fifteen subdirectories, 308
#	members, gated.  pcc is the compiler; its sources are the release's
#	with the i386 back end, and every file its Makefile names is in this
#	tree (tools/check_objects.py asserts that).
#
#
#	`make' IN libc BUILDS libc.a, which is its first rule.  Worth saying:
#	a default target decided by WHERE a rule sits in a file is a fact about
#	the file, not a contract -- lib/libc/Makefile's first rule was
#	libc_p.a (which refuses) until it was moved below libc.a.
#
SUBDIR=	libc pcc cpp

#
#	cpp.  The release's third source is rodata.c, compiled with `cc -R'
#	from a file the release does not ship; this port has no such split
#	and nothing generates it, so cpp is two objects here rather than
#	three.  lib/cpp/Makefile has the detail.
#
#	ABSENT: c2.  Deliberately, and permanently.  lib/c2/c2.i386/README
#	records the measurements: the Tahoe optimiser crashes on this back
#	end's output, collapses every label to L0, and knows none of the
#	instructions the code generator emits.  This back end is ONEPASS and
#	inlines its cleanups, so there is no second pass for a c2 to be.
#
ABSENT=	c2


${SUBDIR}: FRC
	cd $@; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}"

all:	${SUBDIR}

depend:
	for i in ${SUBDIR}; do \
		(cd $$i; make ${MFLAGS} depend); \
	done

install:
	-for i in ${SUBDIR}; do \
		(cd $$i; make ${MFLAGS} DESTDIR=${DESTDIR} install); \
	done

tags:
	cd libc; make ${MFLAGS} TAGSFILE=../${TAGSFILE} tags

#
#	clean reaches ${SUBDIR}, not the release's `-for' prefix.  A clean
#	that ignores failure leaves objects behind and the next build reads
#	them -- which is the failure mode the libc work traced twice.
#
clean:
	rm -f a.out core *.s *.o
	for i in ${SUBDIR}; do (cd $$i; make ${MFLAGS} clean); done

#
#	And a target that states the absences, so `make build' stopping here
#	is a reported decision rather than a missing directory.
#
absent:
	@echo "lib: not built here, and not by accident:"
	@echo "  c2     the back end is ONEPASS; see lib/c2/c2.i386/README"

FRC:
