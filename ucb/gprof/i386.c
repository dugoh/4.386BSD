/*
 * i386.c -- the machine-dependent half of gprof for the i386.
 *
 *	Everything gprof does is machine-independent except one thing:
 *	when `-c' (call graph) is asked for, findcall() walks each routine's
 *	text looking for call instructions, so that a call the profiling
 *	code never recorded -- an indirect one, or a program built without
 *	the runtime -- still shows up in the graph.  The VAX finds `calls'
 *	by its mode byte; the Tahoe likewise.  On the i386 a call is
 *
 *		e8 dd dd dd dd		call rel32
 *		ff /2			call *r/m32
 *
 *	and deciding where an instruction STARTS needs its length, which
 *	for x86 means decoding the instruction -- an opcode on its own says
 *	almost nothing, and a `0xe8' byte inside another instruction's
 *	immediate is not a call.  gprof's VAX code walks a mode byte
 *	because a VAX opcode names its own operand format; here the walk
 *	goes through xdis, the decoder this port already tests against
 *	GNU objdump on its own object code (usr/src/lib/xdis).
 */

#ifndef lint
static char sccsid[] = "@(#)i386.c	--	port";
#endif

#include	"gprof.h"
#include	<machine/vmparam.h>		/* USER_VA */

	/*
	 *	A user program's text is linked at the user window's base --
	 *	cc runs `ld -T 0x40000000 -e start' (bin/cc/cc.c) -- so a
	 *	symbol's value is USER_VA plus its offset in the text
	 *	segment.  textspace holds the bytes from offset 0, so
	 *	address - TEXTBASE is the offset to read.
	 */
#define	TEXTBASE	USER_VA

	/*
	 *	The decoder, from usr/src/lib/xdis/xdis.c.  xdecode() returns
	 *	the instruction's length in bytes and its text.
	 */
extern	int		xdecode();

	/*
	 *	a namelist entry to be the child of indirect calls
	 */
nltype	indirectchild = {
	"(*)" ,				/* the name */
	(unsigned long) 0 ,		/* the pc entry point */
	(unsigned long) 0 ,		/* entry point aligned to histogram */
	(double) 0.0 ,			/* ticks in this routine */
	(double) 0.0 ,			/* cumulative ticks in children */
	(long) 0 ,			/* how many times called */
	(long) 0 ,			/* how many calls to self */
	(double) 1.0 ,			/* propagation fraction */
	(double) 0.0 ,			/* self propagation time */
	(double) 0.0 ,			/* child propagation time */
	(bool) 0 ,			/* print flag */
	(int) 0 ,			/* index in the graph list */
	(int) 0 , 			/* graph call chain top-sort order */
	(int) 0 ,			/* internal number of cycle on */
	(struct nl *) &indirectchild ,	/* pointer to head of cycle */
	(struct nl *) 0 ,		/* pointer to next member of cycle */
	(arctype *) 0 ,			/* list of caller arcs */
	(arctype *) 0 			/* list of callee arcs */
};

findcall( parentp , p_lowpc , p_highpc )
	nltype		*parentp;
	unsigned long	p_lowpc;
	unsigned long	p_highpc;
{
	unsigned char	*instructp;
	unsigned long	off;
	unsigned long	end;
	long		length;
	nltype		*childp;
	unsigned long	destpc;
	unsigned long	disp;
	char		dtext[256];

	if ( textspace == 0 ) {
		return;
	}
	if ( p_lowpc < s_lowpc ) {
		p_lowpc = s_lowpc;
	}
	if ( p_highpc > s_highpc ) {
		p_highpc = s_highpc;
	}
	/*
	 *	An address below TEXTBASE or above it has no place in the
	 *	text buffer: the symbol table and the profile header both
	 *	live in the program's own address space, and only the text
	 *	segment is in textspace.  Refuse rather than index outside it.
	 */
	if ( p_lowpc < TEXTBASE || p_highpc <= p_lowpc ) {
		return;
	}
	off = p_lowpc - TEXTBASE;
	end = p_highpc - TEXTBASE;
	if ( end > (unsigned long) xbuf.a_text ) {
		end = (unsigned long) xbuf.a_text;
	}
	if ( off >= end ) {
		return;
	}
#	ifdef DEBUG
	if ( debug & CALLDEBUG ) {
		printf( "[findcall] %s: 0x%x to 0x%x\n" ,
		    parentp -> name , p_lowpc , p_highpc );
	}
#	endif DEBUG
	for ( instructp = textspace + off ;
	      instructp < textspace + end ;
	      instructp += length ) {
		length = xdecode( instructp , dtext );
		if ( length <= 0 ) {
			break;
		}
		if ( *instructp == CALLS ) {
			/*
			 *	A direct call: one opcode, then a signed
			 *	displacement relative to the NEXT instruction.
			 *	Built from the bytes as unsigned so the sign
			 *	comes out right by wrapping; the sums are in
			 *	unsigned long, which is 32 bits here.
			 */
			disp = (unsigned long) instructp[1]
			    | ( (unsigned long) instructp[2] << 8 )
			    | ( (unsigned long) instructp[3] << 16 )
			    | ( (unsigned long) instructp[4] << 24 );
			destpc = (unsigned long)( instructp - textspace )
			    + TEXTBASE + 5 + disp;
#			ifdef DEBUG
			if ( debug & CALLDEBUG ) {
				printf( "[findcall]\t0x%x:call 0x%x\n" ,
				    instructp - textspace , destpc );
			}
#			endif DEBUG
			if ( destpc >= s_lowpc && destpc <= s_highpc ) {
				childp = nllookup( destpc );
				if ( childp != 0 && childp -> value == destpc ) {
					/*
					 *	a hit
					 */
					addarc( parentp , childp , (long) 0 );
				}
			}
		} else if ( *instructp == 0xff &&
			    ( instructp[1] & 0x38 ) == 0x10 ) {
			/*
			 *	call *r/m32: the reg field of the ModR/M
			 *	byte is 2, which is (0xff >> 3) & 7 in the
			 *	byte after the opcode.  A call through a
			 *	pointer: gprof's indirect child.
			 */
			addarc( parentp , &indirectchild , (long) 0 );
		}
	}
}
