/*
 *	K&R, not ANSI.  `int foo(void)' is a syntax error here: an empty
 *	parameter list must be written `()'.  That is not a defect in the
 *	compiler -- 4.3BSD's cc is a K&R compiler, and this port's is the
 *	same front end -- it is the dialect.  Measured: the first version of
 *	this file used `(void)' and the build failed with
 *
 *		"foo.c", line 1: syntax error
 *
 *	on the installed i386 system, which reads as a broken compiler and
 *	was a test written in the wrong language.
 */
int foo() { return 40; }
