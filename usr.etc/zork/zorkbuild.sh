#
#	zorkbuild.sh -- build mainframe ZORK on THIS machine.
#
#		zorkbuild.sh vax    <workdir>	the release's stock f77
#		zorkbuild.sh driver <workdir>	this port's /usr/bin/f77
#		zorkbuild.sh i386   <workdir>	the port's passes, linked by hand
#
#	Two modes because the two machines reach the compiler differently:
#	the VAX runs the release's own f77, which compiles and links in one
#	call, and the 386 target has to be reached FROM the VAX -- the build
#	guest -- where an f77 driver cannot run, because the driver is an i386
#	program.  So that mode feeds the VAX-built passes straight into as and
#	ld: pass 1, then f1, then as, then one ld, which is the same recipe
#	runner.sh uses for every Fortran test.
#
#	THE DRIVER IS NOT MISSING.  F6 is done and the gate proves it every
#	commit -- `CHECK OK: f77 compiles and links a two-file program on an
#	installed disk` -- so on an actual i386 machine /usr/bin/f77 is the
#	natural way in.  This script does not use it only because it runs on
#	the VAX.  (This paragraph used to say the driver did not exist and F6
#	was open.  That was true when written and went stale; see README in
#	f77.i386.)
#
#	The SOURCE and the OUTPUT are the same either way; only the invocation
#	differs.  Since ZORK has no floating point at all (checked: no
#	REAL/DOUBLE/COMPLEX declaration in any file), the two binaries must
#	print the same text, which is what makes building both worth doing.
#
#	WHY THE SOURCE IS TRANSFORMED HERE AND NOT SHIPPED TRANSFORMED.
#	Four things in the upstream text are outside what these compilers
#	accept, and each is fixed by a mechanical rewrite (the table is in
#	vax386/ZORK.md).  Doing it in this script rather than on the host means
#	a person sitting at either machine can type one command and get a game,
#	with no Python and no outside help -- and the tree keeps the upstream
#	bytes untouched, so the rewrite stays auditable against its original.
#
#	The rewrite is by sed and awk because both are on the medium and both
#	are enough.  It was checked byte-for-byte against an independent
#	Python implementation of the same four rules over all 34 files; the
#	only difference is that sed adds a final newline to dmain.for, which
#	upstream omits and a compiler prefers.
#
#	AFTER the rewrite the script REFUSES to continue if any untranslated
#	construct is left.  That is the point of the residue test at the end:
#	a rule that silently stops matching, because upstream changed, would
#	otherwise produce a binary that runs and prints the wrong thing.
#

