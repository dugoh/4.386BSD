#ifndef coredump_h
#define coredump_h
#ifndef lint
#endif not lint
#define coredump_readin(m, r, s) coredump_xreadin(&(m), r, &(s))

#include "machine.h"
coredump_getkerinfo (/*  */);
coredump_xreadin(/* mask, reg, signo */);
#ifdef UXMAG
#endif
coredump_close(/*  */);
coredump_readtext(/* buff, addr, nbytes */);
coredump_readdata(/* buff, addr, nbytes */);
#endif
