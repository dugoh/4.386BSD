#ifndef modula-2_h
#define modula-2_h
#ifndef lint
#endif not lint
modula2_init (/*  */);
boolean modula2_typematch (/* type1, type2 */);
modula2_printdecl (/* s */);
modula2_printval (/* s */);
Node modula2_buildaref (/* a, slist */);
modula2_evalaref (/* s, base, i */);
modula2_modinit (/* typetable */);
boolean modula2_hasmodules (/*  */);
boolean modula2_passaddr (/* param, exprtype */);
#endif