#
#	DEFAULTS ARE SET WITH [ -z ], NOT ${VAR-default}.  This guest's sh does
#	not implement the default-value form: with ${AS-/usr/src/bin/as/as.i386/as}
#	in this file, $AS expanded to fourteen bytes of binary and the assembler
#	was reported as "...: not found" with the name unreadable.  runner.sh --
#	18 thousand lines that run on this same shell -- uses the idiom ZERO
#	times and the [ -z ] form throughout, which is the clue that was there
#	all along.
#
#
#	THE SOURCES ARE BESIDE THIS SCRIPT, so that is the default.
#
#	It used to be /usr/src/usr.etc/zork, which is right for a gate run
#	where the whole tree is on the tape -- and wrong everywhere else.  A
#	person who copies the sources somewhere and types the command gets
#	"zorkbuild: no /usr/src/usr.etc/zork", which names a directory they
#	never had.  Measured, from the documented procedure on the i386:
#	the sources were in the current directory and the build refused.
#
#	$0 is this script's path, so its directory IS the source directory in
#	every arrangement: the tree, /zork on a boot medium, or a copy in
#	/tmp.  SRCDIR= still overrides, which is what the gate uses to keep
#	the build out of the tree.
#
case "$0" in
*/*)	SRCDIR0=`echo "$0" | sed -e 's|/[^/]*$||'` ;;
*)	SRCDIR0=. ;;
esac
[ -z "$SRCDIR0" ] && SRCDIR0=/
[ -z "$SRCDIR" ] && SRCDIR=$SRCDIR0

#
#	THE PATH IS MADE ONE COMPONENT AT A TIME, because this guest's mkdir has
#	no -p.  bin/mkdir.c is 26 lines of a loop over argv around mkdir(2), so
#	"mkdir -p /a/b/c" tries to create a directory literally named "-p" and
#	then fails on /a/b/c with ENOENT -- and redirecting stderr makes that
#	silent, which is how the first run of this stage reported "does not
#	build" with no reason at all.
#
#	NO SHELL FUNCTION DOES THIS, and that is the second thing learned here:
#	this guest's sh rejects a function definition outright ("syntax error at
#	line 54: ( unexpected"), and runner.sh -- the other script that runs on
#	this machine -- defines none.  A loop over a list of directories is the
#	portable spelling and needs no function.
#
MODE=$1
WORK=$2
if [ "x$MODE" = "x" ] || [ "x$WORK" = "x" ]; then
	echo "usage: zorkbuild.sh i386|vax <workdir>" >&2
	exit 2
fi
if [ ! -d "$SRCDIR" ]; then
	echo "zorkbuild: no $SRCDIR" >&2
	exit 2
fi

SRC=$WORK/src
OBJ=$WORK/obj
rm -rf "$WORK"
#
#	One mkdir per component, deepest last.  Creating a component that
#	already exists fails with EEXIST and is ignored.
#
for _d in "$WORK" "$SRC" "$OBJ"; do
	_p=
	for _c in `echo "$_d" | sed -e 's|/| |g'`; do
		_p="$_p/$_c"
		mkdir "$_p" 2>/dev/null
	done
done
if [ ! -d "$SRC" ] || [ ! -d "$OBJ" ]; then
	echo "zorkbuild: cannot create $SRC and $OBJ" >&2
	exit 1
fi

#
#	1. The rewrite.
#
#		d) the data path.  Upstream opens its text base at an ABSOLUTE
#		   path, /usr/share/games/dungeon/..., because the GNU-era
#		   distribution installed it there.  The DIRECTORY is dropped
#		   rather than changed: the game runs from the directory that
#		   holds its data, so a bare `dindx.dat' is enough, and there is
#		   nothing to install, no directory to create and no copy to
#		   make.  Both machines open a relative name the same way.
#		e) \xHH -> the byte, in zhex.awk.  The one step sed cannot do.
#		f) the single BOZ constant that is not in a DATA statement, in
#		   zmaxint.awk.
#
#	EVERY .for IN THE DIRECTORY IS REWRITTEN, and there are 33 of them: the
#	upstream corpus and nothing else.  The one routine the port has to add
#	is itime_.c, which is C, so no rewrite rule can touch it.
#
#
#	THE WHOLE REWRITE, and it is down to one sed rule and two awk programs.
#	Anything more than this was tried and then removed -- vax386/
#	ZORK-REVIEW.md has the audit, and vax386/ZORK-WHY.md the explanation.
#
#		THE DIRECTORY IS DROPPED, NOT CHANGED -- see (d) above.
#		e) \xHH -> the byte, in zhex.awk.  The one step sed cannot do.
#		f) the single BOZ constant that is not in a DATA statement, in
#		   zmaxint.awk.
#
#	THREE RULES LEFT THIS SCRIPT FOR THE COMPILER, which is where they
#	belonged.  `D10 FORMAT(...)' as a debug line, '20000'O as a BOZ
#	constant, and IAND/IOR/IEOR as intrinsic names are all FORTRAN 77 --
#	the standard, not an extension -- and f77pass1 now reads all three:
#
#		lex.c		a D in column 1 is a comment (80 lines, 25 with
#				a statement label);
#		lex.c		'20000'O and its X, Z and B spellings, accepted
#				in a DATA statement next to the leading form
#				(362 constants);
#		intr.c		IAND, IOR, IEOR alongside AND, OR, XOR, which
#				are the same opcodes (325 calls).
#
#	Rewriting 33 files to hide three gaps in a front end was the wrong
#	shape: it made the build depend on a sed script staying in step with
#	the corpus, and it meant a person compiling anything else in this
#	dialect hit the same wall.  The rules were removed from here only
#	after the front end learned them.
#
#	THE PATTERNS REQUIRE THE LEADING I (or the trailing quote), so .AND.,
#	.OR., .NOT. and ordinary names are never touched.
#
nf=0
for f in $SRCDIR/*.for; do
	[ -f "$f" ] || continue
	b=`echo $f | sed -e 's|.*/||' -e 's|\.for$|\.f|'`
	sed -e 's|/usr/share/games/dungeon/||g' \
	    "$f" | awk -f $SRCDIR/zhex.awk \
		  | awk -f $SRCDIR/zmaxint.awk > "$SRC/$b" || exit 1
	#
	#	THE ORACLE'S FRONT END NEEDS THREE MORE REWRITES; OURS DOES NOT.
	#
	#	A D in column 1 as a comment, a trailing BOZ constant and
	#	IAND/IOR/IEOR are FORTRAN 77, and f77pass1 reads all three now
	#	(lex.c and intr.c).  The RELEASE's f77 -- the oracle this build
	#	compares against -- does not, and must not be changed: it is the
	#	reference.  So the rules apply only when building with it.
	#
	#	That is the whole point of doing this in the compiler rather
	#	than here: the two builds no longer have to be told different
	#	things about the same source, except where the reference really
	#	is older.
	#
	if [ "$MODE" = "vax" ]; then
		sed -e 's/^[Dd]/C/' \
		    -e "s/'\\([0-9A-Fa-f][0-9A-Fa-f]*\\)'[Oo]/O'\\1'/g" \
		    -e "s/'\\([0-9A-Fa-f][0-9A-Fa-f]*\\)'[Xx]/Z'\\1'/g" \
		    -e "s/'\\([0-9A-Fa-f][0-9A-Fa-f]*\\)'[Zz]/Z'\\1'/g" \
		    -e "s/'\\([0-9A-Fa-f][0-9A-Fa-f]*\\)'[Bb]/B'\\1'/g" \
		    -e 's/[Ii][Aa][Nn][Dd](/AND(/g' \
		    -e 's/[Ii][Oo][Rr](/OR(/g' \
		    -e 's/[Ii][Ee][Oo][Rr](/XOR(/g' \
		    "$SRC/$b" > "$SRC/$b.oracle" || exit 1
		mv "$SRC/$b.oracle" "$SRC/$b" || exit 1
	fi
	#
	#	If pass 1 complains about rtim, this dump is how the host sees
	#	WHAT the guest actually compiled: the transformed source lives
	#	only in /usr/tmp on the guest unless it is copied home.
	#
	case $b in
	rtim.f) sed -n '1,40p' "$SRC/$b" > "$WORK/rtim-transformed.txt" ;;
	esac
	nf=`expr $nf + 1`
