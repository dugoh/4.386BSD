static	char sccsid[] = "@(#)print.c 4.11 5/2/85";
/*
 *
 *	UNIX debugger
 *
 */
#include "defs.h"

MSG		LONGFIL;
MSG		NOTOPEN;
MSG		A68BAD;
MSG		A68LNK;
MSG		BADMOD;

MAP		txtmap;
MAP		datmap;

ADDR		lastframe;
ADDR		callpc;

INT		infile;
INT		outfile;
CHAR		*lp;
L_INT		maxoff;
L_INT		maxpos;
INT		radix;

/* symbol management */
L_INT		localval;

/* breakpoints */
BKPTR		bkpthead;

/*
 *	The register table, in this machine's terms.
 *
 *	4.3BSD's lists 24 VAX registers: r0-r11, ap, fp, sp, pc, psl and the
 *	four address-translation registers.  This port has ten
 *	(machine/reg.h) plus pcb_ksp, and names for the spellings people type.
 *
 *	The table is FILLED AT STARTUP rather than initialised here, because
 *	the offsets are computed from struct user (defs.h says why) and a
 *	static initialiser cannot hold a computed value.  A constant offset
 *	written here would be exactly the hand-derived number the computation
 *	exists to avoid.
 */
/*
 *	The number of registers this machine has, and the loop bound.
 *
 *	4.3BSD's printregs() walks `p < &reglist[24]` because the VAX has 24.
 *	This port has 18 names for 10 registers plus ksp, and an array sized 24
 *	would iterate five entries that mkreglist() never fills -- printing a
 *	null name through printf("%s"), which faults.  Measured: adb died at
 *	`page fault, address ffffffe9' the first time $r ran on a core.
 */
#define	NREG	18
REGLIST reglist[NREG + 1];

mkreglist()
{
	register REGLIST *rp = reglist;

#define	R(nm, off, fld)	rp->rname = (nm); rp->roffs = (off); \
				rp->rkern = (int *)&(fld); rp++
	R("pc",		off_PC,		u.u_pcb.pcb_reg[R_PC]);
	R("eip",	off_PC,		u.u_pcb.pcb_reg[R_PC]);
	R("ps",		off_PS,		u.u_pcb.pcb_reg[R_PS]);
	R("psl",	off_PS,		u.u_pcb.pcb_reg[R_PS]);
	R("eflags",	off_PS,		u.u_pcb.pcb_reg[R_PS]);
	R("esp",	off_ESP,	u.u_pcb.pcb_reg[R_ESP]);
	R("sp",		off_ESP,	u.u_pcb.pcb_reg[R_ESP]);
	R("ss",		off_ESP,	u.u_pcb.pcb_reg[R_ESP]);
	R("ebp",	off_EBP,	u.u_pcb.pcb_reg[R_EBP]);
	R("fp",		off_EBP,	u.u_pcb.pcb_reg[R_EBP]);
	R("ap",		off_EBP,	u.u_pcb.pcb_reg[R_EBP]);
	R("edi",	off_EDI,	u.u_pcb.pcb_reg[R_EDI]);
	R("esi",	off_ESI,	u.u_pcb.pcb_reg[R_ESI]);
	R("ebx",	off_EBX,	u.u_pcb.pcb_reg[R_EBX]);
	R("edx",	off_EDX,	u.u_pcb.pcb_reg[R_EDX]);
	R("ecx",	off_ECX,	u.u_pcb.pcb_reg[R_ECX]);
	R("eax",	off_EAX,	u.u_pcb.pcb_reg[R_EAX]);
	R("ksp",	0,		u.u_pcb.pcb_ksp);
#undef	R
	rp->rname = 0;
	rp->roffs = 0;
	rp->rkern = 0;
}

char		lastc;

INT		fcor;
STRING		errflg;
INT		signo;
INT		sigcode;


L_INT		dot;
L_INT		var[];
STRING		symfil;
STRING		corfil;
INT		pid;
L_INT		adrval;
INT		adrflg;
L_INT		cntval;
INT		cntflg;

