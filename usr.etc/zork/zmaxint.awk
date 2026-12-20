#
#	zmaxint.awk -- keep 2147483647 out of an expression.
#
#	ONE SITE, and this is why.  FORTRAN 77 allows a BOZ constant only in a
#	DATA statement or as an argument to a specific set of intrinsics
#	(gram.dcl:475-492,523-525 -- the expression grammar has no BOZ
#	production at all, gram.expr:148-153).  Upstream has 362 of them and
#	361 are already in DATA statements.  The 362nd is
#
#		rtim.for:20   SEEDY = IAND(SEEDY*(1024+32+2+1) + 17, '7FFFFFFF'X)
#
#	which is the only BOZ in an expression, so it is the only one that has
#	to become something else.  Both compilers reject the BOZ form here
#	("syntax error"), and the decimal form trips pass 1's constant folder
#	("integer overflow in constant expression"), so the value moves into a
#	DATA statement and is used by name: a NAME is not TCONST, so it cannot
#	be folded.
#
#	Everything else -- the other 361 -- is left exactly as upstream wrote
#	it, because the lexer now reads the trailing form as well as the
#	leading one.  That is why there is still no BOZ-to-decimal pass here.
#
#
#	THE SPELLING IS THE TRAILING ONE NOW.  This used to look for the
#	leading form Z'7FFFFFFF', because the build script's sed turned
#	'7FFFFFFF'X into that before this ran.  That rule is gone -- the lexer
#	reads the trailing form itself -- so this matches what upstream wrote.
#
index($0, "'7FFFFFFF'X") > 0 && index($0, "DATA") == 0 {
	print "      DATA IMASK/2147483647/"
	line = $0
	out = ""
	n = length(line)
	i = 1
	while (i <= n) {
		if (substr(line, i, 11) == "'7FFFFFFF'X") {
			out = out "IMASK"
			i = i + 11
		} else {
			out = out substr(line, i, 1)
			i = i + 1
		}
	}
	print out
	next
}
{ print }