done
if [ "$nf" != 33 ]; then
	echo "zorkbuild: found $nf .for files, expected 33" >&2
	exit 1
fi
if [ ! -f "$SRCDIR/itime_.c" ]; then
	echo "zorkbuild: no itime_.c -- the game's clock routine" >&2
	exit 1
fi

#
#	The include files and the text base sit BESIDE the sources: this
#	compiler resolves include 'x.h'' against the including file's
#	directory, and the game opens its .dat by absolute path at run time,
#	so only the .h files are needed here.  They are copied with cp rather
#	than rewritten.
#
cp $SRCDIR/*.h "$SRC/" 2>/dev/null
#
#	And itime_.c, which is C and so is copied rather than rewritten.
#
cp $SRCDIR/itime_.c "$SRC/itime_.c" || exit 1

#
#	2. The residue test -- before anything is compiled.
#
#		Each pattern below is one the rewrite above is supposed to have
#		removed.  If any survives, the rewrite is stale and the build
#		stops, naming the file and the line.
#
#
#	THE RESIDUE TEST -- with sed, not grep.
#
#	Three attempts to write this with grep cost three gate runs, and the
#	reason is worth recording because it is not obvious:
#
#	  * `grep -E' and `grep -F' do not exist here.  This guest's grep is
#	    ucb/grep/egrep.c, usage `grep [-bchilnosvwy] [-e] pattern file'.
#	    Both tests therefore exited with an error which went to /dev/null,
#	    so the check silently did nothing on every run -- a check that
#	    never runs reads exactly like one that passed.
#
#	  * `grep -e PATTERN' does not work either.  In that program `-e'
#	    sets the pattern from optarg, but the option string gives it no
#	    argument, so optarg is NULL: the pattern stayed on the command
#	    line as a FILE name and grep searched for the empty pattern.  It
#	    matched every line, so the residue test refused EVERY build --
#	    a false positive, which is a different failure but no better.
#
#	sed's basic regular expressions demonstrably work here: the whole
#	rewrite above is sed.  So the test uses sed to print the offending
#	lines, and `-s' on the output file is what decides.
#
bad=0
for f in $SRC/*.f; do
	#
	#	THE DIALECT PATTERNS ARE CHECKED ONLY FOR THE ORACLE, because
	#	only the oracle's build rewrites them.  Ours reads them.
	#
	if [ "$MODE" = "vax" ]; then
		sed -n -e "/'[0-9A-Fa-f][0-9A-Fa-f]*'[Oo]/p" \
		       -e "/'[0-9A-Fa-f][0-9A-Fa-f]*'[Xx]/p" \
		       -e "/'[0-9A-Fa-f][0-9A-Fa-f]*'[Bb]/p" \
		       -e "/[Ii][Aa][Nn][Dd](/p" -e "/[Ii][Oo][Rr](/p" \
		       -e "/[Ii][Ee][Oo][Rr](/p" \
		       -e "/^[Dd]/p" \
		       -e "/\\\\x/p" \
		       -e "/\\/usr\\/share\\/games\\/dungeon\\//p" \
		       "$f" > "$OBJ/res"
	else
		sed -n -e "/\\\\x/p" \
		       -e "/\\/usr\\/share\\/games\\/dungeon\\//p" \
		       "$f" > "$OBJ/res"
	fi
	if [ -s "$OBJ/res" ]; then
		echo "zorkbuild: untranslated construct survived in $f:" >&2
		sed -e 's/^/    /' "$OBJ/res" >&2
		bad=1
	fi
done
if [ "$bad" != 0 ]; then
	echo "zorkbuild: refusing to build -- the rewrite did not cover the source" >&2
	exit 1
fi
echo "zorkbuild: rewrite clean (no \\x, no absolute data path)"

#
#	3. Compile and link.
#
if [ "$MODE" = "vax" ] || [ "$MODE" = "driver" ]; then
	#
	#	"vax" AND "driver" ARE THE SAME PATH, and differ only in which
	#	f77 is the default, because that is the whole difference:
	#
	#		vax     the release's stock f77 -- on the build guest that is
	#		        the ORACLE, whatever `f77' resolves to there
	#		driver  this port's own /usr/bin/f77, on a machine that IS
	#		        i386 -- what a user on an installed disk types
	#
	#	The "i386" mode further down is the one that is NOT a driver: it
	#	exists because the cross build runs on a VAX, where an i386 driver
	#	cannot execute, so the passes are driven by hand instead.
	#
	#	The release's driver, one call, all sources.  F77 overrides the
	#	path so runner.sh can point at the oracle it built in
	#	/usr/tmp/f77oracle, and a person can just leave it alone and use
	#	whatever f77' is on their PATH.
	#
	if [ "$MODE" = "driver" ]; then
		F770=/usr/bin/f77
	else
		F770=f77
	fi
	[ -z "$F77" ] && F77=$F770
	echo "zorkbuild: $MODE build -- $F77 over $nf upstream files"
	#
	#	AND itime_, WHICH IS C.  Mainframe ZORK calls CALL ITIME(TARRAY);
	#	4.3BSD ships that routine in usr.lib/libU77 and the port does not
	#	build that library, so the one file is compiled here with the
	#	machine's own cc and linked in.  f77 takes .o files alongside its
	#	own, which is how the release's own Makefiles mix the two.
	#
	echo "zorkbuild: cc -c itime_.c"
	CC0=cc
	[ -z "$CC" ] && CC=$CC0
	( cd "$SRC" && $CC -c itime_.c -o itime.o ) \
		> "$WORK/cc.log" 2>&1
	if [ ! -f "$SRC/itime.o" ]; then
		echo "zorkbuild: cc could not compile itime_.c:" >&2
		cat "$WORK/cc.log" >&2
		exit 1
	fi
	(
		cd "$SRC" && $F77 -o "$WORK/dungeon" *.f itime.o
	) > "$WORK/build.log" 2>&1
	#
	#	NOT `[ -x ]'.  This guest's test(1) has no -x, and two arguments
	#	to it are an error -- "test: too many arguments", which made a
	#	SUCCESSFUL VAX build report itself as failed while the binary sat
	#	there at 404523 bytes.  `[ -f ]' is all this needs: f77 either
	#	wrote the file or it did not.
	#
	if [ $? != 0 ] || [ ! -f "$WORK/dungeon" ]; then
		echo "zorkbuild: the $MODE build failed -- the last lines of the log:" >&2
		#
		#	THE TAIL, not the head.  The first twenty lines of a failed
		#	driver run are the successfully compiled programs, and that
		#	is what the first version printed: twenty lines of
		#	"Warning: local variable never used" and no error at all.
		#
		tail -20 "$WORK/build.log" >&2
		exit 1
	fi
	echo "zorkbuild: $WORK/dungeon"
	exit 0
fi

if [ "$MODE" != "i386" ]; then
	echo "zorkbuild: unknown mode $MODE" >&2
	exit 2
fi

#
#	The port's passes, by hand -- the recipe runner.sh uses, and the
#	reason it is hand-written rather than one f77 call is that this mode
#	builds on the VAX for the i386, and the i386 driver cannot run there.
#	LIBDIR is where the Fortran libraries were
#	built: runner.sh keeps them in /usr/tmp/results/lib, an installed
#	system has them in /usr/lib, so it is overridable.
#
F77P10=/usr/src/usr.bin/f77/f77.i386/f77pass1
F10=/usr/src/lib/pcc/pcc.i386/f1
AS0=/usr/src/bin/as/as.i386/as
LD0=/usr/src/bin/ld.i386/ld
LIBDIR0=/usr/tmp/results/lib
[ -z "$F77P1" ] && F77P1=$F77P10
[ -z "$F1" ] && F1=$F10
[ -z "$AS" ] && AS=$AS0
[ -z "$LD" ] && LD=$LD0
[ -z "$LIBDIR" ] && LIBDIR=$LIBDIR0

#
#	And say what was resolved.  A wrong path here is otherwise one unreadable
#	line in a log on another machine.
#
echo "zorkbuild: f77pass1 $F77P1"
echo "zorkbuild: f1       $F1"
echo "zorkbuild: as       $AS"
echo "zorkbuild: ld       $LD"
echo "zorkbuild: libs     $LIBDIR"

#
#	AS and LD are NOT in this list: they are chosen below by running them,
#	and naming a path that does not exist here would refuse a machine whose
#	assembler lives somewhere else.
#
for p in "$F77P1/f77pass1" "$F1" \
	 "$LIBDIR/libF77.a" "$LIBDIR/libI77.a" "$LIBDIR/libc.a"; do
	if [ ! -f "$p" ]; then
		echo "zorkbuild: missing $p" >&2
		exit 1
	fi
done

#
#	f1 and f77pass1 are run by cd-ing to their directory and naming them
#	without a path, which is how runner.sh does it and what works: f1 opens
#	tables beside itself, so the cd is not cosmetic.
#
#	THE DIRECTORY IS SPLIT WITH sed, NOT dirname, because this system HAS NO
#	dirname(1): the release's usr.bin carries basename.c and no dirname at
#	all, and the first run died with "dirname: not found" and then reported
#	the f1 failure it caused.  basename does exist, but using sed for both
#	keeps the pair symmetric and needs nothing off a PATH.
#
#
#	TARGETFLAGS is what runner.sh passes to cpp so the headers select the
#	i386 machine.  Set here too, because a person running this script by
#	hand has not inherited it.
#
[ -z "$TARGETFLAGS" ] && TARGETFLAGS="-Uvax -Utahoe -Di386"

F1DIR=`echo $F1 | sed -e 's|/[^/]*$||'`
F1NAME=`echo $F1 | sed -e 's|.*/||'`

