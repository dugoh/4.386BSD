/*
 * bssprobe -- is the BSS zero when a program is exec'd?
 *
 *	The kernel's loader reads a program's initialised data from its file
 *	and says, of the BSS, that it need not be written because "a demanded
 *	page is already zero".  That is true of a page the loader NAMES and
 *	the fault handler fills -- pmap_datafault() zeroes the whole page
 *	before reading the file into it -- but it is not true of the page the
 *	data ENDS in.  That page is read straight from the file, and only the
 *	data bytes are written: the rest of it, which is where the BSS begins
 *	whenever the data does not end on a page boundary, keeps whatever the
 *	last owner of that physical page left there.
 *
 *	Measured, and it cost a login: login(1)'s first BSS word is
 *	`char *envinit[1]', the array that setenv() counts when it appends
 *	the first variable.  It held getty's argv -- three pointers to
 *	"-", "Console-1200", "console" -- so setenv counted one entry that
 *	was already there and put HOME/SHELL/TERM/USER/PATH one slot late.
 *	The shell imported environ[0] as a name and reported
 *	"H\x7f\x7f\x02S\x7f\x7f\x02v\x7f\x7f\x02: is not an identifier".
 *
 *	So this program's own .data is a 17-byte table, which puts its BSS
 *	inside the page the data ends in, and it prints the first bytes of
 *	that BSS before anything writes to it.
 *
 *	Run by bssreuse, not by itself: the pages must be dirty first, or a
 *	machine that has just booted hands out zeros and the probe passes for
 *	the wrong reason.
 */

extern	int	write();
extern	void	exit();

char	hextab[] = "0123456789abcdef";

char	bssarea[8192];		/* .bss -- never written before this reads it */

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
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

main()
{
	register int i, dirty;

	put("BSSPROBE START\n");
	put("BSSPROBE AT ");
	putx((int)bssarea);
	put(" LEN ");
	putx((int)sizeof(bssarea));
	put("\n");
	put("BSSPROBE FIRST ");
	for (i = 0; i < 32; i++) {
		putx(bssarea[i] & 0xff);
		put(" ");
	}
	put("\n");

	dirty = 0;
	for (i = 0; i < (int)sizeof(bssarea); i++)
		if (bssarea[i] != 0) {
			if (dirty == 0) {
				put("BSSPROBE FIRST-NONZERO ");
				putx(i);
				put(" VALUE ");
				putx(bssarea[i] & 0xff);
				put("\n");
			}
			dirty++;
		}
	put("BSSPROBE NONZERO ");
	putx(dirty);
	put("\n");
	if (dirty == 0)
		put("BSSPROBE CLEAN\n");
	else
		put("BSSPROBE STALE\n");
	put("BSSPROBE DONE\n");
	exit(0);
}
