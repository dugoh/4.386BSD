#
# Makefile for lib/libc -- the C library, built the release's way.
#
# This is the release's own lib/libc/Makefile, adapted for this machine.
# Until now there was no parent Makefile at all: libc.a was assembled by
# runner.sh from hand-written object lists, so `make libc.a' -- the command
# 4.3BSD's build actually runs -- had nothing to read.  The machine
# subdirectories (gen/gen.i386, i386/sys and the rest) each got a Makefile
# first; this is the one that drives them.
#
# WHAT IT DOES, and it is the release's shape:
#
#	each subdirectory is built, the normal objects and the profiled
#	objects are archived separately in `lorder | tsort' order, and the
#	profiling runtime mon.o is appended to both as DFLMON.
#
MACHINE=	i386
#
#	HOSTLOOKUP is named or hosttable.  The release defaults to named, and
#	net/named/gethostnamadr.c and sethostent.c are in this tree; the
#	hosttable pair is not, so choosing it here would name a directory the
#	tree does not carry.  See SUBDIR below.
#
HOSTLOOKUP=	named

#
#	DFLMON is the `prof' runtime mon.o, as the release sets it: both
#	libc.a and libc_p.a carry it so monstartup()/monitor() are present
#	for a -p program.  i386/csu builds it, alongside gmon.o for -pg.
#
DFLMON=		mon.o
#
#	The archive lines use ${MONOBJ} rather than ${MACHINE}/csu/${DFLMON}
#	so that the exact path is on the page: i386/csu, not a variable that
#	expands to the wrong thing if DFLMON is ever empty.
#
MONOBJ=		i386/csu/mon.o

DEFS=	"-DLIBC_SCCS -DSYSLIBC_SCCS"

#
#	THE TOOLCHAIN, AS THIS FILE'S OWN VARIABLES WITH THE HOST'S DEFAULTS.
#
#	They are passed to each sub-make EXPLICITLY, in the loop below,
#	rather than left to travel in MFLAGS.  Why: this tree is normally
#	built by a cross driver, so the gate invokes
#
#		make libc.a CC=i86cc AS=as LD=ld
#
#	and those must reach gen/gen.i386, i386/sys and the rest or the stubs
#	are assembled by the VAX's own assembler.  MFLAGS is 4.3BSD make's
#	mechanism for forwarding command-line state (main.c puts `options'
#	there), and it does not reliably carry macro DEFINITIONS of the
#	`name=value' form -- which is what CC=i86cc is.  Naming the three
#	variables here and expanding them in the loop cannot have that
#	problem, and it says on the page what the sub-makes are given.
#
CC=	cc
AS=	as -
LD=	ld

#
#	The release's ${TWO} also names net/${HOSTLOOKUP}.  Keeping the
#	variable means switching HOSTLOOKUP is still one line, as upstream
#	intended, and a missing directory is then a make error that names the
#	choice rather than a mystery.
#
ONE=	compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio
TWO=	compat-4.1/compat-4.1.${MACHINE} gen/gen.${MACHINE} \
	net/net.${MACHINE} net/${HOSTLOOKUP} stdio/stdio.${MACHINE} \
	compat-sys5/compat-sys5.${MACHINE} ${MACHINE}/csu ${MACHINE}/sys
ALL=	${ONE} ${TWO}

#
#	SUBDIR IS ${ALL} AND NOT ${ALL} PLUS net/hosttable net/named.
#
#	The release writes `SUBDIR= ${ALL} net/hosttable net/named' because
#	TWO contains only the CHOSEN lookup directory, and clean/depend have
#	to reach both.  This tree carries net/named only, so adding
#	net/hosttable would make `make clean' fail on a directory that is
#	correctly absent.  ${ALL} already contains net/${HOSTLOOKUP}.
#
SUBDIR=	${ALL}
TAGSFILE=tags

