#
#	etc/etc.i386 -- this machine's machine-specific /etc programs.
#
#	The release's etc/Makefile installs `etc.${MACHINE}', which is
#	etc.vax on a VAX.  This port sets MACHINE=i386, so the same rule
#	looked for a directory that did not exist:
#
#		cd etc.i386; make -k
#		sh: etc.i386: bad directory
#
#	and the loop carried on without it -- a failure that names a
#	directory, not a program, and so reads as a harness fault.
#
#	THIS DIRECTORY IS EMPTY ON PURPOSE.
#
#	etc.vax holds arff, bad144, flcopy and rxformat: tools for DEC's RF
#	and RX disks and for a VAX bad-sector table.  None of them means
#	anything on a 386 -- there is no RF or RX controller here, and this
#	port's bad-sector handling lives in disklabel and the wd driver.
#	bad144 IS shipped, built from the release's own source and listed in
#	userland.list, because `disklabel -e' asks for a bad-block table --
#	but it is built by the userland step, not from here.
#
#	So the targets exist and do nothing.  A directory with a Makefile
#	that builds nothing says "there is nothing for this machine" where
#	an absent directory said "something is wrong".
#

all:

install: FRC

clean: FRC

depend: FRC

lint:

tags:

FRC:
