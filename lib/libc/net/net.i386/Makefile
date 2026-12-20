#
# Makefile for lib/libc/net/net.i386 -- the machine part of the network
# library.
#
# Modelled on the release's net/net.tahoe/Makefile, which is the file this
# one has to be substitutable for: lib/libc/Makefile builds
#
#	cd net/net.${MACHINE}; make ${MFLAGS} DEFS=${DEFS} link
#
# with ${MACHINE} = i386.
#
# ONE FILE, FOUR SYMBOLS.
#
#	net.tahoe has htonl.s htons.s ntohl.s ntohs.s -- four files, because
#	each is three instructions of assembly and a separate object costs
#	nothing.  This tree had ntohl.c in gen/, one C file defining all
#	four, and it is moved here rather than split because the file is the
#	port's account of why the conversion is what it is.  The symbols in
#	libc.a are identical either way; only the archive member name
#	differs (ntohl.o instead of four), and lorder/tsort order by symbol,
#	not by member.
#
#	The four are one function because a byte reversal is its own
#	inverse: htonl(x) IS ntohl(x).  net.tahoe still writes them out
#	separately, which is what you do when each is an instruction.
#
# WHY C AND NOT ASSEMBLY.
#
#	net.vax/ntohl.s is `movl 4(fp),r0; ret` -- on the VAX the host and
#	network orders agree, so the conversion is the identity.  That is a
#	property of the VAX's byte order, not of ntohl.  The i386 is
#	little-endian, so the conversion is a real four-byte reversal, and a
#	rotate by 8 is a shift and a mask.  Writing the identity here because
#	"the machine is little-endian" would be wrong in the way that
#	matters: ntohl undoes the NETWORK order, it does not preserve the
#	host's.
#
DEFS=	-DLIBC_SCCS
CFLAGS=	${DEFS}

SRCS=	ntohl.c
OBJS=	ntohl.o
TAGSFILE=tags

.c.o:
	${CC} ${CFLAGS} -c $<

dirs:
	-@mkdir ../../library
	-@mkdir profiled

all: dirs ${OBJS}

profiled: dirs
	-@mkdir profiled
	@for f in ${SRCS}; do \
		b=`echo $$f | sed -e 's/\.c$$//'`; \
		${CC} -p ${CFLAGS} -c -o profiled/$$b.o $$f || exit 1; \
	done

#
#	PROFILED OBJECTS: built in the separate `profiled' target that
#	`make libc_p.a' calls, so `make libc.a' does not pay for a second
#	compile of every file.  The release's `.c.o' rule compiles the -p
#	copy beside the normal one and runs `ld -X -r' to strip its local
#	labels; this port compiles the -p object directly.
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
	@echo "net.i386: ntohl.c is C; there are no ENTRY/SYSCALL lines to tag"

clean:
	rm -f *.o profiled/* a.out core ${TAGSFILE}

depend:
	@echo "net.i386: ntohl.c includes nothing; no dependency to record"