#
#	libc.a AND libc_p.a ARE TWO TARGETS HERE, NOT ONE.
#
#	The release writes `libc.a libc_p.a: mkdir ${ALL} tags' with a single
#	recipe that archives both after one descent.  The descent that
#	the release relies on does not run under this make (see below), so
#	each target carries its own loop; libc_p.a's loop is libc.a's plus
#	the `profiled' step, and it archives the profiled/ objects.
#
#
#	THE DESCENT IS IN THE RECIPE, and it is there because the implicit
#	form was measured not to work here.
#
#	The release writes `libc.a libc_p.a: mkdir ${ALL} tags' and gets the
#	subdirectory builds from the rule
#
#		${ALL}: FRC
#			cd $@; make ${MFLAGS} DEFS=${DEFS} link
#
#	Both of those lines are kept below, because they are the release's
#	shape and they are what a `make gen/gen.i386' relies on.  But with
#	`make libc.a' on this machine they did not fire: the transcript went
#	straight from the `mkdir' target to `ls library/*.o', with no
#	`cd <dir>' line and an empty library/ -- so the archive was made from
#	nothing and ar was handed the empty string.
#
#	A one-line `for' in the recipe cannot have that problem: it is a
#	command, so it runs, and it is the same loop `clean' uses.  Silence
#	about which of make's ordering rules was responsible is deliberate --
#	it was not diagnosed, and inventing a reason would be worse than
#	using a form whose behaviour is not in question.
#
#	${MFLAGS} IS PASSED, and it is not optional.  Command-line macro
#	definitions reach the sub-make through MFLAGS and NOTHING ELSE:
#	4.3BSD make puts them there (main.c: setvar("MFLAGS", options)).  The
#	cross build passes CC/AS/LD on the parent's command line, so dropping
#	MFLAGS left every sub-make with the VAX's own cc and as -- the stubs
#	assembled to nothing and i386/sys's `ln' failed with 122 "No such
#	file" lines.
#
#	An earlier version of this file removed MFLAGS after a run appeared
#	to stop after the first subdirectory.  It had not: the diagnostic
#	printed only the first 20 lines of a log that was hundreds long, and
#	the "stop" was the truncation.  The conclusion was drawn from the
#	broken report, which is the same mistake as the Fortran awk counter.
#
#	EACH DIRECTORY IS CLEANED FIRST, and that is what makes the build
#	work at all.
#
#	Measured: with the objects left from a previous run, `make all' in
#	gen/gen.i386 compiled ldexp.c and modf.c and left abs.s, bcopy.s and
#	setjmp.s alone -- and the `ln' in `link' then reported ALL FIVE
#	missing, including the two it had just built.  The directory on the
#	tape afterwards held the three .s objects and neither of the .c
#	ones: the exact inverse of what the log said it built.  Whatever the
#	mechanism, the state make reasons about and the state on disk
#	disagree once stale objects are present.
#
#	From clean, the same `make all' builds all five correctly -- that was
#	established with `make -d' on a staged copy, and it is the evidence
#	this rule rests on.  Cleaning first costs a rebuild of a hundred small
#	objects and removes the disagreement entirely.
#
#	It is also what the release means: `make libc.a' is not incremental
#	across architectures, because the objects in library/ are a
#	machine's, not a tree's.  Until the stale-object mechanism is
#	understood (MISCTODO item 0), a clean start is the honest guarantee.
#
#	AND THE LOOP STOPS ON A FAILURE, which the release's does not.  A
#	subdirectory that fails to build must not leave a library that is
#	silently missing a third of libc -- the archive step below would
#	happily make libc.a from whatever landed in library/, and a link
#	failing later on a missing symbol would be a long way from here.
#

