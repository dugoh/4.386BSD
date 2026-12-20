#ifndef lint
static	char sccsid[] = "@(#)pcs.c	4.2 8/11/83";
#endif
/*
 *
 *	UNIX debugger
 *
 */

#include "defs.h"


MSG		NOBKPT;
MSG		SZBKPT;
MSG		EXBKPT;
MSG		NOPCS;
MSG		BADMOD;

/* breakpoints */
BKPTR		bkpthead;

CHAR		*lp;
CHAR		lastc;

INT		signo;
L_INT		dot;
INT		pid;
L_INT		cntval;
L_INT		loopcnt;

L_INT		entrypt;
INT		adrflg;



/* sub process control */

subpcs(modif)
{
	REG INT		check;
	INT		execsig,runmode;
	REG BKPTR	bkptr;
	STRING		comptr;
	execsig=0; loopcnt=cntval;

	switch (modif) {

	    /* delete breakpoint */
	    case 'd': case 'D':
		IF (bkptr=scanbkpt(dot))
		THEN bkptr->flag=0; return;
		ELSE error(NOBKPT);
		FI

	    /* set breakpoint */
	    case 'b': case 'B':
		IF (bkptr=scanbkpt(dot))
		THEN bkptr->flag=0;
		FI
		FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
		DO IF bkptr->flag == 0
		   THEN break;
		   FI
		OD
		IF bkptr==0
		THEN IF (bkptr=sbrk(sizeof *bkptr)) == -1
		     THEN error(SZBKPT);
		     ELSE bkptr->nxtbkpt=bkpthead;
			  bkpthead=bkptr;
		     FI
		FI
		bkptr->loc = dot;
		bkptr->initcnt = bkptr->count = cntval;
		bkptr->flag = BKPTSET;
		check=MAXCOM-1; comptr=bkptr->comm; rdc(); lp--;
		REP *comptr++ = readchar();
		PER check-- ANDF lastc!=EOR DONE
		*comptr=0; lp--;
		IF check
		THEN return;
		ELSE error(EXBKPT);
		FI

	    /* exit */
	    case 'k' :case 'K':
		IF pid
		THEN printf("%d: killed", pid); endpcs(); return;
		FI
		error(NOPCS);

	    /* run program */
	    case 'r': case 'R':
		endpcs();
		setup(); runmode=CONTIN;
		/*
		 *	ONE EXTRA PASS WHEN THE PROGRAM IS NOT ENTERED AT A
		 *	BREAKPOINT, and the reason the breakpoint did not stop
		 *	is that this asked about `entrypt+2'.
		 *
		 *	`+2' is the VAX's entry mask: on a VAX the entry
		 *	address names a two-byte mask and the first instruction
		 *	follows it.  On this machine there is no mask and
		 *	execution begins AT entrypt, so scanbkpt(entrypt+2)
		 *	looked two bytes into the first instruction, found
		 *	nothing, and incremented loopcnt -- one pass more than
		 *	the machine needs.
		 *
		 *	That extra pass is the whole bug.  The breakpoint IS
		 *	hit (the kernel stops a traced int3 correctly, and
		 *	ptracetest proves it); runpcs() then does one more
		 *	ptrace(CONTIN), and since the breakpoint's flag is now
		 *	BKPTEXEC the next pass steps over it and continues --
		 *	so the program ran to completion and the debugger
		 *	never got the prompt.
		 *
		 *	Measured: a command file with `:b ADDR', `:r', `$r'
		 *	and NO `:c' still ran the program to its end, which
		 *	only a continuing debugger can do.
		 */
		IF adrflg 
		THEN IF !scanbkpt(dot) THEN loopcnt++; FI
		ELSE IF !scanbkpt(entrypt) THEN loopcnt++; FI
		FI
		break;

	    /* single step */
	    case 's': case 'S':
		IF pid
		THEN
			runmode=SINGLE; execsig=getsig(signo);
		ELSE setup(); loopcnt--;
		FI
		break;

	    /* continue with optional signal */
	    case 'c': case 'C': case 0:
		IF pid==0 THEN error(NOPCS); FI
		runmode=CONTIN; execsig=getsig(signo);
		break;

	    default: error(BADMOD);
	}

	IF loopcnt>0 ANDF runpcs(runmode,execsig)
	THEN printf("breakpoint%16t");
	ELSE printf("stopped at%16t");
	FI
	delbp();
	printpc();
}

