#ifndef runtime_i386_h
#define runtime_i386_h
#ifndef lint
#endif not lint
#include "machine.h"

typedef struct Frame {
    Address save_pc;		/* the return address of this frame */
    Address save_fp;		/* this frame's ebp */
#define NSAVEREG 8
    Word save_reg[NSAVEREG];	/* only ebx esi edi are ever saved by cdecl */
} *Frame;
Frame nextfunc (/* frp, fp */);
Frame findframe(/* f */);
getnewregs (/* addr */);
Address return_addr(/*  */);
pushretval(/* len, isindirect */);
Address locals_base(/* frp */);
Address args_base(/* frp */);
Word savereg(/* n, frp */);
Word argn(/* n, frp */);
wherecmd(/*  */);
dump (/* func */);
dumpall (/*  */);
setcurfunc (/* f */);
Frame curfuncframe (/*  */);
up (/* n */);
down (/* n */);
findbeginning (/* f */);
Address firstline(/* f */);
runtofirst(/*  */);
Address lastaddr(/*  */);
Boolean isactive (/* f */);
callproc(/* exprnode, isfunc */);
procreturn(/* f */);
popenv(/*  */);
flushoutput(/*  */);
#endif