#
#	FINDING AN ASSEMBLER THAT THIS MACHINE CAN ACTUALLY RUN.
#
#	The port has two: the one the guest's own `make' builds in
#	/usr/src/bin/as/as.i386, and the cross-built one the medium keeps in
#	/bin.  Both are supposed to be i386-emitting assemblers that run on a
#	VAX, and only one of them is runnable at any given moment -- the first
#	attempt at this used the first and was told "not found" about a file
#	`ls' had just listed as present and executable, because this shell
#	reports ENOEXEC by reading the binary as a SCRIPT and naming its first
#	bytes as the missing command.
#
#	So each candidate is RUN, not inspected, and the first that survives a
#	trivial thing is the one used.  The same is done for ld.  The chosen
#	paths are printed, so a log from another machine says which pair
#	worked.
#
#
#	A real test, not an inspection: one tiny assembly file through the
#	candidate assembler, and an exit status of 0.  A file that exists and
#	is executable is not the same as a file this kernel will run.
#
#
#	Written with echo, because this guest has no printf(1) either -- the
#	instructions are the first four lines of f77as.s, which every assembler
#	in the port is known to accept.
#
_pt='	'
echo "${_pt}.text"          >  "$WORK/probe.s"
echo "${_pt}.globl probe"   >> "$WORK/probe.s"
echo "probe:"               >> "$WORK/probe.s"
echo "${_pt}pushl${_pt}%ebp" >> "$WORK/probe.s"
echo "${_pt}movl${_pt}%esp,%ebp" >> "$WORK/probe.s"
echo "${_pt}ret"            >> "$WORK/probe.s"
#
#	THE ASSEMBLER AND LINKER ARE RUN AS ./name AFTER A cd, which is the one
#	form proved to work on this machine.  Two things were measured here and
#	neither was guessable:
#
#	  * THE LITERAL PATH WORKS: /usr/src/bin/as/as.i386/as -o ... succeeds.
#	  * THE SAME PATH HELD IN A VARIABLE DOES NOT: "$AS" -o ... is reported
#	    as "not found" about a file `ls' lists as present and executable,
#	    because this shell answers ENOEXEC by reading the binary as a
#	    SCRIPT and naming its first bytes as the missing command.
#
#	But `cd $dir && ./"$name"' DOES work -- that is how f1 is run a few
#	lines below, and that is how runner.sh runs every one of its tools.
#	So the same shape is used here, which also means AS and LD stay
#	overridable instead of being frozen to a literal.
#
ASDIR=`echo $AS | sed -e 's|/[^/]*$||'`
ASNAME=`echo $AS | sed -e 's|.*/||'`
LDDIR=`echo $LD | sed -e 's|/[^/]*$||'`
LDNAME=`echo $LD | sed -e 's|.*/||'`