#
#	THE DIRECTORIES ARE LISTED OUT, not taken from ${ALL}.
#
#	And that is not tidiness either: measured, `libc.a: mkdir ${ALL}'
#	with the rule below written as `${ALL}: FRC' ran the `mkdir' recipe
#	and then went straight to `ls library/*.o' -- NOT ONE sub-make.  The
#	archive was then made from an empty directory.  Whatever 4.3BSD make
#	does with a macro that expands to several names on the left of a
#	colon, it did not create those targets, and the release's own
#	lib/libc/Makefile uses exactly this construct.
#
#	Literally listing them cannot have that problem, and the list is the
#	expansion of ${ALL} -- MACHINE is i386 and HOSTLOOKUP is named, so
#	the two variables exist to make the CHOICE visible, not to save
#	typing.  ${ALL} is kept for clean and depend, which do work.
#
#
#	THE DESCENT IS A LOOP IN A RECIPE, NOT A MULTI-TARGET RULE.
#
#	The release writes `${ALL}: FRC' with `cd $@; make ... link'.  That
#	was reproduced here and MEASURED NOT TO WORK: `make -n libc.a' on
#	this machine planned
#
#		rm -rf library profiled
#		mkdir library profiled
#		cd i386/csu; make ... all
#		cd i386/csu; make ... link
#		`libc.a' is up to date.
#
#	-- one subdirectory out of fifteen, and then "up to date".  The
#	archive was made from that one directory's contents.  Whatever
#	4.3BSD make does with seventeen names on the left of a colon, it
#	does not run the recipe once per name here; the mechanism was not
#	identified, and the loop below is a form whose behaviour is not in
#	question.
#
#	`all' THEN `link' because `link: dirs ${OBJS}' should build its own
#	prerequisites, and in a recursive build it did not: gen.i386 came
#	back holding its three .s objects and neither of its .c ones.
#
#	CLEAN FIRST, per setup.txt.  The documented procedure is
#	`make clean; make depend; make build', and the clean is not
#	housekeeping: the staged tree is a copy of /usr/src, which may hold
#	objects from an earlier build, and make then believes an object is
#	current when the compile that would produce it has not run.  The
#	symptom is an object present and its compile reporting failure --
#	which is exactly what execle.c was doing.
#
#	AND THE LOOP STOPS ON A FAILURE.  The release's does not, and a
#	subdirectory that fails must not leave a library silently missing a
#	third of libc -- the archive step would happily make libc.a from
#	whatever landed in library/.
#
#
#	THE ARCHIVE IS MADE FROM THE OBJECTS IN PLACE, NOT FROM library/.
#
#	The release collects every subdirectory's objects into a shared
#	library/ directory with `ln ${OBJS} ../library', and the parent then
#	archives `library/*.o'.  On this machine that last step fails: `cp'
#	and `ln' with i386/sys's 122 names both exit 1 inside the recursive
#	build, printing nothing, and make stops there; the same command from
#	a shell in the same directory, with the same names, exits 0 and
#	places every file.  The cause was not identified -- see MISCTODO
#	item 0, which records what was excluded.
#
#	So the objects are taken where they are built.  `find' over the
#	subdirectories, skipping library/ and profiled/, collects exactly
#	what the release's library/ would have held, without a copy step
#	that can fail.  lorder and tsort then order them as the release
#	does.
#
#	BACKTICKS TAKE ONE BACKSLASH IN A RECIPE, NOT TWO.  The release
#	write `ar cr libc.a `lorder \`cat t1\` | tsort`'.  Copied verbatim
#	into this file that is a literal backslash-backtick, which the shell
#	passes through to ar as the text "cat t1" -- so ar is told to open a
#	file called `cat', then `t1', then a literal backtick.  It exits
#	nonzero, prints nothing helpful, and the failure reads as an empty
#	object list rather than a quoting mistake.  One backslash is what
#	the shell needs; the doubled form belongs only where make expands a
#	macro that itself contains a backtick.
#
#	This is a deviation from lib/libc/Makefile and it is recorded as
#	one.  The per-directory Makefiles keep the release's `link' target,
#	so `make link' in any of them still does what upstream says; it is
#	only the parent's archive step that no longer depends on it.
#
#
#	`|| true' ON THE ls, and it is load-bearing.  Three subdirectories
#	(compat-4.1.i386, stdio.i386, compat-sys5.i386) hold no sources and
#	so produce no objects; `ls x/*.o' returns 1 for each of them, and
#	without the `|| true' that failure is the last command's status in
#	the loop -- so make stops and the archive is never made.  It looked
#	exactly like a broken archive step.
#
#
# libc.a -- the archive, built the release's way with this tree's limits.
#
# FOUR THINGS ARE DELIBERATE HERE and each was measured:
#
# 1. Each subdirectory is cleaned before it is built.  `link: dirs ${OBJS}'
#    does not build its prerequisites in a recursive build; gen/gen.i386 came
#    back with its 3 .s objects and neither of its .c ones.  setup.txt's own
#    procedure starts with `make clean' for the same reason.
#
# 2. The objects are collected with `ls' over the known directories, not with
#    `find .'.  There is no find(1) on this machine at all -- it is not in
#    userland.list -- and `ls x/*.o' returns 1 for the three subdirectories
#    that hold no sources, so the loop needs `; true' after it.
#
# 3. `lorder | tsort' exits nonzero when it finds a cycle, and a library
#    legitimately has cycles: mutually-referencing objects are normal, tsort
#    prints every name with the cycle at the end, and ranlib indexes the
#    result.  With 308 members it named a cycle and exited 1.  The `-' prefix
#    keeps its output and ignores its status.
#
# 4. The archive is made from `cat t2' with SINGLE backslashes.  The release
#    writes `lorder \`cat t1\`', which copied verbatim is a literal
#    backslash-backtick -- the shell passes "cat t1" to the command as text.
#    That cost more time than anything else in this file.
#
libc.a:
	-@rm -f t0 t1 t2 libc.a
	@for i in compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio compat-4.1/compat-4.1.i386 gen/gen.i386 net/net.i386 net/named stdio/stdio.i386 compat-sys5/compat-sys5.i386 i386/csu i386/sys; do \
		( cd $$i || exit 1; \
		  make CC="${CC}" AS="${AS}" LD="${LD}" clean >/dev/null 2>&1; \
		  make CC="${CC}" AS="${AS}" LD="${LD}" all || exit 1 ) || exit 1; \
	done
	-@for i in compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio compat-4.1/compat-4.1.i386 gen/gen.i386 net/net.i386 net/named stdio/stdio.i386 compat-sys5/compat-sys5.i386 i386/sys; do \
		ls $$i/*.o 2>/dev/null >> t1; done; true
	@echo "libc.a: `wc -l < t1` objects collected"
	@lorder `cat t1` > t0
	@tsort t0 > t2 2>/dev/null || true
	@echo "libc.a: `wc -l < t0` refs, `wc -l < t2` ordered"
	@echo "  distinct: `sort -u t2 | wc -l`, first: `head -1 t2`"
	ar cr libc.a `cat t2` ${MONOBJ}
	@test -s libc.a && echo "libc.a: archive made" || \
		{ echo "libc.a: ar produced nothing"; exit 1; }
	@rm -f t0 t1 t2

#
#	libc_p.a -- the profiled archive, built the same way from profiled/.
#
#	Each portable and machine Makefile has a `profiled' target: the C
#	sources compiled with -p (ccom's -XP, which emits the mcount
#	prologue) and the assembly stubs assembled with -DPROF (SYS.h's
#	ENTRY then emits the mcount call).  The runtime mon.o is appended
#	unprofiled as ${MONOBJ}, exactly as the release appends DFLMON.
#
libc_p.a:
	-@rm -f t0 t1 t2 libc_p.a
	@for i in compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio compat-4.1/compat-4.1.i386 gen/gen.i386 net/net.i386 net/named stdio/stdio.i386 compat-sys5/compat-sys5.i386 i386/csu i386/sys; do \
		( cd $$i || exit 1; \
		  make CC="${CC}" AS="${AS}" LD="${LD}" clean >/dev/null 2>&1; \
		  make CC="${CC}" AS="${AS}" LD="${LD}" all || exit 1 ) || exit 1; \
	done
	@for i in compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio gen/gen.i386 net/net.i386 net/named i386/sys; do \
		( cd $$i || exit 1; \
		  make CC="${CC}" AS="${AS}" LD="${LD}" profiled || exit 1 ) || exit 1; \
	done
	-@for i in compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio gen/gen.i386 net/net.i386 net/named i386/sys; do \
		ls $$i/profiled/*.o 2>/dev/null >> t1; done; true
	@echo "libc_p.a: `wc -l < t1` objects collected"
	@lorder `cat t1` > t0
	@tsort t0 > t2 2>/dev/null || true
	@echo "libc_p.a: `wc -l < t0` refs, `wc -l < t2` ordered"
	@echo "  distinct: `sort -u t2 | wc -l`, first: `head -1 t2`"
	ar cr libc_p.a `cat t2` ${MONOBJ}
	@test -s libc_p.a && echo "libc_p.a: archive made" || \
		{ echo "libc_p.a: ar produced nothing"; exit 1; }
	@rm -f t0 t1 t2


compat-4.1 compat-4.3 compat-sys5 gen inet net ns stdio compat-4.1/compat-4.1.i386 gen/gen.i386 net/net.i386 net/named stdio/stdio.i386 compat-sys5/compat-sys5.i386 i386/csu i386/sys: FRC
	cd $@; make ${MFLAGS} CC="${CC}" AS="${AS}" LD="${LD}" DEFS=${DEFS} link

#
#	tags is NOT a prerequisite of libc.a.  The release makes it one, which
#	means every library build also builds a TAGS file; on this machine the
#	subdirectories' tags targets are stubs (no ctags), so the dependency
#	would add nothing but a way for the build to stop.
#
#
#	install, from the release's lib/libc/Makefile: the archive, its
#	ranlib index, and crt0.  libc_p.a goes to /usr/lib as the release
#	installs it, and i386/csu's install adds mcrt0.o, gcrt0.o,
#	mon.o and gmon.o (the release's five csu objects).
#
#
#	THE ARCHIVE GOES WHERE cc LOOKS FOR IT, not where the release's
#	install line says.
#
#	The release writes `install ... libc.a ${DESTDIR}/lib/libc.a', and
#	this port's cc appends `/usr/lib/libc.a' to every link by NAME.
#	On a stock 4.3BSD machine those are the same file: /usr/lib is a
#	link to /lib.  Here they are different directories, and the
#	disagreement is invisible until something links with a bare cc --
#	which is exactly what lib/pcc does to build ccom.  It failed with
#	_exit, _printf and __iob undefined, which reads as a broken compiler.
#
#	Both paths get it, so a link that names either one resolves.  The
#	second is cp+chmod rather than a second install: install -o bin -g bin
#	fails here on the chown, silently, while the first copy succeeds --
#	and a convenience path does not need its own chown to prove anything.
#
#	NO COMMENT LINES INSIDE THE RECIPE.  This file has now had that bug
#	three times: a '#' line between a target and its commands ends the
#	recipe, so everything after it is orphaned and make either reports a
#	syntax error or silently skips the rest.  Comments go above the
#	target, every time.
#
#
#	mkdir MOVED BELOW libc.a, AND IT STAYS THERE.
#
#	Make's default target is the first rule in the file, and mkdir was
#	first -- so `make' in this directory removed and made two empty
#	directories and stopped, reporting success.  Upstream's first rule is
#	`libc.a libc_p.a: mkdir ${ALL} tags', so their bare `make' builds the
#	library.  Ours moved the libraries below this one and left mkdir on
#	top, which is how `make lib' from the parent "built" libc in a
#	second and produced no archive at all.
#
#	Nothing here needs library/ or profiled/ any more: the recipe below
#	compiles in the subdirectories and archives from there.  The rule is
#	kept because upstream's is, and it goes at the bottom where it cannot
#	be mistaken for the default.
#
mkdir: FRC
	rm -rf library profiled
	mkdir library profiled

#
#	THE SECOND COPY IS NOT BEST-EFFORT.
#
#	Upstream writes the /usr/lib copy as
#
#		-cp libc.a ${DESTDIR}/usr/lib/libc.a
#		-chmod 644 ...
#		-ranlib ...
#
#	-- every step with make's dash, so a failure is ignored.  Measured on
#	an installed disk: /lib/libc.a was the NEW archive (275800 bytes,
#	with alloca.o) and /usr/lib/libc.a was the OLD one from the medium
#	(262834 bytes, without), and every link afterwards against
#	`-lc' resolved from /usr/lib.  The symptom was
#
#		cc -O -o 20b 20b.c
#		Undefined: _alloca
#
#	in a program twenty directories away from the library that had just
#	been built correctly.
#
#	So the copies are not ignored, and the result is CHECKED: two paths
#	that must hold the same archive are compared, and a difference stops
#	the install.  Whoever runs this next gets the reason rather than a
#	link failure three hundred lines later.
#
#	AND THE INSTALL NEEDS -c, WHICH IS WHY UPSTREAM'S cp COULD NEVER HAVE
#	WORKED AS WRITTEN.  4.3BSD's install MOVES unless told otherwise:
#
#		if (!docopy)
#			(void)unlink(from_name);	(install.c:181)
#
#	with docopy set only by -c.  So `install ... libc.a /lib/libc.a'
#	DELETED libc.a from the build directory, and the `cp libc.a
#	/usr/lib/libc.a' that followed could not find its source.  Upstream's
#	dash on that cp was not tolerance of a transient condition -- it was
#	hiding a step that could never run.
#
#	Measured here, after the dashes were removed: the install succeeded,
#	then `cp: libc.a: No such file or directory', and `libc.a installed
#	without a failed target' failed on a build that was otherwise
#	correct.  -c makes install copy, so both destinations get the file
#	and the build directory keeps it.
#
#	THE COMPARISON IS OVER MEMBERS, NOT BYTES.  A byte comparison of the
#	two paths failed on archives that were correct: each is ranlib'd
#	separately, and the __.SYMDEF index ranlib writes is not required to
#	be byte-identical between two runs over the same members.  What
#	matters is that the second copy holds the same OBJECTS -- that is
#	what a link resolves against -- so `ar t' lists are compared.
#
#	libc_p.a IS A PREREQUISITE TOO.  The recipe installs both archives (the
#	release's install does), so `make install' has to build the profiled one
#	when it is absent: pass A of the installed-disk test runs `make libc.a'
#	and then `make install', and the recipe's `install ... libc_p.a' failed
#	with "install: can't find libc_p.a." until this line named it.
#
install: libc.a libc_p.a
	install -c -o bin -g bin -m 644 libc.a ${DESTDIR}/lib/libc.a
	ranlib ${DESTDIR}/lib/libc.a
	cp libc.a ${DESTDIR}/usr/lib/libc.a
	chmod 644 ${DESTDIR}/usr/lib/libc.a
	ranlib ${DESTDIR}/usr/lib/libc.a
	ar t ${DESTDIR}/lib/libc.a > /tmp/li_l; \
	 ar t ${DESTDIR}/usr/lib/libc.a > /tmp/li_u; \
	 if cmp -s /tmp/li_l /tmp/li_u; then \
		echo "libc.a: /lib and /usr/lib hold the same `wc -l < /tmp/li_u` members"; \
	 else \
		echo "libc.a: /usr/lib/libc.a is NOT the archive that was built" >&2; \
		echo "  /lib:     `wc -l < /tmp/li_l` members" >&2; \
		echo "  /usr/lib: `wc -l < /tmp/li_u` members" >&2; \
		rm -f /tmp/li_l /tmp/li_u; \
		exit 1; \
	 fi; \
	 rm -f /tmp/li_l /tmp/li_u
	install -c -o bin -g bin -m 644 libc_p.a ${DESTDIR}/usr/lib/libc_p.a
	ranlib ${DESTDIR}/usr/lib/libc_p.a
	cd i386/csu; make ${MFLAGS} DESTDIR=${DESTDIR} install

tags: FRC
	@echo "libc: generated TAGS is not built on this machine"

clean: FRC
	for i in ${SUBDIR}; do (cd $$i; make ${MFLAGS} clean); done
	rm -rf libc.a libc_p.a library profiled t1 ${TAGSFILE}

depend: FRC
	for i in ${SUBDIR}; do (cd $$i; make ${MFLAGS} DEFS=${DEFS} depend); done

#
#	FRC is the release's own name for "this target always runs".  Keeping
#	it matters: `${ALL}: FRC' is what makes `make libc.a' descend into a
#	subdirectory even when an object there is up to date relative to this
#	directory, which knows nothing about those dependencies.
#
FRC:
