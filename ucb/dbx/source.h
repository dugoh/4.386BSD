#ifndef source_h
#define source_h
#ifndef lint
#endif not lint
#ifdef IRIS
#else
#endif
typedef int Lineno;

String cursource;
Lineno curline;
Lineno cursrcline;

#define LASTLINE 0		/* recognized by printlines */

#include "lists.h"

List sourcepath;
#ifdef IRIS
#endif
boolean canReadSource (/*  */);
printlines(/* l1, l2 */);
String findsource(/* filename */);
File opensource(/* filename */);
setsource(/* filename */);
getsrcpos(/*  */);
printsrcpos(/*  */);
edit(/* filename */);
search (/* direction, pattern */);
integer srcwindowlen (/*  */);
getsrcwindow (/* line, l1, l2 */);
#endif
