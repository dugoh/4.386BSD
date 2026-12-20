#!/bin/sh
#
# mktoken -- regenerate token.c's table from a yacc-generated header.
#
# This is 4.3BSD's `tokenscript', which is an ex(1) script:
#
#	e y.tab.h
#	1,$s/# *define *//
#	1,$s/^/"/
#	1,$s/ /", /
#	1,$s/$/,/
#	w! temp
#	e token.c
#	/= *{$/+1,/^};$/-1d
#	-r temp
#	w! token.c
#	q
#
# THE FOUR SUBSTITUTIONS ARE SED AND THE SPLICE IS SED'S ADDRESSING.  There is
# no awk here, and that is not a preference: 4.3BSD's awk rejects the
# parenthesised calls the first version used --
#
#	awk: syntax error near line 1
#	awk: bailing out near line 1
#
# -- the same limitation that made MAKEDEV write a pty node with no digit.
# sed's `1,/re/' and `/re/,$' do the whole splice, and sed is on the machine.
#
# THE ONLY WRITE IS AT THE END, AND ONLY IF BOTH HALVES ARE PRESENT.
#
#	The first version streamed into token.new and ran `mv token.new token.c'
#	whether or not awk had succeeded.  awk failed, so token.new held only
#	the text awk had written before bailing -- and token.c was replaced by
#	it.  That surfaced much later, as
#
#		cc -o proc proc.o token.o
#		Undefined: _tokname
#
#	because tokname() lives in the half of token.c that the failed splice
#	had dropped.  A build step must not be able to leave the file it
#	rewrites emptier than it found it.
#
# Usage:  sh mktoken.sh y.tab.h		(rewrites ./token.c)
#

tmp=tokenscript.$$
new=token.new.$$

trap 'rm -f $tmp $new' 0
trap 'rm -f $tmp $new; exit 1' 1 2 15

#
# tokenscript's four substitutions, in its order, applied to every line.
# y.tab.h is nothing but #defines, so "every line" is what the original
# means too.
#
sed -e 's/# *define *//' -e 's/^/"/' -e 's/ /", /' -e 's/$/,/' "$1" > $tmp || {
	echo "mktoken: sed failed on $1" >&2
	exit 1
}
if [ ! -s $tmp ]; then
	echo "mktoken: $1 produced no rows -- it is empty or has no #define" >&2
	exit 1
fi

#
# The splice: everything up to and including the line that opens the table,
# then the rows, then everything from the line that closes it.
#
#	`/^} tok/' rather than `/= *{$'.  The opening line is
#
#		} tok[]	= {
#
#	and matching its first characters is less to get wrong than matching a
#	brace in the middle of it.
#
sed -n '1,/^} tok/p' token.c > $new || exit 1
if [ ! -s $new ]; then
	echo "mktoken: token.c has no '} tok[] = {' line" >&2
	exit 1
fi
cat $tmp >> $new || exit 1
sed -n '/^};/,$p' token.c >> $new || exit 1

#
# BOTH HALVES, OR NO CHANGE.  4.3BSD's test has -s, and this is what it is
# for: a result missing the table's opening, or missing the tokname() below
# it, is worse than the file it would replace.
#
if [ ! -s $new ]; then
	echo "mktoken: refusing to write an empty token.c" >&2
	exit 1
fi
if grep tokname $new >/dev/null 2>&1; then
	:
else
	echo "mktoken: the result has no tokname() -- the tail did not survive" >&2
	exit 1
fi

mv -f $new token.c || exit 1
rm -f $tmp
exit 0
