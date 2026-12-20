#
# /fcvs/run -- the FCVS stage, as the guest runs it.
#
#	The corpus has already been copied into the current directory by
#	fcvsinit, which is also where the count of it was printed.  This script
#	does the one thing left that the C program cannot: set the compiler the
#	driver should use, and run it.
#
#	FC and FFLAGS are exported because the generated driver expands
#	`${FC} ${FFLAGS}' itself -- that is how the release lets a broken pass be
#	swapped out without reinstalling, and keeping it means the same driver
#	can be pointed at -T1/-T2 during bring-up.
#
#	NO `wc', `tr' OR `cp' HERE.  They are not on this medium, and using them
#	is what turned "0 files staged" into a blank line and then into 51
#	compile failures that read like a broken compiler.  Anything this script
#	needs to count, it gets from the program that counted it.
#
#	FCVS-SUITE-END prints just before FCVS-END, so a run cut short can be
#	told from a run whose script finished and lost its last line.
#

echo "FCVS-SUITE-START"

FC=/usr/bin/f77
FFLAGS=-Ns500
export FC FFLAGS

#
# Run the driver.  Its own output -- the -page- banners and every program's
# console text -- IS the report, and it goes to stdout where the gate
# captures it.  No summarising: the comparison happens on the host, with
# tools/fcvs.py, against tests.exp.
#
sh /fcvs/driver 2>&1

