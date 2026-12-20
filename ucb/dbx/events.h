#ifndef events_h
#define events_h
#ifndef lint
#endif not lint

typedef struct Event *Event;
typedef struct Breakpoint *Breakpoint;

#include "symbols.h"

#define addevent(cond, cmdlist) event_alloc(false, cond, cmdlist)
#define event_once(cond, cmdlist) event_alloc(true, cond, cmdlist)

/*
 * When tracing variables we keep a copy of their most recent value
 * and compare it to the current one each time a breakpoint occurs.
 * MAXTRSIZE is the maximum size variable we allow.
 */

#define MAXTRSIZE 512

boolean inst_tracing; public boolean single_stepping;
boolean isstopped;
Symbol linesym; public Symbol procsym;
Symbol pcsym; public Symbol retaddrsym;
bpinit(/*  */);
Event event_alloc(/* istmp, econd, cmdlist */);
boolean delevent (/* id */);
Symbol tcontainer(/* exp */);
boolean canskip(/* f */);
status(/*  */);
printevent(/* e */);
bpfree(/*  */);
boolean bpact(/*  */);
traceon(/* inst, event, cmdlist */);
traceoff(/* id */);
printnews(/*  */);
callnews(/* iscall */);
printifchanged(/* p */);
stopifchanged(/* p */);
trfree(/*  */);
fixbps(/*  */);
setallbps(/*  */);
boolean atbreakpoint(/* addr */);
unsetallbps(/*  */);
#endif
