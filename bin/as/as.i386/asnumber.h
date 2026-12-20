/*
 *	Copyright (c) 1982 Regents of the University of California.
 *	All rights reserved.  The Berkeley software License Agreement
 *	specifies the terms and conditions for redistribution.
 *
 *	@(#)asnumber.h	7.1 (Berkeley) 5/9/26
 */

/*
 *	i386 number representations.
 *	i386 is little-endian, like VAX and Tahoe.
 *	Floating point is IEEE 754: single (4 bytes), double (8 bytes),
 *	and extended precision (10 bytes, x87 format).
 */

union Ib_int{			/* byte */
	u_char	Ib_uchar[1];
	char	Ichar;
};
union Iw_int{			/* word */
	u_char	Iw_uchar[2];
	u_short	Iw_ushort[1];
	short	Iw_short;
};
union Il_int{			/* long word */
	u_char	Il_uchar[4];
	u_short	Il_ushort[2];
	u_int	Il_ulong[1];
	int	Il_long;
};

union Iq_int{			/* quad word */
	u_char	Iq_uchar[8];
	u_short	Iq_ushort[4];
	u_int	Iq_ulong[2];
};

/*
 *	IEEE float formats.
 *	The native VAX C compiler uses VAX F-float/D-float internally,
 *	but we define the storage unions for IEEE format since i386
 *	object files must contain IEEE values.
 *
 *	IEEE single: 1 sign, 8 exponent (excess 127), 23 mantissa
 *	IEEE double: 1 sign, 11 exponent (excess 1023), 52 mantissa
 *	IEEE extended (x87): 1 sign, 15 exponent (excess 16383), 64 mantissa
 */
union Ff_float{			/* IEEE single */
	u_char	Ff_uchar[4];
	u_short	Ff_ushort[2];
	u_int	Ff_ulong[1];
	float	Ff_value;
};

union Fd_float{			/* IEEE double */
	u_char	Fd_uchar[8];
	u_short	Fd_ushort[4];
	u_int	Fd_ulong[2];
	double	Fd_value;
};

union Fx_float{			/* IEEE extended (x87 80-bit) */
	u_char	Fx_uchar[10];
	u_short	Fx_ushort[5];
	u_int	Fx_ulong[3];	/* 10 bytes padded to 12 */
};

struct	as_number{
	union {
		union Ib_int	numIb_int;
		union Iw_int	numIw_int;
		union Il_int	numIl_int;
		union Iq_int	numIq_int;
		union Ff_float	numFf_float;
		union Fd_float	numFd_float;
		union Fx_float	numFx_float;
	}num_num;
	char	num_tag;		/* the key field: TYPB..TYPUNPACKED */
	char	num_sign;		/* when unpacked, the sign */
	short	num_exponent;		/* when unpacked, the unexcessed exp */
};
typedef struct as_number	Bignum;

extern	Bignum	Znumber;		/* one all zero'ed out */

#define	num_uchar	num_num.numIq_int.Iq_uchar
#define	num_uint	num_num.numIq_int.Iq_ulong
#define	num_ulong	num_num.numIq_int.Iq_ulong
#define	num_ushort	num_num.numIq_int.Iq_ushort
/*
 *	The following definitions must all be consistent.
 *	They define the granularity of working on longs, quad and
 *	extended precision words.  Currently, the granularity
 *	is 32 bits in a chunk.
 *
 *	CH_N = 3 gives 96 bits, enough for 80-bit extended precision
 *	plus some headroom for unpacked representation.
 */
#define	CH_N		3		/* number of pieces */
#define	CH_BITS		32		/* number of bits per piece */
#define	CH_FIELD(x)	((x).num_num.numFx_float.Fx_ulong)
typedef	u_int		*chptr;		/* basic data type */
#define	SIGNBIT		0x80000000

#define	HOC		(CH_N - 1)	/* high order chunk */
/*
 *	These values were computed using dc, so are exact.
 *	Only MAXINT_10 and MAXINT_5 are used in the programs.
 */
#define	MAXINT_1	2147483648
#define	MAXINT_10	214748364
#define	MAXINT_5	429496729

Bignum as_atoi();		/* converts string to integer */
Bignum as_atof();		/* converts string to float */
Bignum bigatof();		/* converts string to float */
Bignum floatconvert();		/* converts amongst float #s */
Bignum intconvert();		/* converts amongst float #s */
Bignum bignumconvert();		/* converts amongst float #s */
Bignum bignumpack();		/* converts UNPACKED bignum to bignum */
Bignum bignumunpack();		/* converts bignum to UNPACKED bignum */

/*
 *	Definitions for overflows.
 */
typedef u_int	Ovf;

#define	OVF_ADDV	(1<<0)	/* integer: adding two vectors overflowed */
#define	OVF_LSHIFT	(1<<1)	/* integer: left shifting a vector lost bits */
#define	OVF_POSOVF	(1<<2)	/* integer: positive number overflowed */
#define	OVF_MAXINT	(1<<3)	/* integer: the number was the maxint + 1*/
#define	OVF_F		(1<<4)	/* float: F overflow */
#define	OVF_D		(1<<5)	/* float: D overflow */
#define	OVF_X		(1<<6)	/* float: X overflow (extended) */
#define	OVF_OVERFLOW	(1<<9)	/* overflow in conversion */
#define	OVF_UNDERFLOW	(1<<10)	/* underflow in conversion */

Ovf	posovf();
Ovf	numclear();
Ovf	numshift();
Ovf	numaddv();
Ovf	numaddd();
Ovf	num1comp();
Ovf	numnegate();

/*
 *	Definitions to unpack big numbers into
 *	a fraction and excess-free exponent, and
 *	an copy bits for the sign.
 *
 *	The fraction is represented as a normalized binary number,
 *	96 bits long (CH_N * CH_BITS), with the binary point
 *	between the high bit and the next lower bit.
 *	The high bit is always assumed to be one for
 *	normalized numbers.
 */
/*
 *	There was a `struct ty_bigdesc' and a `ty_bigdesc[]' table here,
 *	describing how a VAX F/D float's bytes map onto a target's IEEE
 *	fields.  floattab.c defined the table with every map entry NOTAKE,
 *	under a header saying "TODO: Fill in actual IEEE 754 packing maps ...
 *	Currently stubbed out", and NOTHING referenced either.
 *
 *	It is gone, because it made the tree lie: this is an IEEE target, so
 *	the assembler never has a VAX bit pattern to convert.  as_atof()
 *	stores atof()'s result into the union's float/double member and
 *	asparse.c writes those bytes straight out -- see the note there.
 */
/*
 *	Bit manipulations
 */
#define ONES(n) ((1 << (n)) - 1)
/*
 *	Assertions
 */
#if 1
#define assert(x, str) if (!(x)) panic("%s%s\n", "x", str)
#else
#define assert(x, str)
#endif
