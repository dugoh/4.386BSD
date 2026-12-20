#ifndef c_h
#define c_h
#ifndef lint
#endif not lint
#   include "tree.h"
c_init(/*  */);
Boolean c_typematch(/* type1, type2 */);
c_printdecl(/* s */);
c_listparams(/* s */);
c_printval(/* s */);
String c_classname(/* s */);
Node c_buildaref(/* a, slist */);
c_evalaref(/* s, base, i */);
c_modinit (/* typetable */);
boolean c_hasmodules (/*  */);
boolean c_passaddr (/* param, exprtype */);
#endif
