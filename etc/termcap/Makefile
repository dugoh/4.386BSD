#
# Copyright (c) 1987 Regents of the University of California.
# All rights reserved.  The Berkeley software License Agreement
# specifies the terms and conditions for redistribution.
#
#	@(#)Makefile	5.6	(Berkeley)	10/2/99
#
# reorder gives an editor command for most common terminals
# (in reverse order from n'th to 1'st most commonly used)
# to move them to the front of termcap
#
all: termcap

#
#	termcap IS termcap.src, UNREORDERED.
#
#	Upstream's rule is
#
#		termcap: reorder termcap.src
#			ex - termcap.src < reorder
#
#	and `reorder' is 61 ex commands of the form
#
#		/|vt100|/;.,/^[^	]/-m12
#
#	whose own header says what they are for: "reorder gives an editor
#	command for most common terminals (in reverse order from n'th to
#	1'st most commonly used) to move them to the front of termcap".
#
#	THAT IS AN ORDERING, NOT CONTENT.  termcap(5) is a header file read
#	by a linear scan, and the reorder moves the terminals a person is
#	likely to be using to the front so the scan finds them sooner.  Every
#	entry is present either way, with the same capabilities; only the
#	position in the file differs.
#
#	ex IS on the medium now (it arrived in the port's /usr/bin set), so the
#	reorder could be tried through it -- it has not been.  The 61 ex commands
#	and their `-m12' form are an old ex dialect the port's ex has not been
#	asked to run, and an untested call in a Makefile rule is a build that
#	stops.  Copying the source is therefore still what the rule does, and
#	the cost is stated rather than hidden: a lookup for a terminal near the
#	end of the file scans the whole file first.
#
#	NOT DONE, DELIBERATELY: emulating the reorder.  `-m12' and the
#	`.,/^[^TAB]/' range are an ex dialect this port has not tried and could
#	not test, and an emulation written from a guess would be an
#	untested re-implementation of an untested script.  If the ordering
#	ever matters, the fix is to run the release's own reorder through ex,
#	not to guess at its semantics.
#
termcap: termcap.src
	cp termcap.src termcap

clean: FRC
	rm -f termcap

install: FRC
	install -c -o bin -g bin -m 444 map3270 ${DESTDIR}/etc/map3270
	install -o bin -g bin -m 444 termcap ${DESTDIR}/etc/termcap
	rm -rf ${DESTDIR}/usr/lib/tabset
	mkdir ${DESTDIR}/usr/lib/tabset
#
#	NO chown, BECAUSE THIS SYSTEM HAS NO chown(1).  The release runs
#	`chown bin.bin ${DESTDIR}/usr/lib/tabset'; on this port there is no
#	chown program at all -- usr/src/userland.list says so in its own
#	words: "There is no chgrp or chown on" the medium, and install(1) is
#	the one program that sets a group, through fchown.
#
#	Measured: `Make: Cannot load chown.  Stop.' and the install of
#	termcap's tabset directory stopped there.  The mode still gets set
#	by the chmod below; the owner is whoever ran make, which on an
#	installed disk is root, and bin is not a different user here anyway.
#
	chmod 755 ${DESTDIR}/usr/lib/tabset
	install -c -o bin -g bin -m 444 tabset/* ${DESTDIR}/usr/lib/tabset

depend:
lint:
tags:
FRC:
