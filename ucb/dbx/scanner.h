#ifndef scanner_h
#define scanner_h
#ifndef lint
#endif not lint
typedef int Token;

#define MAXLINESIZE 10240

String initfile ;
boolean chkalias;
char scanner_linebuf[MAXLINESIZE];
scanner_init(/*  */);
Token yylex(/*  */);
insertinput (/* s */);
yyerror(/* s */);
gobble (/*  */);
setinput(/* filename */);
Boolean popinput(/*  */);
Boolean isstdin(/*  */);
shellline(/*  */);
beginshellmode(/*  */);
print_token(/* f, t */);
#endif
