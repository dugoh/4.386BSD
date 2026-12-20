#ifndef fortran_h
#define fortran_h
#ifndef lint
#endif not lint
fortran_init(/*  */);
Boolean fortran_typematch(/* type1, type2 */);
fortran_printdecl(/* s */);
fortran_listparams(/* s */);
fortran_printval(/* s */);
String fortran_classname(/* s */);
Node fortran_buildaref(/* a, slist */);
fortran_evalaref(/* s, base, i */);
fortran_modinit (/* typetable */);
boolean fortran_hasmodules (/*  */);
boolean fortran_passaddr (/* param, exprtype */);
#endif
