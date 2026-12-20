/*
 * envdump -- print argv and the environment, then exit.
 *
 *	Installed as root's shell for one experiment: it says exactly what
 *	login(1) hands a new session, so a corrupted environment can be seen
 *	rather than inferred from what the shell does with it.
 */

extern	int	write();
extern	void	exit();

char	**environ;

/*
*	The bytes, not just the text.  A string written with a stride of 4
*	reads as "H<garbage>S<garbage>v" in text and is unmistakable in hex,
*	and which is which decides where to look for the writer.
*/
char	hextab[] = "0123456789abcdef";

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	long n;
{
	char b[24];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n < 0) {
		put("-");
		n = -n;
	}
	if (n == 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

/*
 *	putb -- up to n bytes, stopping at the NUL.  put() counts to the NUL,
 *	and a corrupted entry may not have one within reach.
 */
putb(s, n)
	register char *s;
	int n;
{
	register int i;

	for (i = 0; i < n && s[i]; i++)
		;
	if (i > 0)
		write(1, s, i);
}

puthex(s, n)
	register char *s;
	int n;
{
	register int i, c;
	char b[4];

	put(" hex ");
	for (i = 0; i < n && s[i]; i++) {
		c = s[i] & 0xff;
		b[0] = hextab[(c >> 4) & 0xf];
		b[1] = hextab[c & 0xf];
		b[2] = ' ';
		b[3] = 0;
		put(b);
	}
}

putx(n)
	int n;
{
	char b[9];
	register int i;

	for (i = 0; i < 8; i++)
		b[i] = hextab[(n >> (28 - 4 * i)) & 0xf];
	b[8] = 0;
	put(b);
}

slen(s)
	register char *s;
{
	register int n;

	for (n = 0; n < 512 && s[n]; n++)
		;
	return (n);
}

main(argc, argv)
	int argc;
	char **argv;
{
	register int i;

	put("ENVDUMP START\n");
	put("ENVDUMP ARGC ");
	putn(argc);
	put("\n");
	for (i = 0; i < argc; i++) {
		put("ENVDUMP ARGV ");
		putn(i);
		put(" len ");
		putn(slen(argv[i]));
		put(" [");
		putb(argv[i], 64);
		put("]");
		puthex(argv[i], 32);
		put("\n");
	}
	for (i = 0; i < 20 && environ[i]; i++) {
		put("ENVDUMP ENV ");
		putn(i);
		put(" at ");
		putx((int)environ[i]);
		put(" len ");
		putn(slen(environ[i]));
		put(" [");
		putb(environ[i], 64);
		put("]");
		puthex(environ[i], 32);
		put("\n");
	}
	put("ENVDUMP PTR argv ");
	putx((int)argv);
	put(" environ ");
	putx((int)environ);
	put("\n");
	put("ENVDUMP ENVC ");
	putn(i);
	put("\n");
	put("ENVDUMP DONE\n");
	exit(0);
}