STRING		signals[] = {
		"",
		"hangup",
		"interrupt",
		"quit",
		"illegal instruction",
		"trace/BPT",
		"IOT",
		"EMT",
		"floating exception",
		"killed",
		"bus error",
		"memory fault",
		"bad system call",
		"broken pipe",
		"alarm call",
		"terminated",
		"signal 16",
		"stop (signal)",
		"stop (tty)",
		"continue (signal)",
		"child termination",
		"stop (tty input)",
		"stop (tty output)",
		"input available (signal)",
		"cpu timelimit",
		"file sizelimit",
		"signal 26",
		"signal 27",
		"signal 28",
		"signal 29",
		"signal 30",
		"signal 31",
};

/* general printing routines ($) */

printtrace(modif)
{
	INT		narg, i, stat, name, limit;
	POS		dynam;
	REG BKPTR	bkptr;
	CHAR		hi, lo;
	ADDR		word;
	STRING		comptr;
	ADDR		argp, frame, link;
	register struct nlist *sp;
	INT		stack;
	INT		ntramp;

	IF cntflg==0 THEN cntval = -1; FI

	switch (modif) {

	    case '<':
		IF cntval == 0
		THEN	WHILE readchar() != EOR
			DO OD
			lp--;
			break;
		FI
		IF rdc() == '<'
		THEN	stack = 1;
		ELSE	stack = 0; lp--;
		FI
		/* fall thru... */

	    case '>':
		{CHAR		file[64];
		CHAR		Ifile[128];
		extern CHAR	*Ipath;
		INT		index;

		index=0;
		IF rdc()!=EOR
		THEN	REP file[index++]=lastc;
			    IF index>=63 THEN error(LONGFIL); FI
			PER readchar()!=EOR DONE
			file[index]=0;
			IF modif=='<'
			THEN	IF Ipath THEN
					strcpy(Ifile, Ipath);
					strcat(Ifile, "/");
					strcat(Ifile, file);
				FI
				IF strcmp(file, "-")!=0
				THEN	iclose(stack, 0);
					infile=open(file,0);
					IF infile<0
					THEN	infile=open(Ifile,0);
					FI
				ELSE	lseek(infile, 0L, 0);
				FI
				IF infile<0
				THEN	infile=0; error(NOTOPEN);
				ELSE	IF cntflg
					THEN	var[9] = cntval;
					ELSE	var[9] = 1;
					FI
				FI
			ELSE	oclose();
				outfile=open(file,1);
				IF outfile<0
				THEN	outfile=creat(file,0644);
#ifndef EDDT
				ELSE	lseek(outfile,0L,2);
#endif
				FI
			FI

		ELSE	IF modif == '<'
			THEN	iclose(-1, 0);
			ELSE	oclose();
			FI
		FI
		lp--;
		}
		break;

	    case 'p':
		/*
		 *	Upstream shows the kernel's pcb.  This port has no
		 *	/dev/mem and a core file holds no kernel, so there is
		 *	nothing to show and saying so is the whole answer.
		 */
		prints("no kernel debugging on this machine\n");
		break;

	    case 'd':
		IF adrflg
		THEN	IF adrval < 2 ORF adrval > 16
			THEN	printf("must have 2 <= radix <= 16");
				break;
			FI
			printf("radix=%d base ten",radix=adrval);
		FI
		break;

	    case 'q': case 'Q': case '%':
		done();

	    case 'w': case 'W':
		maxpos=(adrflg?adrval:MAXPOS);
		break;

	    case 's': case 'S':
		maxoff=(adrflg?adrval:MAXOFF);
		break;

	    case 'v': case 'V':
		prints("variables\n");
		FOR i=0;i<=35;i++
		DO	IF var[i]
			THEN printc((i<=9 ? '0' : 'a'-10) + i);
				printf(" = %x\n",var[i]);
			FI
		OD
		break;

	    case 'm': case 'M':
		printmap("? map",&txtmap);
		printmap("/ map",&datmap);
		break;

	    /*
	     *	$f -- the x87 state of the process this core belongs to.
	     *
	     *	The kernel saves 108 bytes of fnsave image in u_fpsave, and
	     *	the core contains struct user whole, so this is a read of
	     *	memory adb already has -- no ptrace, no new syscall.
	     *
	     *	THE LAYOUT IS THE PROCESSOR'S, not ours to choose:
	     *
	     *		+0	control word (16 bits)
	     *		+4	status word
	     *		+8	tag word
	     *		+28	st(0) .. +98 st(7), ten bytes each,
	     *			80-bit extended, low mantissa first
	     *
	     *	The registers are printed as bytes rather than decoded into
	     *	floating point: a debugger that must be trusted should not
	     *	reformat what it cannot check, and an 80-bit value decoded
	     *	by hand invites a plausible wrong answer.  The control word
	     *	IS decoded, because it is a bit field with a small number of
	     *	legal values and getting it wrong is what the test asserts.
	     */
	    case 'f': case 'F':
		{
			register int i, j;
			int cw;
			unsigned char *fp;

			fp = (unsigned char *)&u.u_fpsave[0];
			cw = fp[0] | (fp[1] << 8);
			printf("control %x", cw);
			IF cw == 0x037f THEN prints(" (round nearest)");
			ELIF cw == 0x0f7f THEN prints(" (round toward zero)");
			ELIF cw == 0x0b7f THEN prints(" (round up)");
			ELIF cw == 0x077f THEN prints(" (round down)");
			ELSE prints(" (other)");
			FI
			printc(EOR);
			printf("status  %x", fp[4] | (fp[5] << 8));
			printc(EOR);
			IF u.u_fpsaved == 0 THEN prints("(no x87 state saved)");
			ELSE
				FOR i = 0; i < 8; i++
				DO	printf("st%d     ", i);
					FOR j = 9; j >= 0; j--
					DO	printf("%x ", fp[28 + 10*i + j]);
					OD
					printc(EOR);
				OD
			FI
		}
		break;

	    case 0: case '?':
		IF pid
		THEN printf("pcs id = %d\n",pid);
		ELSE prints("no process\n");
		FI
		sigprint(); flushbuf();

	    case 'r': case 'R':
		printregs();
		return;

	    case 'c': case 'C':
		/*
		 *	$c -- the call chain.
		 *
		 *	4.3BSD's version decodes the argument list out of the VAX
		 *	`calls' or `callg' instruction, which encodes how many
		 *	arguments were pushed and in what shape.  There is no such
		 *	instruction here: i386 arguments are simply pushed and
		 *	%ebp chains the frames, so the walk is nine lines instead
		 *	of ninety -- and it cannot tell how many arguments a call
		 *	had, because the count is not in the code.
		 *
		 *	So the argument words are shown as words, up to six of
		 *	them, and the count is not claimed.  A debugger that
		 *	invented a count would be worse than one that shows the
		 *	first few argument SLOTS and says the frame pointer
		 *	instead.
		 */
		IF adrflg
		THEN	frame = adrval;
		ELSE	frame = *(ADDR *)(((ADDR)&u) + FP);
		FI
		lastframe = 0;
		ntramp = 0;
		WHILE cntval--
		DO	CHAR *name;
			register int a;

			chkerr();
			callpc = get(frame + 4, DSP);
			findsym(callpc, ISYM);
			IF cursym
			THEN	name = cursym->n_un.n_name;
				IF !strcmp(name, "start") THEN break; FI
			ELSE	name = "?";
			FI
			printf("%s(", name);
			FOR a = 0; a < 6; a++
			DO	IF a THEN printc(','); FI
				printf("%R", get(frame + 8 + 4 * a, DSP));
			OD
			printc(')');
			prints(" from ");
			psymoff(callpc, ISYM, "\n");
			lastframe = frame;
			frame = get(frame, DSP);
			IF frame == 0 THEN break; FI
			IF !INSTACK(frame) THEN break; FI
		OD
		break;

	    /*print externals*/
	    case 'e': case 'E':
		FOR sp = symtab; sp < esymtab; sp++
		DO	IF sp->n_type == (N_DATA|N_EXT) ORF
			   sp->n_type == (N_BSS|N_EXT)
			THEN printf("%s:%12t%R\n", sp->n_un.n_name,
				    get(sp->n_value,DSP));
			FI
		OD
		break;

	    case 'a': case 'A':
		error("No algol 68 on VAX");
		/*NOTREACHED*/

	    /*print breakpoints*/
	    case 'b': case 'B':
		printf("breakpoints\ncount%8tbkpt%24tcommand\n");
		FOR bkptr=bkpthead; bkptr; bkptr=bkptr->nxtbkpt
		DO	IF bkptr->flag
			THEN	printf("%-8.8d",bkptr->count);
				psymoff(leng(bkptr->loc),ISYM,"%24t");
				comptr=bkptr->comm;
				WHILE *comptr DO printc(*comptr++); OD
			FI
		OD
		break;

	    default:
		error(BADMOD);
	}

}

