/*
 * ccsum.c -- one number that says whether two compilers agree.
 *
 * The comparison cannot happen in one place: the VAX's ccom is VAX code and
 * runs on the build host, the port's ccom is i386 code and runs only inside
 * the emulated machine.  So each side compiles the same file, and what
 * crosses the boundary is a checksum of the assembly.
 *
 * Reads /t.s (the assembly ccom just wrote) and prints
 *
 *	CCSUM <bytes> <lines> <sum>
 *
 * with sum a plain byte sum: trivial on purpose, because this program is
 * itself compiled by the port's compiler and a clever checksum would be one
 * more thing that could be miscompiled.
 */

puts8(s)
	char *s;
{
	register char *p;
	register int n;

	for (p = s, n = 0; *p++; n++)
		;
	write(2, s, n);
}

putnum9(n)
	register unsigned n;
{
	char b[16];
	register int i;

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

main()
{
	char	buf[256];
	register int fd, n, i, lines;
	register unsigned sum, bytes;

	fd = open("/t.s", 0);
	if (fd < 0) {
		puts8("CCSUM NOFILE\n");
		return (1);
	}
	sum = 0;
	bytes = 0;
	lines = 0;
	while ((n = read(fd, buf, sizeof buf)) > 0) {
		for (i = 0; i < n; i++)
			if (buf[i] == '\n')
				lines++;
		for (i = 0; i < n; i++)
			sum = sum + (unsigned char)buf[i];
		bytes = bytes + n;
	}
	close(fd);
	puts8("CCSUM ");
	putnum9(bytes);
	puts8(" ");
	putnum9((unsigned)lines);
	puts8(" ");
	putnum9(sum);
	puts8("\n");
	for (;;)
		pause();
}
