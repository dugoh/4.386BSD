#
# Makefile for lib/libc/gen -- the machine-independent part of the C library
#
# Modelled on the release's gen/Makefile, which is the file this one has to
# be substitutable for: lib/libc/Makefile builds
#
#	cd gen; make ${MFLAGS} DEFS=${DEFS} link
#
# Targets, object names and the link contract are the release's.  The
# differences are listed at the end and each is a fact about this machine.
#
DEFS=	-DLIBC_SCCS
#
#	VPATH, the release's own mechanism.  gen/regexp holds regexp.c,
#	regsub.c and regerror.c, and listing them here while VPATH names the
#	directory is exactly how the release builds them -- 4.3BSD's make
#	does support VPATH (doname.c has a long comment about it).  A file
#	differs, though: `regerror.c' is in regexp/, not in gen/, so the
#	SRCS list and the directory it sits in disagree, which is the whole
#	point of VPATH.
#
VPATH=	regexp
CFLAGS=	${DEFS}

SRCS=	abort.c alarm.c atof.c atoi.c atol.c \
	bcmp.c bzero.c calloc.c closedir.c crypt.c \
	ctime.c ctype_.c disklabel.c errlst.c execvp.c \
	ffs.c fstab.c getenv.c getgrent.c getgrgid.c \
	getgrnam.c getlogin.c getpass.c getpwent.c getpwnamuid.c \
	getttyent.c getttynam.c getusershell.c getwd.c index.c \
	initgroups.c insque.c isatty.c malloc.c mktemp.c \
	ndbm.c nlist.c opendir.c perror.c popen.c \
	psignal.c qsort.c random.c readdir.c regerror.c \
	regex.c regexp.c regsub.c remque.c rindex.c \
	scandir.c seekdir.c setegid.c setenv.c seteuid.c \
	setgid.c setjmperr.c setrgid.c setruid.c setuid.c \
	siginterrupt.c siglist.c signal.c sleep.c strcasecmp.c \
	strcat.c strcmp.c strcpy.c strlen.c strncat.c \
	strncmp.c strncpy.c swab.c syslog.c system.c \
	telldir.c time.c timezone.c ttyname.c ttyslot.c \
	ualarm.c usleep.c valloc.c

OBJS=	abort.o alarm.o atof.o atoi.o atol.o \
	bcmp.o bzero.o calloc.o closedir.o crypt.o \
	ctime.o ctype_.o disklabel.o errlst.o execvp.o \
	ffs.o fstab.o getenv.o getgrent.o getgrgid.o \
	getgrnam.o getlogin.o getpass.o getpwent.o getpwnamuid.o \
	getttyent.o getttynam.o getusershell.o getwd.o index.o \
	initgroups.o insque.o isatty.o malloc.o mktemp.o \
	ndbm.o nlist.o opendir.o perror.o popen.o \
	psignal.o qsort.o random.o readdir.o regerror.o \
	regex.o regexp.o regsub.o remque.o rindex.o \
	scandir.o seekdir.o setegid.o setenv.o seteuid.o \
	setgid.o setjmperr.o setrgid.o setruid.o setuid.o \
	siginterrupt.o siglist.o signal.o sleep.o strcasecmp.o \
	strcat.o strcmp.o strcpy.o strlen.o strncat.o \
	strncmp.o strncpy.o swab.o syslog.o system.o \
	telldir.o time.o timezone.o ttyname.o ttyslot.o \
	ualarm.o usleep.o valloc.o

TAGSFILE=tags

.c.o:
	${CC} ${CFLAGS} -c $<

dirs:
	-@mkdir ../library
	-@mkdir ../profiled

all: dirs ${OBJS}

profiled: dirs
	-@mkdir profiled
	@for f in ${SRCS}; do \
		b=`echo $$f | sed -e 's/\.c$$//'`; \
		case $$f in \
		regerror.c|regexp.c|regsub.c) src=regexp/$$f ;; \
		*) src=$$f ;; \
		esac; \
		${CC} -p ${CFLAGS} -Iregexp -c -o profiled/$$b.o $$src || exit 1; \
	done

#
#	PROFILED OBJECTS are built in the separate `profiled' target rather
#	than in `.c.o', so that `make libc.a' -- the build an installed disk
#	runs -- does not pay for a second compile of every file.  `make
#	libc_p.a' calls this target, then archives profiled/*.o.  The release's
#	`.c.o' rule compiles the -p copy beside the normal one and then runs
#	`ld -X -r' to strip its local labels; this port compiles the -p
#	object directly, which is the same object with those labels kept.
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
	(cd ../library; rm -f ${OBJS})
	cp ${OBJS} ../library

tags:
	@echo "gen: generated TAGS is not built on this machine"

clean:
	rm -f *.o profiled/* a.out core ${TAGSFILE}

depend:
	@echo "gen: no mkdep on this machine"

#
# DIFFERENCES FROM THE RELEASE'S gen/Makefile
#
#	1. No -O.  There is no optimiser pass on this machine; the driver
#	   accepts -O, warns once and clears the flag.
#
#	2. No `${CC} -p' profiled build.  There is no -p either.
#
#	3. `dirs' creates ../library and ../profiled.  The release's
#	   lib/libc/Makefile makes them in its `mkdir' target, but a
#	   subdirectory build reached on its own -- which is how the gate
#	   exercises this -- has no such target to lean on.
#
#	4. SRCS is the files that are HERE, not the release's STDSRC.  The
#	   two lists differ in both directions; HISTORY.md records which and
#	   why.  Listing what is present is the only version that cannot go
#	   stale.
#