#
#	A real test, not an inspection: one tiny file through the candidate
#	assembler.  The instructions are the first lines of f77as.s, which
#	every assembler in the port is known to accept, and they are written
#	with echo because this guest has no printf(1) either.
#
_pt='	'
echo "${_pt}.text"               >  "$WORK/probe.s"
echo "${_pt}.globl probe"        >> "$WORK/probe.s"
echo "probe:"                    >> "$WORK/probe.s"
echo "${_pt}pushl${_pt}%ebp"     >> "$WORK/probe.s"
echo "${_pt}movl${_pt}%esp,%ebp" >> "$WORK/probe.s"
echo "${_pt}ret"                 >> "$WORK/probe.s"

ASOK=
for _c in "/usr/src/bin/as/as.i386 as" "/bin as" \
	  "/usr/tmp/results/bin as"; do
	_a=`echo $_c | sed -e 's| .*||'`
	_n=`echo $_c | sed -e 's|.* ||'`
	[ -f "$_a/$_n" ] || continue
	echo "zorkbuild: assembling the probe with $_a/$_n"
	if ( cd "$_a" && ./"$_n" -o "$WORK/probe.o" "$WORK/probe.s" ) \
	     < /dev/null > "$WORK/probe.aerr" 2>&1 && [ -s "$WORK/probe.o" ]; then
		ASDIR=$_a
		ASNAME=$_n
		ASOK=yes
		echo "zorkbuild: probe ok"
		break
	fi
	echo "zorkbuild: probe failed"
	sed -e 's/^/    /' "$WORK/probe.aerr" 2>/dev/null | head -4
