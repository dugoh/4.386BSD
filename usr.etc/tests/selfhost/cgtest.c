/*
 * cgtest.c -- does the port's compiler generate correct code?
 *
 * The port's ccom, once compiled BY the port's ccom and run on the machine,
 * rejects function definitions, crashes on `int *p;' (a null pointer plus
 * offset 18) and reports `nidcl error' on a struct.  A declaration like
 * `int x;' is fine.
 *
 * That shape -- broken on exactly the declarator and symbol-table paths --
 * is the signature of a BOOTSTRAP bug: ccom is compiled by ccom, so a
 * construct it gets wrong is wrong in its own front end, and the first
 * place it shows is the code that handles that construct.  The same
 * sources compiled by the VAX's own cc produce a ccom that accepts all of
 * them, so the front end is fine and the code generator is not.
 *
 * This program is the other end of that argument: it is compiled by the
 * port's own i86cc and RUNS on the machine, checking the constructs a
 * compiler front end leans on.  Every check prints ok or FAIL, so the
 * failing line names the construct.
 *
 * Which is why there are no calls to printf: this libc's printf is not the
 * instrument here, and three earlier probes in this port were misled by a
 * broken measuring tool rather than a broken subject.
 */

putsA(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	write(2, s, n);
}

putnumA(n)
	register int n;
{
	char b[12];
	register int i;

	if (n < 0) {
		write(2, "-", 1);
		n = -n;
	}
	if (n == 0) {
		write(2, "0", 1);
		return;
	}
	i = 0;
	while (n > 0) {
		b[i++] = '0' + n % 10;
		n = n / 10;
	}
	while (i > 0)
		write(2, &b[--i], 1);
}

static	int ngood;
static	int	nbad;

/*
 * ck -- one check: `what' got `got', expected `want'.
 */
ck(what, got, want)
	char *what;
	int got;
	int want;
{
	if (got == want) {
		ngood++;
		putsA("  ok    ");
		putsA(what);
		putsA("\n");
		return;
	}
	nbad++;
	putsA("  FAIL  ");
	putsA(what);
	putsA(": got ");
	putnumA(got);
	putsA(", want ");
	putnumA(want);
	putsA("\n");
}

/*
 * ── 1. structures reached through pointers ──
 *
 * Every declarator handler in a compiler walks a struct pointer and reads
 * fields.  Offsets, and the pointer arithmetic that produces them.
 */
struct inner {
	int	i1;
	int	i2;
	int	i3;
	int	i4;
	int	i5;
	int	i6;
};

struct outer {
	char	o0;
	int	o1;		/* offset 4 */
	struct inner *oi;	/* offset 8 */
	int	o3;		/* offset 12 */
	char	*o4;		/* offset 16 */
	int	o5;		/* offset 20 */
	int	o6;		/* offset 24 */
	int	o7;		/* offset 28 */
};

struct inner in1 = { 10, 20, 30, 40, 50, 60 };

struct outer ou;

/*
 * walk -- the classic "follow the pointer" loop, and the reason a
 * struct pointer that arrives as a small integer is a crash and not a
 * wrong answer.
 */
walk(p)
	struct outer *p;
{
	register int sum;
	register struct inner *q;

	sum = 0;
	for (q = p->oi; q; q = (struct inner *)0) {
		sum = sum + q->i1 + q->i2 + q->i3 + q->i4 + q->i5 + q->i6;
	}
	sum = sum + p->o1 + p->o3 + p->o5 + p->o6 + p->o7;
	return (sum);
}

/*
 * ── 2. shorts and chars, signed ──
 */
short	shv[8] = { 1000, -1000, 32767, -32768, -1, 0, 255, -255 };
char	chv[6] = { 'U', -1, -128, 127, 0, 'a' };
unsigned short	ush[4] = { 0, 1, 32768, 65535 };

/*
 * ── 3. a switch with many sparse cases ──
 *
 * A yacc parser is one large switch.  If a jump table or a comparison
 * chain is generated wrongly, the parser takes the wrong action and says
 * "syntax error" -- which is exactly what this port's ccom says.
 */
