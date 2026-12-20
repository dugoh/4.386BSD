#ifndef process_h
#define process_h
#ifndef lint
#endif not lint

typedef struct Process *Process;

Process process;

#define DEFSIG -1

#include "machine.h"

process_init(/*  */);
Word reg(/* n */);
setreg(/* n, w */);
start(/* argv, infile, outfile */);
arginit(/*  */);
newarg(/* arg */);
inarg(/* filename */);
outarg(/* filename */);
run(/*  */);
cont(/* signo */);
fixintr(/*  */);
resume(/* signo */);
stepc(/*  */);
next(/*  */);
rtnfunc (/* f */);
stepover(/*  */);
stepto(/* addr */);
printstatus (/*  */);
printloc(/*  */);
Boolean notstarted(/* p */);
Boolean isfinished(/* p */);
boolean isbperr(/*  */);
integer errnum (/* p */);
integer errcode (/* p */);
integer exitcode (/* p */);
iread(/* buff, addr, nbytes */);
iwrite(/* buff, addr, nbytes */);
dread(/* buff, addr, nbytes */);
dwrite(/* buff, addr, nbytes */);
#ifdef	IREAD
#endif
#ifdef	IWRITE		/* see IREAD above; an access(2) mode bit */
#endif
#ifdef IRIS
#else
#endif
pterm (/* p */);
pstep(/* p, signo */);
psigtrace(/* p, sig, sw */);
unsetsigtraces(/* p */);
Address usignal (/* p */);
#ifdef tahoe
#endif
#ifdef tahoe
#endif
printptraceinfo(/*  */);
integer siglookup (/* s */);
printsigsignored (/* p */);
printsigscaught(/* p */);
#endif
