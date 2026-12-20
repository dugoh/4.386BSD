#ifndef asm_h
#define asm_h
#ifndef lint
#endif not lint
asm_init(/*  */);
Boolean asm_typematch(/* type1, type2 */);
asm_printdecl(/* s */);
asm_printval(/* s */);
Node asm_buildaref(/* a, slist */);
asm_evalaref(/* s, base, i */);
asm_modinit (/* typetable */);
boolean asm_hasmodules (/*  */);
boolean asm_passaddr (/* param, exprtype */);
#endif
