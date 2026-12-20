#
#	zhex.awk -- replace \xHH in a character constant with the byte it names.
#
#	This is the one rewrite that cannot be done with sed, and the one that
#	must be done at all: this compiler's lexer handles \t \b \n \f \v \0 and
#	SILENTLY DROPS any other backslash (lex.c:534-547), so '\x40' becomes
#	the three characters x40 -- a program that compiles, runs, and is wrong.
#	np.for:140 has three of them, and DLIMIT is used as an arithmetic
#	baseline (ichar(J) - ichar(DLIMIT(I+2))), so 64 and 18 must be those
#	exact bytes.
#
#	sed cannot emit a byte portably: the replacement \022 is not an escape
#	sed defines, and GNU sed reads \0 in a replacement as the whole match.
#	awk's sprintf("%c", n) prints the byte, and has since V7.
#
#	NO FUNCTIONS, NO match(), NO toupper(), NO \t ESCAPES.  The guest's awk
#	is the original bwk awk.  Each of those cost a gate run to find: it
#	rejects "function f(a, local)" as a syntax error, and it reads \t as a
#	literal t.
#
{
	line = $0
	out = ""
	while ((i = index(line, "\\x")) > 0) {
		h = substr(line, i + 2, 2)
		n = 0
		ok = 1
		if (length(h) != 2)
			ok = 0
		for (k = 1; k <= 2 && ok; k++) {
			#
			#	The digit's value, in either case, from the two
			#	index() tables -- there is no toupper.
			#
			d = index("0123456789abcdef", substr(h, k, 1))
			if (d == 0)
				d = index("0123456789ABCDEF", substr(h, k, 1))
			if (d == 0)
				ok = 0
			else
				n = n * 16 + (d - 1)
		}
		if (!ok) {
			out = out substr(line, 1, i + 1)
			line = substr(line, i + 2)
		}
		else {
			out = out substr(line, 1, i - 1) sprintf("%c", n)
			line = substr(line, i + 4)
		}
	}
	print out line
}
