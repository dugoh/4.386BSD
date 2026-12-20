#ifndef lint
static	char sccsid[] = "@(#)runpcs.c	4.6 4/25/85";
#endif
/*
 *
 *	UNIX debugger
 *
 */

#include "defs.h"

extern	MAP	txtmap;

MSG		NOFORK;
MSG		ENDPCS;
MSG		BADWAIT;

CHAR		*lp;
ADDR		sigint;
ADDR		sigqit;

/* breakpoints */
BKPTR		bkpthead;

REGLIST		reglist[];

CHAR		lastc;

INT		fcor;
INT		fsym;
STRING		errflg;
/* errno is libc's common symbol; declare it, do not define it */
extern int errno;
INT		signo;
INT		sigcode;

L_INT		dot;
STRING		symfil;
INT		wtflag;
L_INT		pid;
L_INT		expv;
INT		adrflg;
L_INT		loopcnt;





/* service routines for sub process control */

getsig(sig)
{	return(expr(0) ? expv : sig);
}

ADDR userpc = 1;

runpcs(runmode,execsig)
{
	INT		rc;
	REG BKPTR	bkpt;
	IF adrflg THEN userpc=dot; FI
	printf("%s: running\n", symfil);

	WHILE --loopcnt>=0
	DO
#ifdef DEBUG
		printf("\ncontinue %x %d\n",userpc,execsig);
#endif
		IF runmode==SINGLE
		THEN delbp(); /* hardware handles single-stepping */
		ELSE /* continuing from a breakpoint is hard */
			IF bkpt=scanbkpt(userpc)
			THEN execbkpt(bkpt,execsig); execsig=0;
			FI
			setbp();
		FI
		ptrace(runmode,pid,userpc,execsig);
		bpwait(); chkerr(); execsig=0; delbp(); readregs();

		/*
		 *	int3 IS A TRAP, SO THE PC IS ONE PAST THE BREAKPOINT.
		 *
		 *	The VAX's BPT leaves the pc AT the instruction; i386's
		 *	int3 (0xCC) leaves it at the next one, because the trap is
		 *	taken after the instruction is fetched.  So scanbkpt()
		 *	one word on finds nothing.
		 *
		 *	STATUS: this rewind is the right direction and it is NOT
		 *	YET PROVEN.  Measured two ways, both wrong:
		 *
		 *	  with it    the breakpoint is recognised and its
		 *		     command runs, but the stop is not presented
		 *		     to the prompt -- adb steps over and continues,
		 *		     so a person never gets control;
		 *	  without it the stop IS presented, but with pc 0 and
		 *		     the program takes a memory fault.
		 *
		 *	So the remaining defect is in this loop's stop handling
		 *	and in what bpwait() hands it, not in whether the
		 *	kernel delivers int3 -- an attached breakpoint command
		 *	does execute, which proves the trap arrives.  Recorded in
		 *	MISCTODO with both measurements; the rewind stays because
		 *	it is where a debugger has to end up.
		 */
		/*
		 *	Nested IFs rather than one ANDF chain: `!scanbkpt(x)' in
		 *	a chain depends on how this macro language binds `!' to a
		 *	call, and the rewind silently did nothing in a chain --
		 *	measured as adb recognising no breakpoint at all.
		 */
		IF !signo
		THEN	IF scanbkpt(userpc) == 0
			THEN	IF scanbkpt(userpc-1) != 0
				THEN	userpc = userpc - 1;
				FI
			FI
		FI

		/*
		 *	int3 IS A TRAP, SO THE PC IS ONE PAST THE BREAKPOINT.
		 *
		 *	The VAX's BPT leaves the pc AT the instruction; i386's
		 *	int3 (0xCC) leaves it at the NEXT one, because the
		 *	trap is taken after the instruction has been fetched.
		 *	So scanbkpt(userpc) looked one byte too far, found
		 *	nothing, and adb resumed one byte into the middle of the
		 *	original instruction -- which is a crash, not a step.
		 *
		 *	Rewind the pc when there is a breakpoint there, and only
		 *	then: an unrelated SIGTRAP must not be moved.
		 */
		IF (signo==0) ANDF (bkpt=scanbkpt(userpc))
		THEN /* stopped by BPT instruction */
#ifdef DEBUG
			printf("\n BPT code; '%s'%o'%o'%d",
				bkpt->comm,bkpt->comm[0],EOR,bkpt->flag);
#endif
			dot=bkpt->loc;
			IF bkpt->flag==BKPTEXEC
			ORF ((bkpt->flag=BKPTEXEC)
				ANDF bkpt->comm[0]!=EOR
				ANDF command(bkpt->comm,':')
				ANDF --bkpt->count)
			THEN execbkpt(bkpt,execsig); execsig=0; loopcnt++;
			ELSE
				/*
				 *	A COMMAND-LESS BREAKPOINT STOPS, and the way
				 *	it stops is by ENDING THE LOOP.
				 *
				 *	adb(1): "If this command is omitted or sets
				 *	dot to zero then the breakpoint causes a stop."
				 *	Setting rc=1 alone does not cause a stop: the
				 *	loop's own `WHILE --loopcnt>=0' runs another
				 *	pass, and that pass finds the flag this chain
				 *	has just set to BKPTEXEC, steps over the
				 *	breakpoint and continues -- so the program ran
				 *	to its end and the debugger never returned to
				 *	its prompt.  Measured: a command file with no
				 *	`:c' still ran the program to completion.
				 *
				 *	loopcnt = 0 makes the next test (-1 >= 0)
				 *	false, so this is the last pass and rc=1 is
				 *	what runpcs() returns.
				 */
				bkpt->count=bkpt->initcnt;
				loopcnt = 0;
				rc=1;
			FI
		ELSE execsig=signo; rc=0;
		FI
	OD
	return(rc);
}