#
# FCVS-DIAG -- why a program that produced no checks did so.
#
#	A compile failure prints one line from the driver and nothing else, and
#	"assembler error" alone costs a boot to interpret.  So for each program
#	that produced NO output, recompile it with -S and show the assembler's
#	own complaint plus the lines it is complaining about.
#
#	Three programs for most runs; each is one compile against an already
#	warm compiler, so this is a few seconds, not a few minutes.  The list is
#	read from what the driver actually ran, not hard-coded, so it stays
#	right when the failures change.
#
#
# FCVS-DIAG -- why a program that produced no checks did so.
#
#	sed, grep and expr only.  `wc', `head', `tr' and `cp' are NOT on this
#	medium, and `awk' IS but disagrees with the host's on the same input --
#	it returned 0 for a largest-frame measurement that the host's returned
#	120 for.  An instrument that disagrees with itself is worse than one that
#	is absent, so nothing here depends on awk either.
#
#	Two questions, because the failures are two kinds:
#
#	  assembler error   re-assemble with -S and show the complaint plus the
#	                    assembly around it
#	  ran and died      report the frame sizes and the call count.  A stack
#	                    overflow with no recursion means a FRAME is wrong,
#	                    and `.set LF<n>,<size>' is that frame in bytes.
#
#
#	AND DELETE THE .s FIRST.  A .s left behind by an earlier run would let
#	this loop report an ASSEMBLY THAT IS NOT THIS COMPILER'S, and there is no
#	way to tell the two apart by looking at the file.  os.img is rebuilt, but
#	/tmp on it has come back with a mixture of this run's and last run's
#	files, so "it is there" is not evidence that "it is fresh".
#
echo "FCVS-DIAG: /tmp before diagnostics:"
/bin/ls /tmp | sed -n '1,6p' | sed -e 's/^/    /'
/bin/ls /tmp | sed -n '$=' | sed -e 's/^/    entries: /'
#
#	fm080 IS IN THE LIST because it is 15 of the 23 wrong answers, and the
#	first one decodes: test 674 wants 1015 and gets 1001, a difference of 14,
#	which is exactly the two ARRAY-ELEMENT arguments (a 1-D at (2) and a 2-D
#	at (1,3)) and not the two scalars.  So the defect is element addressing
#	through a dummy argument, and the assembly is the place to see it.
#	It compiles, so -S will produce a .s.
#
#
#	fs081 IS A CALLEE, and it is here because fm080's failure is INSIDE it.
#	Measured from fm080's own report: `iddn10(2) = ivon02 + 40' left
#	iadn1a(2) at 4 and put the 40 into iadn1a(3) instead -- so a STORE to a
#	dummy array element landed one element too high, while the LOAD of the
#	same element in the same routine read correctly.  fm080.s shows the
#	CALLER is right: it pushes v.25 with 4 at +4 and 8 at +8, which is
#	Fortran's (2) and (3) of iadn1a exactly.  So the defect is the callee.
#
#
#	fs082 AND fs083 ARE THE REAL-VALUED CALLEES, and they are here because
#	fm080's 685 and 690 turn a REAL function result into 0: 4.0 + 200.0 +
#	2.85 + 102.68 is 309.53, and the test wants 309.  The caller's half is
#	known-good -- it does `fstps -64(%ebp)' then `fistpl', which is a
#	correct single-to-integer conversion -- so the value arriving in st(0)
#	is what to look at, and that is the callee's epilogue.
#
#
#	fm097 IS A VALUE FAILURE, not a crash: it runs to completion, 27 checks
#	pass, and only the INTRSPEC intrinsics called BY ADDRESS are wrong --
#	`rvcomp = aint(38.2)' gives 0.0 where 38.0 belongs.  That is a different
#	emission path from the `othername' calls (sqrt/exp/log) fixed earlier,
#	so it needs its own reading of the code.
#
#
#	ONLY THE PROGRAMS THIS HALF RAN.  The corpus is split across two boots
#	and each carries every .f file, so a fixed list would recompile all nine
#	diagnostic subjects on both -- doubling the one part of the stage that
#	is not the suite itself, which is what pushed it past BOOTMAX in the
#	first place.  The driver is the authority on what ran: grep it.
#
for _t in fm020 fm060 fm062 fm080 fm097 fm099 fs081 fs082 fs083; do
	#
	#	Match the compile INPUT, not the testing banner: fs081/fs082/fs083
	#	are subroutines, linked into fm080's group, and never get a
	#	banner of their own.  A banner-only test skips exactly the three
	#	callees the fm080 diagnosis depends on.
	#
	#
	#	NO `grep -q' -- THIS SHELL'S GREP DOES NOT HAVE IT.
	#
	#	Two versions of this line failed before I looked the flag up.
	#	The first used a bracket expression with a literal tab and
	#	matched nothing; the second was a plain pattern but still had
	#	`-q', which this grep rejects with a usage error, so `|| continue'
	#	fired for all nine programs and the diagnostic printed its header
	#	and then nothing at all -- twice, in two different runs, reading
	#	as "nothing to diagnose" about a half that had just failed checks.
	#
	#	MISCTODO has listed "grep has no -q, no -A" as a hard-won fact for
	#	months.  I wrote the flag anyway, twice, because it is what I would
	#	have typed on the host.  The redirect is the portable form: grep's
	#	EXIT STATUS still says found or not, and the output goes nowhere.
	#
	grep "$_t\.f" /fcvs/driver >/dev/null 2>&1 || continue
	rm -f $_t.s
	if [ ! -f $_t.f ]; then
		echo "FCVS-DIAG $_t: NO SOURCE $_t.f -- cannot recompile, and any"
		echo "FCVS-DIAG $_t: $_t.s lying about is from an earlier run, so it"
		echo "FCVS-DIAG $_t: is NOT evidence and is not read."
		continue
	fi
	/usr/bin/f77 -S $_t.f >/dev/null 2>&1
	if [ ! -f $_t.s ]; then
		echo "FCVS-DIAG $_t: -S produced no $_t.s (compile failed)"
		continue
	fi

	_as=`/bin/as -o /tmp/_d.o $_t.s 2>&1 | sed -n '1,3p'`
	_ln=`echo "$_as" | sed -n 's/.*line \([0-9]*\):.*/\1/p' | sed -n '1p'`
	if [ -n "$_ln" ]; then
		echo "FCVS-DIAG $_t: assembler error at line $_ln"
		_lo=`expr $_ln - 3`
		_hi=`expr $_ln + 1`
		sed -n "${_lo},${_hi}p" $_t.s | sed -e 's/^/    /'
		continue
	fi

	_ncall=`grep -c 'call' $_t.s`
	_naddl=`grep -c 'addl.*%esp' $_t.s`
	_npop=`grep -c 'popl' $_t.s`
	#
	#	The largest frame, with sed and expr and NO awk.
	#	Host awk gets 120 from these lines; the guest's did not, and an
	#	instrument that disagrees with itself is worse than none.  sed
	#	and expr are already proven here.
	#
	_big=0
	for _v in `sed -n 's/.*LF[0-9][0-9]*, *\([0-9][0-9]*\).*/\1/p' $_t.s`; do
		[ "$_v" -gt "$_big" ] && _big=$_v
	done
	_nset=`grep -c 'set.*LF' $_t.s`
	echo "FCVS-DIAG $_t: frames $_nset, largest $_big bytes, calls $_ncall, addl-esp $_naddl, popl $_npop"
	grep 'set.*LF' $_t.s | sed -n '1,2p' | sed -e 's/^/    SET: /'
	#
	#	THE CALL TARGETS, and the code around the LAST call.
	#
	#	fm020 passes tests 553-561 and dies at 562, which is the first
	#	statement function using sqrt/float/** -- so the interesting code
	#	is at the END of the assembly, and the last call is near it.
	#	A bounded window beats the whole file: this has to come back over
	#	the console.
	#
	#	NO uniq ON THIS MEDIUM.  `sort | uniq -c` printed nothing at all and
	#	looked like "this program calls nothing".  Plain sort: repetitions
	#	are the call counts, and a library name that shows up 500 times is
	#	exactly the signal.
	#
	#	DISTINCT call targets with counts.  `sort | sed -n 1,24p` printed
	#	twenty-four alphabetic copies of `_do_fio` and told me nothing; and
	#	there is no `uniq` here.  Collapse runs in shell instead -- a self
	#	call is the single thing that explains 8MB from one frame.
	#
	#	A `{ ... }` GROUP AS A PIPELINE SINK DOES NOT WORK HERE.  The
	#	version above it printed the two headers and then nothing at all --
	#	no targets, no count -- on a file `grep -c call` says has 185 calls.
	#	Same shape as everything else in this goal: a blank where a number
	#	belonged.  The `subl` loop three blocks up works, and it reads from
	#	a FILE, so use that shape: dump, sort, then loop over the file.
	echo "FCVS-DIAG $_t: call targets, by count:"
	_ct=/tmp/fcvs_ct.$$
	_mt=/tmp/fcvs_mt.$$
	sed -n 's/.*call[ 	]*\(_[A-Za-z0-9_]*\).*/\1/p' $_t.s > $_ct
	sort $_ct > $_mt
	_prev=""; _n=0
	while read _c; do
		if [ "$_c" = "$_prev" ]; then
			_n=`expr $_n + 1`
		else
			[ -n "$_prev" ] && echo "    $_n $_prev"
			_prev=$_c; _n=1
		fi
	done < $_mt
	[ -n "$_prev" ] && echo "    $_n $_prev"
	#	Computed into variables FIRST: nested backticks inside an echo
	#	string are a portability trap in this shell, and if it failed the
	#	line would print with an empty field and look like a finding.
	_nt=`sed -n '$=' $_mt`
	[ -z "$_nt" ] && _nt=0
	_nd=`sed -n '$=' $_ct`
	[ -z "$_nd" ] && _nd=0
	echo "FCVS-DIAG $_t: $_nt calls, $_nd to a named target"
	#	A self-call is the one thing that explains 8MB of stack from a single
	#	120-byte frame, so say it in words rather than leaving it to be found.
	_sm=`sed -n 's/.*call[ 	]*_main.*/x/p' $_t.s | sed -n '$='`
	[ -z "$_sm" ] && _sm=0
	echo "FCVS-DIAG $_t: calls to _main: $_sm"
	rm -f $_ct $_mt
	#
	#	STACK BALANCE.  This is the decisive number: the program overruns
	#	its stack, so either the generated code allocates stack it never
	#	releases (subl $N,%esp with no matching addl), or it is balanced
	#	and the loss is inside a callee.  Sum the BYTES, not the counts --
	#	400 subl $4 and 400 addl $8 have equal counts and differ by 1600.
	#
	#	`[$]`, NOT `\$`.  On this guest `$` is an ANCHOR even mid-pattern, so
	#	`\$` matched nothing: the first version of this printed "totalling 0
	#	bytes" and "residual 0 - " for a file that has 127 addl-esp lines by
	#	the count three lines above.  GNU sed accepts both spellings, so an
	#	offline test on the host CANNOT catch this -- only the guest can.
	_sv=/tmp/fcvs_subl.$$
	sed -n 's/.*subl.*[$]\([0-9][0-9]*\),%esp.*/\1/p' $_t.s > $_sv
	_av=`sed -n 's/.*addl.*[$]\([0-9][0-9]*\),%esp.*/+ \1/p' $_t.s`
	#	THE FRAME IS SYMBOLIC.  This compiler emits `subl $_LF1,%esp`, not
	#	`subl $120,%esp`, so a numeric-only count reports ZERO for a program
	#	that certainly allocates a stack frame.  Count every subl-to-esp,
	#	and say how many of them were symbolic rather than pretending they
	#	are absent.  LF1 is in the .set line printed above.
	_nall=`sed -n 's/.*subl.*%esp.*/x/p' $_t.s | sed -n '$='`
	[ -z "$_nall" ] && _nall=0
	#	_ns is the number of NUMERIC subl lines: one per value in $_sv.
	_ns=`sed -n '$=' $_sv`
	[ -z "$_ns" ] && _ns=0
	_nsym=`expr $_nall - $_ns`
	_tots=0; _maxs=0
	while read _n; do
		_tots=`expr $_tots + $_n`
		[ $_n -gt $_maxs ] && _maxs=$_n
	done < $_sv
	#	Summed in a LOOP, not one `expr 0 $list`: that produced
	#	"expr: arg list too long" once the list reached ~127 entries, and
	#	the failure was a diagnostic message, not a wrong number.
	if [ -n "$_av" ]; then
		_tota=0; _avempty=
		for _a in $_av; do
			[ "$_a" = "+" ] && continue
			_tota=`expr $_tota + $_a`
		done
	else
		_tota=0
		_avempty=1
	fi
	rm -f $_sv
	echo "FCVS-DIAG $_t: subl-esp $_nall (numeric $_ns, symbolic $_nsym)"
	echo "FCVS-DIAG $_t: numeric subl totalling $_tots bytes, largest $_maxs"
	if [ -n "$_avempty" ]; then
		echo "FCVS-DIAG $_t: addl-esp UNMEASURED -- no numeric addl matched"
	else
		echo "FCVS-DIAG $_t: addl-esp totalling $_tota bytes"
		echo "FCVS-DIAG $_t: numeric residual $_tots - $_tota = `expr $_tots - $_tota`"
	fi
	_ln=`grep -n 'call' $_t.s | sed -n '$p' |
		sed -n 's/^\([0-9]*\):.*/\1/p'`
	if [ -n "$_ln" ]; then
		_lo=`expr $_ln - 22`
		[ "$_lo" -lt 1 ] && _lo=1
		_hi=`expr $_ln + 5`
		echo "FCVS-DIAG $_t: last call at line $_ln"
		sed -n "${_lo},${_hi}p" $_t.s | sed -e 's/^/    /'
	fi
	#
	#	SELF-CALLS.  Unbounded stack with no large frame and no recursion
	#	in the SOURCE means the generated code recurses where the source
	#	does not, and a statement function inlined as a call to itself
	#	would do exactly that.  For each function the file DEFINES, count
	#	how often its name appears as a call target.
	#
	#	A function's body is the text from its definition up to the
	#	NEXT definition, and a call to its own name inside that range is
	#	recursion the source does not have.  Searching the whole file
	#	instead reports every caller as a self-call -- verified offline
	#	against a two-function file, where the unbounded version named
	#	both and this one names only the real one.
	#
	_dl=`sed -n '/^_[a-zA-Z0-9_]*:$/=' $_t.s`
	_pv=; _pvn=
	for _n in $_dl; do
		if [ -n "$_pv" ]; then
			_hi=`expr $_n - 1`
			_c=`sed -n "${_pv},${_hi}p" $_t.s | grep -c "call.*_$_pvn"`
			[ "$_c" -gt 0 ] &&
			    echo "FCVS-DIAG $_t: RECURSES $_pvn ($_c calls)"
		fi
		_pv=$_n
		_pvn=`sed -n "${_n}p" $_t.s | sed -e 's/^_//' -e 's/:$//'`
	done
	_nfn=0
	for _n in $_dl; do _nfn=`expr $_nfn + 1`; done
	echo "FCVS-DIAG $_t: functions $_nfn"
