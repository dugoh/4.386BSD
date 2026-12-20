#ifndef ops_i386_h
#define ops_i386_h

/*
 *	No Optab and no SYSSIZE.
 *
 *	Both belong to a machine whose opcode byte describes its operands and
 *	whose system calls are a numbered table.  This machine has neither, so
 *	neither type is declared -- an unused `struct Optab' in the header
 *	would invite a later reader to fill it in and wonder why nothing
 *	decoded.
 */

String regname[] ;
optab_init(/*  */);
#endif
