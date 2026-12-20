/*
 * Do string literals in an initializer list survive?
 *
 * This is the reason ioconf.c carries numeric driver ids instead of names:
 * the note there says a literal "is emitted into the middle of the list".
 * The shapes below separate the cases, and because this is also a *program*
 * the answer is read from the running image rather than from the assembly.
 *
 * (a) literal in a struct array with scalars around it
 * (b) literal in a plain char * array
 * (c) literal on its own
 * (d) struct with the literal first
 */
struct d { int id; char *name; int port; };

struct d lit_a[] = {
	{ 1, "pc",      0x20 },
	{ 2, "console", 0x3f8 },
	{ 0, 0, 0 }
};

char *lit_b[] = { "alpha", "beta" };

char *lit_c = "gamma";

struct e { char *name; int irq; };
struct e lit_d[] = {
	{ "wd", 14 },
	{ "fd", 6 },
	{ 0, 0 }
};

static int
same(s, t)
	char *s, *t;
{
	/*
	 * Both pointers advance.  The first version of this advanced only
	 * s -- `if (*s++ == 0)' -- so it compared s[0] with t[0], then s[1]
	 * with t[0], and answered "different" for two identical strings.
	 * That failure was then read as a compiler bug for a while; it was
	 * this function.
	 */
	while (*s == *t)
		if (*s++ == 0)
			return (1);
		else
			t++;
	return (0);
}

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

main()
{
	register int bad;

	bad = 0;
	if (!same(lit_a[0].name, "pc"))
		bad |= 1;
	if (!same(lit_a[1].name, "console"))
		bad |= 2;
	if (lit_a[0].id != 1 || lit_a[1].id != 2)
		bad |= 4;
	if (lit_a[0].port != 0x20 || lit_a[1].port != 0x3f8)
		bad |= 8;
	if (!same(lit_b[0], "alpha") || !same(lit_b[1], "beta"))
		bad |= 16;
	if (!same(lit_c, "gamma"))
		bad |= 32;
	if (!same(lit_d[0].name, "wd") || lit_d[0].irq != 14)
		bad |= 64;
	if (!same(lit_d[1].name, "fd") || lit_d[1].irq != 6)
		bad |= 128;

	if (bad == 0)
		put("LITOK\n");
	else
		put("LITBAD\n");
	return (bad);
}