done

#
#	SYNC BEFORE LEAVING, or everything the guest wrote to /tmp dies in the
#	buffer cache.  The boot halts without flushing, so os.img came back with
#	an EMPTY /tmp -- every .s file and every linked program the gate had just
#	produced, gone.  With the writes on the platter, the host can read them
#	out of the image with tools/fsget.py and analyse them in Python, which is
#	what four boots of console plumbing should have been doing all along.
#
#
#	FCVS-PROBE -- what does the guest's libm ACTUALLY compute?
#
#	Two failures are left and both are libm values: `exp(0.0)' comes back 0
#	where 1.0 belongs, and `sqrt(25.0)' comes back something near 2^130.
#	Every level of the emitted code checks out on the host, a host build of
#	the same sources gives the right answers, and a scan of the emitted data
#	found only one bad constant.  At that point more reading is not the tool
#	-- the arithmetic has to be measured where it is wrong.
#
#	This is a C probe, compiled BY THE GUEST'S OWN cc and linked against the
#	guest's own libm, printing the intermediates the emitted code is built
#	from.  If scalb(1.0,0) is 1 here, the fault is above scalb; if it is not,
#	it is in scalb or below, and the numbers say which.
#
#	cc, libm.a and libc.a are all on this medium -- checked, not assumed.
#
#	`scalb' takes (double, int) in 4.3BSD and (double, double) in XSI, so
#	its three lines are only meaningful on THIS machine; running this probe
#	against a modern libc prints NaN for them.  That is the point of probing
#	the guest rather than the host.
#
#
#	Only the half that runs fm099 -- the probe is about that program's
#	failures, and running it in both halves would print the same numbers
#	twice and cost both boots the compile.
#
if grep "fm099\.f" /fcvs/driver >/dev/null 2>&1; then
echo "FCVS-PROBE start"
cat > /tmp/probe.c <<'PROBE'
#include <stdio.h>

