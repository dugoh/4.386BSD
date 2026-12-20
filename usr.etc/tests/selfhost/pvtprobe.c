/*
 * pvtprobe.c -- the shapes a yacc parser uses, and nothing else.
 *
 * The port-built ccom dies in `tymerge', with p1 = 0x12 -- a small integer
 * used as a NODE* -- while ccom compiled by the VAX accepts the same input.
 * The call site in the generated parser is
 *
 *	defid( tymerge(yypvt[-1].nodep, yypvt[-0].nodep), curclass );
 *
 * so the suspect is `yypvt[-1].nodep': a NEGATIVE CONSTANT index through a
 * register-resident pointer to a union whose members are an int and a
 * pointer.  That is four separate things the code generator has to get
 * right, and each one is isolated below.
 *
 * Compiled by the same ccom on the VAX, with -e for the tree and the .s
 * kept on the host, so the answer is read rather than inferred.
 */

#define	NIL	((NODE *)0)

typedef	union ndu NODE;

/*
 * The same shape as ndu.h: a union of structs that share a four-int
 * prefix, one variant ending in two pointers and one in two ints.
 */
union ndu {
	struct {
		int	op;
		int	rall;
		int	type;
		int	su;
		char	*name;
		int	stalign;
		NODE	*left;
		NODE	*right;
	} in;
	struct {
		int	op;
		int	rall;
		int	type;
		int	su;
		char	*name;
		int	stalign;
		long	lval;
		int	rval;
	} tn;
	struct {
		int	op;
		int	cdim;
		int	type;
		int	csiz;
	} fn;
};

/*
 * The parser's own declaration: a union of an int and a pointer, held in a
 * register variable, indexed with a constant.
 */
union sem {
	int	intval;
	NODE	*nodep;
};

union sem	pv[8];
NODE		nd[4];

/*
 * The exact expression.  `register' matters: pcc gives a register variable
 * a fixed register rather than a stack slot, and the address arithmetic then
 * goes down a different path.
 */
pvt1(k)
	register int k;
{
	register union sem *yypvt;

	yypvt = &pv[k];
	return (yypvt[-1].nodep);
}

/*
 * The same with no `register', so the pointer lives in the frame.
 */
pvt2(k)
	register int k;
{
	union sem *yypvt;

	yypvt = &pv[k];
	return (yypvt[-1].nodep);
}

/*
 * And the dereference that follows it, which is where the tree showed the
 * outer U* going missing before.
 */
pvt3(k)
	register int k;
{
	register union sem *yypvt;

	yypvt = &pv[k];
	return (yypvt[-1].nodep->in.op);
}

/*
 * Writing through it, which is what the parser does first.
 */
pvt4(k, v)
	register int k;
	register int v;
{
	register union sem *yypvt;

	yypvt = &pv[k];
	yypvt[-1].nodep->in.op = v;
	return (nd[0].in.op);
}

/*
 * A union member read as a pointer when the last store was to the int
 * member.  This is the property the parser relies on: yylval is one union,
 * and which member is live is not tracked.
 */
pvt5()
{
	pv[0].nodep = &nd[2];
	pv[0].intval = 0;
	pv[0].nodep = &nd[3];
	return (pv[0].nodep == &nd[3]);
}

/*
 * A pointer to a union, advanced and read back -- yypv is walked this way.
 */
pvt6(k)
	register int k;
{
	register union sem *q;
	register int i;
	register NODE *last;

	last = NIL;
	for (q = pv, i = 0; i < k; i++, q++)
		last = q->nodep;
	return (last == NIL ? -1 : 1);
}

/*
 * Negative constant index, non-register, through an int array -- the same
 * arithmetic with no union in the way.
 */
int	iv[8];

pvt7(k)
	register int k;
{
	register int *p;

	p = &iv[k];
	return (p[-1]);
}

/*
 * Struct member at a large offset, which is the `left' field of `in'.
 */
pvt8(k)
	register int k;
{
	register NODE *p;

	p = &nd[k];
	return (p->in.left == NIL);
}

/*
 * ── The value stack itself ──
 *
 *	The parser pushes with
 *
 *		++yypv;
 *		*yypv = yyval;
 *
 *	where YYSTYPE is a union of an int and a pointer.  That is a
 *	STRUCTURE ASSIGNMENT THROUGH A POINTER -- four bytes moved from a
 *	global to the slot a register-resident pointer now names -- and it is
 *	the one shape the probes above did not cover.  If it copies the wrong
 *	number of bytes, or copies to the pre-increment slot, the value stack
 *	holds the previous symbol's value and the grammar sees nonsense.
 *
 *	Simulated exactly: same declaration, same sequence, same types.
 */

union sem	vstack[6];
union sem	vglobal;

/*
 * push -- the parser's two lines, in the parser's order.
 */
push(pp)
	register union sem **pp;
{
	register union sem *q;

	q = *pp;
	q = q + 1;
	*pp = q;
	*q = vglobal;
	return (q == &vstack[0] ? 1 : 0);
}

/*
 * push2 -- the same, with the increment written as `++q'.
 */
push2(pp)
	register union sem **pp;
{
	register union sem *q;

	q = *pp;
	++q;
	*pp = q;
	*q = vglobal;
	return (q - &vstack[0]);
}

/*
 * push3 -- and the form that does NOT keep a register: the pointer is a
 * local, so every access is a frame load.
 */
push3(pp)
	union sem **pp;
{
	union sem *q;

	q = *pp;
	++q;
	*pp = q;
	*q = vglobal;
	return (q - &vstack[0]);
}

/*
 * And reading a slot back through a pre-decremented pointer, which is what
 * the reduce does before it looks at $1.
 */
readback(q, n)
	register union sem *q;
	register int n;
{
	register union sem *t;

	t = q;
	q = q - n;
	return (t[0].nodep == &nd[n % 4] ? 1 : 2);
}
