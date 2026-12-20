/*
 *	Copyright (c) 1982 Regents of the University of California
 *	@(#)instrs.h	7.1 (Berkeley) 5/9/26
 */
/*
 *	Argument data types
 *
 *	If you change these definitions, you must also change the tables
 *	in assizetab.c
 */
#define	TYPB		000	/* byte integer */
#define	TYPW		001	/* word integer */
#define	TYPL		002	/* long integer */
#define	TYPQ		003	/* quad integer */
#define	TYPF		004	/* F float (IEEE single, 4 bytes) */
#define	TYPD		005	/* D float (IEEE double, 8 bytes) */
#define	TYPX		006	/* X float (IEEE extended, 10 bytes) */
#define	TYPNONE		007	/* when nothing */
#define	TYPLG		3	/* number of bits the above take up */

#define TYPMASK ((1<<TYPLG)-1)	/* the mask (assumes 2's comp arith) */
/*
 *	Constructors and extractors for argument access kinds and types
 */
#define	A_CONS(access, type)	((access) | (type))
#define	A_ACCEXT(consed)	((consed) & (TYPMASK << TYPLG))
#define	A_TYPEXT(consed)	((consed) & TYPMASK)

/*
 * Argument access types used to test validity of operands to operators
 */
#define	ACCR	(1<<TYPLG)			/* read */
#define	ACCW	(2<<TYPLG)			/* write */
#define	ACCB	(4<<TYPLG)			/* branch displacement */
#define	ACCA	(8<<TYPLG)			/* address only */
#define	ACCM	(ACCR | ACCW)			/* modify */
#define	ACCI	(ACCB | ACCR)			/* XFC code */

#define ACCESSMASK	(ACCA | ACCR | ACCW | ACCB)	/* the mask */

/*
 *	Construction of TYPX and ACCX, to make the instrs table
 *	easy to use and read.
 */
/*
 *	For real memory address
 */
#define	A_AB	A_CONS(ACCA, TYPB)
#define	A_AW	A_CONS(ACCA, TYPW)
#define	A_AL	A_CONS(ACCA, TYPL)
#define	A_AQ	A_CONS(ACCA, TYPQ)
#define	A_AF	A_CONS(ACCA, TYPF)
#define	A_AD	A_CONS(ACCA, TYPD)
#define	A_AX	A_CONS(ACCA, TYPX)
/*
 *	For real memory addresses, or register addresses
 */
#define	A_VB	A_CONS(ACCR, TYPB)
#define	A_VW	A_CONS(ACCR, TYPW)
#define	A_VL	A_CONS(ACCR, TYPL)
#define	A_VQ	A_CONS(ACCR, TYPQ)
#define	A_VF	A_CONS(ACCR, TYPF)
#define	A_VD	A_CONS(ACCR, TYPD)
#define	A_VX	A_CONS(ACCR, TYPX)
/*
 *	For branch displacement
 */
#define	A_BB	A_CONS(ACCB, TYPB)
#define	A_BW	A_CONS(ACCB, TYPW)
#define	A_BL	A_CONS(ACCB, TYPL)
/*
 *	For modification
 */
#define	A_MB	A_CONS(ACCM, TYPB)
#define	A_MW	A_CONS(ACCM, TYPW)
#define	A_ML	A_CONS(ACCM, TYPL)
#define	A_MQ	A_CONS(ACCM, TYPQ)
#define	A_MF	A_CONS(ACCM, TYPF)
#define	A_MD	A_CONS(ACCM, TYPD)
#define	A_MX	A_CONS(ACCM, TYPX)
/*
 *	For reading
 */
#define	A_RB	A_CONS(ACCR, TYPB)
#define	A_RW	A_CONS(ACCR, TYPW)
#define	A_RL	A_CONS(ACCR, TYPL)
#define	A_RQ	A_CONS(ACCR, TYPQ)
#define	A_RF	A_CONS(ACCR, TYPF)
#define	A_RD	A_CONS(ACCR, TYPD)
#define	A_RX	A_CONS(ACCR, TYPX)
/*
 *	For writing
 */
#define	A_WB	A_CONS(ACCW, TYPB)
#define	A_WW	A_CONS(ACCW, TYPW)
#define	A_WL	A_CONS(ACCW, TYPL)
#define	A_WQ	A_CONS(ACCW, TYPQ)
#define	A_WF	A_CONS(ACCW, TYPF)
#define	A_WD	A_CONS(ACCW, TYPD)
#define	A_WX	A_CONS(ACCW, TYPX)

#ifndef INSTTAB
/*
 *	Define what the entries in the table look like.
 *	This is only used for adb and sdb; not for as.
 */
#define	INSTTAB
struct insttab{
	char	*iname;
	u_char	eopcode;
	u_char	popcode;
	char	nargs;
	u_char	argtype[6];
} insttab[];

#define	OP(name,eopcode,popcode,nargs,a1,a2,a3,a4,a5,a6) \
	{name,eopcode,popcode,nargs,a1,a2,a3,a4,a5,a6}

#endif INSTTAB

/*
 *	Definitions for the escape/prefix bytes
 *
 *	i386 uses the VAX two-level opcode model repurposed for
 *	the x86 prefix byte system:
 *
 *	CORE	(0x00)	no prefix — single-byte opcode, no overrides
 *	ESCD	(0x0F)	two-byte opcode escape — next byte is the real opcode
 *	PREF66	(0x66)	operand size override prefix
 *	PREF67	(0x67)	address size override prefix
 *	PREFF0	(0xF0)	LOCK prefix
 *	PREFF2	(0xF2)	REPNE/REPNZ prefix
 *	PREFF3	(0xF3)	REP/REPE/REPZ prefix
 *
 *	Note: segment override prefixes (0x26,0x2E,0x36,0x3E,0x64,0x65)
 *	are emitted directly by ascode.c and do not use this table.
 */
#define	CORE	0x00		/* no prefix */
#define	ESCD	0x0F		/* two-byte opcode escape */
#define	PREF66	0x66		/* operand size override */
#define	PREF67	0x67		/* address size override */
#define	PREFF0	0xF0		/* LOCK prefix */
#define	PREFF2	0xF2		/* REPNE/REPNZ prefix */
#define	PREFF3	0xF3		/* REP/REPE/REPZ prefix */

/* Immediate operand access macros */
#define A_IB A_CONS(ACCI, TYPB)
#define A_IW A_CONS(ACCI, TYPW)
#define A_IL A_CONS(ACCI, TYPL)
#define A_IQ A_CONS(ACCI, TYPQ)
#define A_IF A_CONS(ACCI, TYPF)
#define A_ID A_CONS(ACCI, TYPD)
#define A_IX A_CONS(ACCI, TYPX)