done
if [ -z "$ASOK" ]; then
	echo "zorkbuild: no assembler on this machine will assemble anything" >&2
	exit 1
fi
echo "zorkbuild: assembler $ASDIR/$ASNAME"

LDOK=
for _c in "/usr/src/bin/ld.i386 ld" "/bin ld" "/usr/tmp/results/bin ld"; do
	_a=`echo $_c | sed -e 's| .*||'`
	_n=`echo $_c | sed -e 's|.* ||'`
	[ -f "$_a/$_n" ] || continue
	echo "zorkbuild: linking the probe with $_a/$_n"
	if ( cd "$_a" && ./"$_n" -n -e probe -o "$WORK/probe.out" \
		"$WORK/probe.o" ) < /dev/null > "$WORK/probe.lerr" 2>&1 \
	   && [ -s "$WORK/probe.out" ]; then
		LDDIR=$_a
		LDNAME=$_n
		LDOK=yes
		echo "zorkbuild: probe ok"
		break
	fi
	echo "zorkbuild: probe failed"
	sed -e 's/^/    /' "$WORK/probe.lerr" 2>/dev/null | head -4
done
if [ -z "$LDOK" ]; then
	echo "zorkbuild: no linker on this machine will link anything" >&2
	exit 1
fi
echo "zorkbuild: linker $LDDIR/$LDNAME"

