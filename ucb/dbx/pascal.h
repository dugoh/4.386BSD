#ifndef pascal_h
#define pascal_h
#ifndef lint
#endif not lint
pascal_init(/*  */);
boolean pascal_typematch (/* type1, type2 */);
pascal_printdecl (/* s */);
pascal_printval (/* s */);
Node pascal_buildaref (/* a, slist */);
pascal_evalaref (/* s, base, i */);
pascal_modinit (/* typetable */);
boolean pascal_hasmodules (/*  */);
boolean pascal_passaddr (/* param, exprtype */);
#endif