printmap(s,amap)
STRING	s; MAP *amap;
{
	int file;
	file=amap->ufd;
	printf("%s%12t`%s'\n", s,
	    (file<0 ? "-" : (file==fcor ? corfil : symfil)));
	printf("b1 = %-16R",amap->b1);
	printf("e1 = %-16R",amap->e1);
	printf("f1 = %-16R",amap->f1);
	printf("\nb2 = %-16R",amap->b2);
	printf("e2 = %-16R",amap->e2);
	printf("f2 = %-16R",amap->f2);
	printc(EOR);
}

printregs()
{
	REG REGPTR	p;
	L_INT		v;

	FOR p=reglist; p < &reglist[NREG]; p++
	DO	v = kcore ? *p->rkern : *(ADDR *)(((ADDR)&u)+p->roffs);
		printf("%s%6t%R %16t", p->rname, v);
		valpr(v,(p->roffs==PC?ISYM:DSYM));
		printc(EOR);
	OD
	printpc();
}

getreg(regnam) {
	REG REGPTR	p;
	REG STRING	regptr;
	CHAR	*olp;
	CHAR		regnxt;

	olp=lp;
	FOR p=reglist; p < &reglist[NREG]; p++
	DO	regptr=p->rname;
		IF (regnam == *regptr++)
		THEN
			WHILE *regptr
			DO IF (regnxt=readchar()) != *regptr++
				THEN --regptr; break;
				FI
			OD
			IF *regptr
			THEN lp=olp;
			ELSE
				int i = kcore ? (int)p->rkern : p->roffs;
				return (i);
			FI
		FI
	OD
	lp=olp;
	return(0);
}

