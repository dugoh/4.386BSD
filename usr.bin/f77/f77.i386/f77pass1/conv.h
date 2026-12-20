/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)conv.h	5.1 (Berkeley) 6/7/85
 */

/*
 * PORT: the release refuses to compile unless host AND target are both VAX.
 * Both halves needed looking at, and they turned out to need different
 * answers.
 *
 * THE TARGET half is about which bits go into the object file.  This file
 * still describes the VAX double layout, and what a Fortran literal becomes
 * is now decided in i386.c's ieee_bytes(), which builds IEEE 754 words
 * arithmetically from the value -- not by storing it in a host double and
 * taking the bytes.  So the target half no longer holds the port back, and
 * F4a is where that changed.
 *
 * THE HOST half is about struct Dreal BELOW, and it was the real obstacle.
 * conv.c uses that struct to ask a VAX question -- "is this a reserved
 * operand?" -- by reading a stored double through the VAX's bit fields.  On
 * a host whose double is IEEE 754 those fields land somewhere else
 * entirely: the "sign" field falls in the middle of the mantissa, so the
 * test would call an ordinary negative literal a reserved operand about
 * half the time, and the min/max bounds beside it are VAX bit patterns that
 * read as astronomically large IEEE values.  An F6 cross build of f77pass1
 * stopped here, which is how this was found.
 *
 * The answer is not to loosen the guard and hope.  conv.c now compiles its
 * reserved-operand tests and its limit tables under `#if HERE == VAX`, and
 * on any other host uses the values themselves -- 32767, -32768, the 32-bit
 * range, and the IEEE single range -- with no bit games at all, because the
 * stored double IS the value on such a host.  There is no reserved operand
 * on an IEEE machine: the only non-numbers are NaN and the infinities, and
 * a Fortran literal cannot be one.
 *
 * The struct stays because the VAX path still needs it, and that path is
 * still the one the ORACLE is built with.
 */
#if (HERE != VAX) && (HERE != I386)
	}}}}}	WRONG HOST!!!	}}}}}
#endif

/*  The code for converting the types of constants is not  */
/*  portable.  The problems involved in dealing with       */
/*  features such as reserved operands and byte orderings  */
/*  have proven very difficult to deal with in a portable  */
/*  manner.  Because of impending deadlines, I have put    */
/*  off trying to achieve portability.                     */
/*                                                         */
/*                             -Robert Paul Corbett        */
/*                              1983 May 1                 */


#define	BLANK	' '

#define MAXWORD  32767
#define MINWORD -32768

typedef
  struct Dreal
    {
      unsigned fract1: 7;
      unsigned exp: 8;
      unsigned sign: 1;
      unsigned fract2: 16;
      unsigned fract3: 16;
      unsigned fract4: 16;
    }
  dreal;

typedef
  struct Quad
    {
      long word1;
      long word2;
    }
  quad;

typedef
  union RealValue
    {
      double d;
      quad   q;
      dreal  f;
    }
  realvalue;
