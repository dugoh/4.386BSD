#ifndef keywords_h
#define keywords_h
#ifndef lint
#endif not lint

#include "scanner.h"
#include "tree.h"

enterkeywords(/*  */);
keywords_free(/*  */);
Token findkeyword (/* n, def */);
boolean findalias (/* n, pl, str */);
String keywdstring (/* t */);
alias (/* newcmd, args, str */);
unalias (/* n */);
defvar (/* n, val */);
Node findvar (/* n */);
boolean varIsSet (/* s */);
undefvar (/* n */);
#endif