printpc()
{
	dot= *(ADDR *)(((ADDR)&u)+PC);
	psymoff(dot,ISYM,":%16t"); printins(0,ISP,dot);
	printc(EOR);
}

char	*illinames[] = {
	"reserved addressing fault",
	"priviliged instruction fault",
	"reserved operand fault"
};
char	*fpenames[] = {
	0,
	"integer overflow trap",
	"integer divide by zero trap",
	"floating overflow trap",
	"floating/decimal divide by zero trap",
	"floating underflow trap",
	"decimal overflow trap",
	"subscript out of range trap",
	"floating overflow fault",
	"floating divide by zero fault",
	"floating undeflow fault"
};

sigprint()
{
	IF (signo>=0) ANDF (signo<sizeof signals/sizeof signals[0])
	THEN prints(signals[signo]); FI
	switch (signo) {

	case SIGFPE:
		IF (sigcode > 0 &&
		    sigcode < sizeof fpenames / sizeof fpenames[0]) THEN
			prints(" ("); prints(fpenames[sigcode]); prints(")");
		FI
		break;

	case SIGILL:
		IF (sigcode >= 0 &&
		    sigcode < sizeof illinames / sizeof illinames[0]) THEN
			prints(" ("); prints(illinames[sigcode]); prints(")");
		FI
		break;
	}
}
