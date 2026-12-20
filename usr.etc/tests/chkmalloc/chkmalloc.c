/*
 * chkmalloc.c -- does malloc() work?
 *
 * brk() (sysent 17) went unwired for a long time, so every sbrk() returned -1
 * and every malloc() failed.  Nothing said so: _flsbuf() calls malloc() for
 * its buffer, falls back to one write(2) per character when it fails, and
 * output still appeared -- slowly.  So this asks the question directly.
 *
 * It also checks the two things that make a heap usable rather than merely
 * non-NULL: that separate allocations do not overlap, and that a freed block
 * can be handed out again.
 */

#define	N	64

extern	char *sbrk();
extern	char *malloc();
extern	void free();
extern	int getpagesize();

char	*a, *b, *c;
char	*freed;

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	int n;
{
	char	b[12];
	register int i, j;
	char	d[12];

	i = 0;
	if (n < 0) {
		b[i++] = '-';
		n = -n;
	}
	j = 0;
	do {
		d[j++] = '0' + (n % 10);
		n /= 10;
	} while (n);
	while (j > 0)
		b[i++] = d[--j];
	b[i++] = '\n';
	write(1, b, i);
}

main()
{
	register int i, bad;

	bad = 0;
	put("MALLOC-START\n");

	/*
	 *	sbrk() itself, first: a malloc that fails because brk() does is
	 *	a different fault from one that fails on its own, and this is
	 *	the line that says which.
	 */
	a = sbrk(0);
	if (a == (char *)-1) {
		put("SBRK-FAILED\n");
		return (4);
	}
	a = sbrk(1024);
	if (a == (char *)-1) {
		put("SBRK-GROW-FAILED\n");
		return (5);
	}
	put("sbrk-ok\n");
	a = malloc(N);
	put("post-malloc\n");
	if (a == 0) {
		put("MALLOC-NULL\n");
		return (1);
	}
	put("a-ok\n");
	for (i = 0; i < N; i++)
		a[i] = 'A';

	b = malloc(N);
	if (b == 0) {
		put("MALLOC-B-NULL\n");
		return (2);
	}
	put("b-ok\n");
	for (i = 0; i < N; i++)
		b[i] = 'B';

	/* the two must not overlap, and both still hold what was written */
	for (i = 0; i < N; i++) {
		if (a[i] != 'A')
			bad |= 1;
		if (b[i] != 'B')
			bad |= 2;
	}
	/*
	 * A larger allocation, because a heap that works for 64 bytes and not
	 * for 4096 is a heap with a broken sbrk growth path.
	 */
	c = malloc(4096);
	if (c == 0) {
		put("MALLOC-C-NULL\n");
		return (3);
	}
	for (i = 0; i < 4096; i++)
		c[i] = 'C';
	for (i = 0; i < 4096; i += 512)
		if (c[i] != 'C')
			bad |= 4;

	free(b);
	freed = malloc(N);
	if (freed == 0)
		bad |= 8;

	put("bad=");
	putn(bad);
	if (bad == 0)
		put("MALLOCOK\n");
	else
		put("MALLOCBAD\n");
	return (bad);
}