extern double exp(), sqrt(), logb(), scalb(), copysign(), floor();

static pr(s, v) char *s; double v; { printf("%s %.17g\n", s, v); }

main()
{
	double one = 1.0, twentyfive = 25.0, half = 0.5, zero = 0.0;

	pr("scalb(1,0)   ", scalb(one, 0));
	pr("scalb(1,4)   ", scalb(one, 4));
	pr("scalb(25,-4) ", scalb(twentyfive, -4));
	pr("logb(25)     ", logb(twentyfive));
	pr("logb(1)      ", logb(one));
	pr("sqrt(25)     ", sqrt(twentyfive));
	pr("sqrt(1)      ", sqrt(one));
	pr("copysign(.5,0)", copysign(half, zero));
	pr("exp(0)       ", exp(zero));
	pr("exp(1)       ", exp(one));
	pr("floor(38.2)  ", floor(38.2));
	return 0;
}
PROBE
#
#	NO `cc' ON THIS MEDIUM -- `/usr/bin/cc: not found', measured.  But the
#	pieces are all here: /lib/cpp, /lib/ccom, /lib/f1, /lib/crt0.o, and
#	libc.a and libm.a in /usr/lib.  `cc' is only the driver that runs them,
#	so this runs them.
#
if /lib/cpp -I/usr/include /tmp/probe.c > /tmp/probe.i 2>/tmp/probe.cc \
   && /lib/ccom /tmp/probe.i > /tmp/probe.s 2>>/tmp/probe.cc \
   && /bin/as -o /tmp/probe.o /tmp/probe.s >/dev/null 2>>/tmp/probe.cc \
   && /bin/ld -n -e start -T 40000000 -o /tmp/probe \
	/lib/crt0.o /tmp/probe.o /usr/lib/libm.a /usr/lib/libc.a \
	>>/tmp/probe.cc 2>&1; then
	echo "FCVS-PROBE built"
	if /tmp/probe 2>&1 | sed -e 's/^/FCVS-PROBE /'; then
		echo "FCVS-PROBE ran"
	fi
else
	#
	#	SAY WHY, and say it even when the log is empty.  `cc' writes its
	#	complaint to stderr, and the first version of this printed
	#	"cc failed:" and then NOTHING -- an empty diagnostic, which is the
	#	one failure mode this project keeps having to undo.  An empty log
	#	is now itself a reported fact.
	#
	echo "FCVS-PROBE cc failed:"
	if [ -s /tmp/probe.cc ]; then
		sed -n '1,6p' /tmp/probe.cc | sed -e 's/^/FCVS-PROBE /'
	else
		echo "FCVS-PROBE (the cc log is EMPTY -- cc died before saying anything)"
		echo "FCVS-PROBE cc exit status was $?"
		ls -l /tmp/probe.c | sed -e 's/^/FCVS-PROBE /'
	fi
fi
echo "FCVS-PROBE end"
fi

sync
echo "FCVS-SUITE-END"
echo "FCVS-END"