#define BPOUT 0
#define BPIN 1
INT bpstate = BPOUT;

endpcs()
{
	REG BKPTR	bkptr;
	IF pid
	THEN ptrace(PT_KILL,pid,0,0); pid=0; userpc=1;
	     FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
	     DO IF bkptr->flag
		THEN bkptr->flag=BKPTSET;
		FI
	     OD
	FI
	bpstate=BPOUT;
}

#ifdef VFORK
nullsig()
{

}
#endif

setup()
{
	close(fsym); fsym = -1;
#ifndef VFORK
	IF (pid = fork()) == 0
#else
	IF (pid = vfork()) == 0
#endif
	THEN ptrace(PT_TRACE_ME,0,0,0);
#ifdef VFORK
	     signal(SIGTRAP,nullsig);
#endif
	     signal(SIGINT,sigint); signal(SIGQUIT,sigqit);
	     doexec(); exit(0);
	ELIF pid == -1
	THEN error(NOFORK);
	ELSE bpwait(); readregs(); lp[0]=EOR; lp[1]=0;
	     fsym=open(symfil,wtflag);
	     IF errflg
	     THEN printf("%s: cannot execute\n",symfil);
		  endpcs(); error(0);
	     FI
	FI
	bpstate=BPOUT;
}

execbkpt(bkptr,execsig)
BKPTR	bkptr;
{
#ifdef DEBUG
	printf("exbkpt: %d\n",bkptr->count);
#endif
	delbp();
	ptrace(PT_STEP,pid,bkptr->loc,execsig);
	bkptr->flag=BKPTSET;
	bpwait(); chkerr(); readregs();
}


doexec()
{
	STRING		argl[MAXARG];
	CHAR		args[LINSIZ];
	STRING		p, *ap, filnam;
	extern STRING environ;
	ap=argl; p=args;
	*ap++=symfil;
	REP	IF rdc()==EOR THEN break; FI
		*ap = p;
		/*
		 * First thing is to look for direction characters
		 * and get filename.  Do not use up the args for filenames.
		 * Then get rid of spaces before next args.
		 */
		IF lastc=='<'
		THEN	REP readchar(); PER lastc==SP ORF lastc==TB DONE
			filnam = p;
			WHILE lastc!=EOR ANDF lastc!=SP ANDF lastc!=TB ANDF lastc!='>'
				DO *p++=lastc; readchar(); OD
			*p = 0;
			close(0);
			IF open(filnam,0)<0
			THEN	printf("%s: cannot open\n",filnam); _exit(0);
			FI
			p = *ap;
		ELIF lastc=='>'
		THEN	REP readchar(); PER lastc==SP ORF lastc==TB DONE
			filnam = p;
			WHILE lastc!=EOR ANDF lastc!=SP ANDF lastc!=TB ANDF lastc!='<'
				DO *p++=lastc; readchar(); OD
			*p = '\0';
			close(1);
			IF creat(filnam,0666)<0
			THEN	printf("%s: cannot create\n",filnam); _exit(0);
			FI
			p = *ap;
		ELSE	
			WHILE lastc!=EOR ANDF lastc!=SP ANDF lastc!=TB ANDF lastc!='>' ANDF lastc!='<'
				DO *p++=lastc; readchar(); OD
			*p++ = '\0';
	 		ap++;
		FI
	PER lastc!=EOR DONE
	*ap++=0;
	exect(symfil, argl, environ);
	perror(symfil);
}