sw(v)
	register int v;
{
	switch (v) {
	case -1000:	return (1);
	case -1:	return (2);
	case 0:		return (3);
	case 1:		return (4);
	case 2:		return (5);
	case 3:		return (6);
	case 5:		return (7);
	case 8:		return (8);
	case 13:	return (9);
	case 21:	return (10);
	case 34:	return (11);
	case 55:	return (12);
	case 89:	return (13);
	case 144:	return (14);
	case 233:	return (15);
	case 377:	return (16);
	case 610:	return (17);
	case 987:	return (18);
	case 1597:	return (19);
	case 2584:	return (20);
	case 4181:	return (21);
	case 6765:	return (22);
	case 10946:	return (23);
	case 17711:	return (24);
	case 28657:	return (25);
	case 46368:	return (26);
	case 75025:	return (27);
	case 121393:	return (28);
	default:	return (0);
	}
}

/*
 * ── 4. unsigned arithmetic ──
 */
un(x)
	unsigned x;
{
	register unsigned r;

	r = x >> 4;
	r = r | (x << 4);
	return ((int)(r & 0xffff));
}

/*
 * ── 5. indirect calls through a function pointer ──
 *
 * pcc's own front end dispatches through tables of function pointers.
 */
int	fadd(a, b)
	int a, b;
{
	return (a + b);
}

int	fsub(a, b)
	int a, b;
{
	return (a - b);
}

int	(*fp)();

/*
 * ── 6. ?: chains, and `%' and `~' with negatives ──
 */
pick(a, b, c)
	int a, b, c;
{
	return (a > b ? (a > c ? a : c) : (b > c ? b : c));
}

modneg(a, b)
	int a, b;
{
	return (a % b);
}

/*
 * ── 7. goto out of a nested block, and a loop with two exits ──
 */
findn(a, n, want)
	int *a;
	int n;
	int want;
{
	register int i;
	register int found;

	found = -1;
	for (i = 0; i < n; i++) {
		if (a[i] != want)
			continue;
		found = i;
		goto out;
	}
out:
	return (found);
}

int	findv[10] = { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0 };

/*
 * ── 11. A large BSS ──
 *
 *	ccom carries 276KB of tables that must start at zero, and it is the
 *	one program on this machine that does.  If a BSS beyond some size is
 *	not cleared -- or not mapped -- then every one of those tables holds
 *	garbage and the front end behaves exactly as ccom now does: fine on
 *	`int x;', nonsense on a declarator.  So clear-and-read, at a size
 *	worth noticing.
 */
char	bigbss[100000];

/*
 * ccom's own BSS is 276440 bytes.  If a BSS that size is not mapped or not
 * zeroed, every table in ccom holds garbage -- and ccom's symptom is
 * precisely "fine on a declaration, nonsense on a declarator", which is
 * what an uninitialised symbol table looks like.  So the same question, at
 * the size that matters.
 */
char	hugebss[276440];

/*
 * ── 12. A static local, which is BSS with a name ──
 */
static int	statn;
static int	statcount;

/*
 * ── 8. a struct used as an array, and pointer subtraction ──
 */
struct inner tab[4];

/*
 * ── 9. char array of pointers -- pcc's keyword table ──
 */
char	*names[5];