objs=
for f in $SRC/*.f; do
	b=`echo $f | sed -e 's|.*/||' -e 's|\.f$||'`
	(
		cd "$F77P1" && ./f77pass1 "$f" \
			"$OBJ/$b.asm" "$OBJ/$b.init" "$OBJ/$b.text"
	) > "$OBJ/$b.p1log" 2>&1
	if [ $? != 0 ]; then
		echo "zorkbuild: pass 1 rejected $b" >&2
		sed -n '1,10p' "$OBJ/$b.p1log" >&2
		exit 1
	fi
	( cd "$F1DIR" && ./"$F1NAME" "$OBJ/$b.text" ) \
		> "$OBJ/$b.s" 2> "$OBJ/$b.f1log"
	if [ $? != 0 ]; then
		echo "zorkbuild: f1 failed on $b" >&2
		sed -n '1,10p' "$OBJ/$b.f1log" >&2
		exit 1
	fi
	cat "$OBJ/$b.asm" "$OBJ/$b.init" "$OBJ/$b.s" > "$OBJ/$b.all"
	( cd "$ASDIR" && ./"$ASNAME" -o "$OBJ/$b.o" "$OBJ/$b.all" ) \
		< /dev/null > "$OBJ/$b.aslog" 2>&1
	if [ $? != 0 ]; then
		echo "zorkbuild: $b does not assemble" >&2
		sed -n '1,10p' "$OBJ/$b.aslog" >&2
		exit 1
	fi
	objs="$objs $OBJ/$b.o"
done

#
#	AND itime_, WHICH IS C, by the port's own chain -- cpp, ccom, as.  The
#	game calls CALL ITIME(TARRAY); 4.3BSD ships it in libU77 and this port
#	does not build that library, so the one file is compiled here.  Its two
#	libc dependencies, time and localtime, are both in the libc linked
#	below.  TARGETFLAGS is the same variable runner.sh passes to cpp.
#
echo "zorkbuild: itime_.c through cpp, ccom, as"
/lib/cpp $TARGETFLAGS -I/usr/include -I/usr/src/sys/h "$SRCDIR/itime_.c" \
	> "$OBJ/itime.i" 2> "$OBJ/itime.cpperr"
/usr/src/lib/pcc/pcc.i386/ccom "$OBJ/itime.i" \
	> "$OBJ/itime.s" 2> "$OBJ/itime.ccomerr"
( cd "$ASDIR" && ./"$ASNAME" -o "$OBJ/itime.o" "$OBJ/itime.s" ) \
	< /dev/null > "$OBJ/itime.aserr" 2>&1
if [ ! -f "$OBJ/itime.o" ]; then
	echo "zorkbuild: could not build itime_.o:" >&2
	sed -n '1,8p' "$OBJ/itime.cpperr" "$OBJ/itime.ccomerr" \
		"$OBJ/itime.aserr" 2>/dev/null >&2
	exit 1
fi

#
#	The link order is the release's: crt0 supplies start', then the
#	program, then libF77 (main and _MAIN_'s caller), libI77, libm, libc.
#
( cd "$LDDIR" && ./"$LDNAME" -n -e start -T 40000000 -o "$WORK/dungeon" \
	/usr/src/lib/libc/i386/csu/crt0.o \
	$objs "$OBJ/itime.o" \
	"$LIBDIR/libF77.a" "$LIBDIR/libI77.a" \
	"$LIBDIR/libm.a" "$LIBDIR/libc.a" ) \
	> "$WORK/link.log" 2>&1
if [ $? != 0 ]; then
	echo "zorkbuild: the link failed:" >&2
	sed -n '1,20p' "$WORK/link.log" >&2
	exit 1
fi
echo "zorkbuild: $WORK/dungeon"
exit 0