BKPTR	scanbkpt(adr)
ADDR adr;
{
	REG BKPTR	bkptr;
	FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
	DO IF bkptr->flag ANDF bkptr->loc==adr
	   THEN break;
	   FI
	OD
	return(bkptr);
}

delbp()
{
	REG ADDR	a;
	REG BKPTR	bkptr;
	IF bpstate!=BPOUT
	THEN
		FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
		DO	IF bkptr->flag
			THEN a=bkptr->loc;
				IF a < txtmap.e1 THEN
					ptrace(PT_WRITE_I,pid,a,bkptr->ins);
				ELSE
					ptrace(PT_WRITE_D,pid,a,bkptr->ins);
				FI
			FI
		OD
		bpstate=BPOUT;
	FI
}

/* SETBP lives in defs.h now: int3, not the VAX's BPT */

setbp()
{
	REG ADDR		a;
	REG BKPTR	bkptr;

	IF bpstate!=BPIN
	THEN
		FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
		DO IF bkptr->flag
		   THEN a = bkptr->loc;
			IF a < txtmap.e1 THEN
				bkptr->ins = ptrace(PT_READ_I, pid, a, 0);
				ptrace(PT_WRITE_I, pid, a, SETBP(bkptr->ins));
			ELSE
				bkptr->ins = ptrace(PT_READ_D, pid, a, 0);
				ptrace(PT_WRITE_D, pid, a, SETBP(bkptr->ins));
			FI
			IF errno
			THEN prints("cannot set breakpoint: ");
			     psymoff(bkptr->loc,ISYM,"\n");
			FI
		   FI
		OD
		bpstate=BPIN;
	FI
}

bpwait()
{
	REG ADDR w;
	ADDR stat;

	signal(SIGINT, 1);
	WHILE (w = wait(&stat))!=pid ANDF w != -1 DONE
	signal(SIGINT,sigint);
	IF w == -1
	THEN pid=0;
	     errflg=BADWAIT;
	ELIF (stat & 0177) != 0177
	THEN sigcode = 0;
	     IF signo = stat&0177
	     THEN sigprint();
	     FI
	     IF stat&0200
	     THEN prints(" - core dumped");
		  close(fcor);
		  setcor();
	     FI
	     pid=0;
	     errflg=ENDPCS;
	ELSE signo = stat>>8;
	     sigcode = ptrace(PT_READ_U, pid, &((struct user *)0)->u_code, 0);
	     IF signo!=SIGTRAP
	     THEN sigprint();
	     ELSE signo=0;
	     FI
	     flushbuf();
	FI
}

readregs()
{
	/*
	 *	GET THE REGISTERS THE TABLE ACTUALLY HAS.
	 *
	 *	This looped `i=24' because the VAX has 24 registers.  This
	 *	machine's table has 18 and one terminator, so it read six
	 *	entries past the end and wrote their garbage offsets into `u'
	 *	-- from an array whose next element belongs to whatever the
	 *	linker put there.  The loop now follows the terminator, so it
	 *	cannot disagree with the table however many registers are
	 *	added.
	 */
	REG i;
	FOR i=0; reglist[i].rname; i++
	DO	*(ADDR *)(((ADDR)&u)+reglist[i].roffs) =
		    ptrace(PT_READ_U, pid, reglist[i].roffs, 0);
	OD
 	userpc= *(ADDR *)(((ADDR)&u)+PC);
}