main()
{
	register int i;
	register struct inner *ip;
	register char *cp;

	putsA("CGT-START\n");

	/*
	 * 1. Offsets.  If the struct layout or the field offsets are wrong,
	 * these are wrong, and every declarator in a compiler is wrong with
	 * them.
	 */
	ou.o1 = 1;
	ou.oi = &in1;
	ou.o3 = 3;
	ou.o4 = "x";
	ou.o5 = 5;
	ou.o6 = 6;
	ou.o7 = 7;
	ck("struct pointer walk", walk(&ou), 232);
	ck("inner field through pointer", ou.oi->i6, 60);
	ck("pointer to struct member", *(int *)&ou.o7, 7);

	/*
	 * 2. Signed short and char.
	 */
	ck("short positive", shv[0], 1000);
	ck("short negative", shv[1], -1000);
	ck("short max", shv[2], 32767);
	ck("short min", shv[3], -32768);
	ck("short -1", shv[4], -1);
	ck("char 'U'", chv[0], 'U');
	ck("char -1", chv[1], -1);
	ck("char min", chv[2], -128);
	ck("char max", chv[3], 127);
	ck("unsigned short 32768", ush[2], 32768);
	ck("unsigned short 65535", ush[3], 65535);

	/*
	 * 3. Switch, one case at a time.
	 */
	ck("switch -1000", sw(-1000), 1);
	ck("switch -1", sw(-1), 2);
	ck("switch 0", sw(0), 3);
	ck("switch 3", sw(3), 6);
	ck("switch 13", sw(13), 9);
	ck("switch 55", sw(55), 12);
	ck("switch 144", sw(144), 14);
	ck("switch 987", sw(987), 18);
	ck("switch 6765", sw(6765), 22);
	ck("switch 75025", sw(75025), 27);
	ck("switch 121393", sw(121393), 28);
	ck("switch default", sw(7), 0);

	/*
	 * 4. Unsigned.
	 */
	ck("unsigned rotate", un(0x1234), 0x2363);
	ck("unsigned high bit", un(0x8000), 0x0800);
	/* the mask in un() is 0xffff: 0x12363&0xffff = 0x2363, 0x80800&0xffff
	   0x800.  My first two expectations used 0xff and were simply wrong. */
	ck("unsigned compare", (unsigned)0x80000000 > (unsigned)1, 1);
	ck("signed compare", (int)0x80000000 < (int)1, 1);

	/*
	 * 5. Indirect call.
	 */
	fp = fadd;
	ck("indirect call add", (*fp)(7, 5), 12);
	fp = fsub;
	ck("indirect call sub", (*fp)(7, 5), 2);

	/*
	 * 6. ?: and %.
	 */
	ck("?: a", pick(3, 1, 2), 3);
	ck("?: b", pick(1, 3, 2), 3);
	ck("?: c", pick(1, 2, 3), 3);
	ck("% negative", modneg(-7, 3), -1);
	ck("~0", ~0, -1);

	/*
	 * 7. goto, continue.
	 */
	ck("find 5", findn(findv, 10, 5), 4);
	ck("find 0", findn(findv, 10, 0), 9);
	ck("find missing", findn(findv, 10, 42), -1);

	/*
	 * 8. Array of structs, and the address arithmetic that indexes it.
	 */
	for (i = 0; i < 4; i++) {
		tab[i].i1 = i * 10;
		tab[i].i2 = i * 10 + 1;
	}
	ck("struct array field", tab[3].i1, 30);
	ck("struct array field 2", tab[2].i2, 21);
	ip = &tab[3];
	ck("struct pointer difference", ip - &tab[0], 3);
	ck("pointer then field", (ip - 1)->i1, 20);

	/*
	 * 9. An array of string pointers, walked twice -- pcc's own tables
	 * are exactly this shape.
	 */
	names[0] = "alpha";
	names[1] = "beta";
	names[2] = "gamma";
	names[3] = "delta";
	names[4] = "epsilon";
	ck("string pointer 0", names[0][0], 'a');
	ck("string pointer 2", names[2][2], 'm');
	/*
	 * Each first byte, named.  A scan that finds nothing should be
	 * preceded by evidence about which element it failed to see, and
	 * `names[3]' is where the one unexplained failure in the first run
	 * was.
	 */
	ck("names[0][0] is a", names[0][0], 'a');
	ck("names[1][0] is b", names[1][0], 'b');
	ck("names[2][0] is g", names[2][0], 'g');
	ck("names[3][0] is d", names[3][0], 'd');
	ck("names[4][0] is e", names[4][0], 'e');
	ck("names[3] is delta", names[3][0] + names[3][4], 'd' + 'a');
	/*
	 * The scan, split in two: `cp = names[i]' on its own, then the
	 * comparison.  The first version of this combined them and only
	 * asked whether the result was non-null.
	 */
	cp = names[3];
	ck("assign pointer from array", cp[0], 'd');
	ck("compare dereferenced char", (names[3][0] == 'd'), 1);
	cp = (char *)0;
	for (i = 0; i < 5; i++)
		if (names[i][0] == 'd')
			cp = names[i];
	ck("string scan found delta", cp != (char *)0, 1);

	/*
	 * ── 10. The declarator path, which is where ccom dies ──
	 *
	 *	On the machine the port's ccom rejects every function
	 *	definition, crashes on `int *p;' (dereferencing 0x12) and
	 *	reports `nidcl error' on a struct, while `int x;' is fine.
	 *	So: pointers, function pointers, arrays of pointers, structs
	 *	holding struct pointers, and taking the address of each.
	 */
	{
		register int	**pp;
		register int	*vp;
		register int	nv;

		nv = 41;
		vp = &nv;
		pp = &vp;
		ck("pointer to int", *vp, 41);
		ck("pointer to pointer", **pp, 41);
		ck("address of a local", (vp == &nv), 1);
	}
	fp = fadd;
	ck("function pointer stored", (*fp)(1, 2), 3);
	ip = &tab[1];
	ck("address of array element", ip->i1, 10);
	ck("struct pointer as argument", walk(&ou) > 0, 1);
	ck("address of a global struct", (&ou)->o3, 3);
	{
		register char *np;

		np = (char *)0;
		ck("NULL is zero", np == 0, 1);
	}

	/*
	 * 11. The large BSS starts at zero, and stays where it is put.
	 */
	{
		register int zsum;
		register int at;

		zsum = 0;
		for (at = 0; at < 100000; at++)
			zsum = zsum + bigbss[at];
		ck("100000 bytes of BSS are zero", zsum, 0);
		bigbss[0] = 'A';
		bigbss[99999] = 'Z';
		ck("first byte of the big BSS", bigbss[0], 'A');
		ck("last byte of the big BSS", bigbss[99999], 'Z');
		zsum = 0;
		for (at = 1; at < 99999; at++)
			zsum = zsum + bigbss[at];
		ck("the middle is still zero", zsum, 0);
	}

	/*
	 * 13. A BSS as large as ccom's own.
	 */
	{
		register int zsum;
		register int at;

		zsum = 0;
		for (at = 0; at < 276440; at++)
			zsum = zsum + hugebss[at];
		ck("276440 bytes of BSS are zero", zsum, 0);
		/*
		 * And each page of it is DISTINCT storage: write a
		 * different byte every 1024 and read them all back.  A
		 * window that wraps, or a BSS that overlaps itself, passes
		 * the zero test and fails this one.
		 */
		for (at = 0; at < 276440; at += 1024)
			hugebss[at] = (char)(at / 1024);
		zsum = 0;
		for (at = 0; at < 276440; at += 1024)
			if (hugebss[at] != (char)(at / 1024))
				zsum++;
		ck("every 1K of the big BSS is distinct", zsum, 0);
	}

	/*
	 * 12. Static locals start at zero and keep their value.
	 */
	ck("static local starts at zero", statn, 0);
	statn = 7;
	statcount++;
	statcount++;
	ck("static local keeps its value", statn, 7);
	ck("static counter counts", statcount, 2);

	/*
	 * ── 14. The scale a VARIABLE index gets, by array type ──
	 *
	 *	`names[i]' generated "l^_names[%edi]" -- scale 1 -- while
	 *	`names[3]' correctly became "_names+12".  So the constant
	 *	path knows the element is 4 bytes and the register path
	 *	does not, which means the code generator drops the scale.
	 *
	 *	This separates the possibilities by element type.  Each line
	 *	below is the same shape with one thing changed, and each
	 *	expected value is what the C says it must be.
	 */
	{
		register int k;

		for (k = 0; k < 5; k++)
			ck("char* array, variable index", names[k][0],
			    (k == 0 ? 'a' : k == 1 ? 'b' : k == 2 ? 'g' :
			     k == 3 ? 'd' : 'e'));
		for (k = 0; k < 5; k++)
			ck("char* array, constant picks the same element",
			    (k == 3 ? names[3][0] : 'd'), 'd');
	}
	{
		register int k;
		register char **pp;

		pp = names;
		for (k = 0; k < 5; k++)
			ck("char** pointer, variable index", pp[k][0],
			    (k == 0 ? 'a' : k == 1 ? 'b' : k == 2 ? 'g' :
			     k == 3 ? 'd' : 'e'));
	}
	{
		register int k;
		register int *iv[3];

		iv[0] = &findv[0];
		iv[1] = &findv[4];
		iv[2] = &findv[8];
		for (k = 0; k < 3; k++)
			ck("int* array, variable index", *iv[k], 9 - 4 * k);
	}
	{
		register int k;

		for (k = 0; k < 4; k++)
			ck("struct array, variable index", tab[k].i1, k * 10);
	}
	{
		register int k;

		for (k = 0; k < 10; k++)
			ck("int array, variable index", findv[k], 9 - k);
	}

	putsA("CGT-DONE ok=");
	putnumA(ngood);
	putsA(" fail=");
	putnumA(nbad);
	putsA("\n");
	return (nbad == 0 ? 0 : 1);
}
