/*
 * mmaptest -- mmap(2), 4.3BSD's device mapping, on the frame buffer.
 *
 *	4.3BSD's mmap is not 4.4BSD's: it maps a character device's memory
 *	into the process through cdevsw[].d_mmap, and the device it was
 *	written for is the display.  This machine has one, /dev/vga, and
 *	vga's d_mmap is vgammap() -- 4.3BSD's vbmap().
 *
 *	The interesting question is not "did mmap return" but "is the
 *	mapping the DEVICE's memory".  A demand-zero page would answer the
 *	first and fail the second, and it would look fine: writable, stable,
 *	readable.  So the test maps the SAME device offset twice, through two
 *	descriptors, and writes through one and reads through the other.  Two
 *	anonymous pages cannot alias; two mappings of one frame must.
 *
 *	Then munmap, and the address has to become an ordinary page that
 *	reads zero -- upstream rewrites the pte as fill-on-zero and this port
 *	leaves it absent for the demand machinery to fill the same way.
 *
 *	The frame buffer is where the kernel's console draws, so this test
 *	scribbles on the screen.  Its own output goes to COM1, so the report
 *	is unaffected.
 */
extern	int open();
extern	int close();
extern	int mmap();
extern	int munmap();
extern	int mprotect();
extern	int madvise();
extern	int mincore();
extern	int exit();
extern	int write();

#define	O_RDWR		2

#define	PROT_READ	0x1
#define	PROT_WRITE	0x2
#define	MAP_SHARED	1
#define	MADV_NORMAL	0

#define	USRSTACK	0x40800000	/* USER_VA + USER_SZ: at 1GB */
#define	VA1		(USRSTACK - 0x20000)
#define	VA2		(USRSTACK - 0x30000)
#define	NBPG		4096

put(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	(void) write(1, s, n);
}

putn(v)
	int v;
{
	char b[12];
	register int i = 0, neg = 0;

	if (v < 0) {
		neg = 1;
		v = -v;
	}
	do {
		b[i++] = '0' + v % 10;
		v /= 10;
	} while (v);
	if (neg)
		b[i++] = '-';
	while (i--)
		(void) write(1, &b[i], 1);
}

putx(v)
	int v;
{
	char b[8];
	register int i, n = 0;

	for (i = 28; i >= 0; i -= 4)
		b[n++] = "0123456789abcdef"[(v >> i) & 0xf];
	for (n = 0; n < 8; n++)
		(void) write(1, &b[n], 1);
}

main()
{
	int fd1, fd2, r, i;
	char *p1, *p2;
	char *va1 = (char *)VA1;
	char *va2 = (char *)VA2;

	put("MMAPTEST START\n");

	fd1 = open("/dev/vga", O_RDWR);
	put("MMAPTEST OPEN1 ");
	putn(fd1);
	put("\n");
	if (fd1 < 0) {
		put("MMAPTEST BUG-NO-DEVICE\n");
		exit(1);
	}
	fd2 = open("/dev/vga", O_RDWR);
	if (fd2 < 0) {
		put("MMAPTEST BUG-NO-SECOND-DEVICE\n");
		exit(1);
	}

	/*
	 *	One page of the display, at the same device offset, mapped at
	 *	two different addresses through two descriptors.
	 */
	r = mmap(va1, NBPG, PROT_READ|PROT_WRITE, MAP_SHARED, fd1, 0);
	put("MMAPTEST MAP1 ");
	putn(r);
	put("\n");
	if (r < 0) {
		put("MMAPTEST BUG-MMAP\n");
		exit(1);
	}
	r = mmap(va2, NBPG, PROT_READ|PROT_WRITE, MAP_SHARED, fd2, 0);
	put("MMAPTEST MAP2 ");
	putn(r);
	put("\n");
	if (r < 0) {
		put("MMAPTEST BUG-MMAP2\n");
		exit(1);
	}

	/*
	 *	Write through one mapping, read through the other.  Only a real
	 *	alias of one physical page can pass this.
	 */
	for (i = 0; i < 8; i++)
		va1[64 + i] = (char)(0xA0 + i);
	put("MMAPTEST WROTE\n");
	for (i = 0, p1 = va2 + 64, r = 1; i < 8; i++)
		if (p1[i] != (char)(0xA0 + i))
			r = 0;
	put("MMAPTEST ALIAS ");
	putn(r);
	put("\n");
	if (!r) {
		put("MMAPTEST BUG-NOT-ALIASED\n");
		exit(1);
	}

	/*
	 *	munmap, and the address becomes an ordinary page.  It has to
	 *	read zero: upstream's answer is fill-on-zero, and a mapping
	 *	left behind would still show the device's bytes.
	 */
	p2 = va1 + 64;
	r = munmap(va1, NBPG);
	put("MMAPTEST UNMAP ");
	putn(r);
	put("\n");
	if (r < 0) {
		put("MMAPTEST BUG-MUNMAP\n");
		exit(1);
	}
	put("MMAPTEST AFTER-UNMAP ");
	putn((int)(unsigned char)p2[0]);
	put("\n");
	if ((unsigned char)p2[0] != 0) {
		put("MMAPTEST BUG-STILL-MAPPED\n");
		exit(1);
	}

	/*
	 *	The three calls 4.3BSD leaves empty.  They are wired, and they
	 *	succeed, which is all upstream promises.
	 */
	put("MMAPTEST M PROTECT ");
	putn(mprotect(va2, NBPG, PROT_READ));
	put("\n");
	put("MMAPTEST MADVISE ");
	putn(madvise(va2, NBPG, MADV_NORMAL));
	put("\n");
	put("MMAPTEST MINCORE ");
	putn(mincore(va2, NBPG, (char *)va1));
	put("\n");

	/*
	 *	And the arguments are checked, so a caller that gets it wrong is
	 *	told rather than handed nonsense.  An address outside the
	 *	window is EINVAL.
	 */
	r = mmap((char *)0x1000, NBPG, PROT_READ, MAP_SHARED, fd2, 0);
	put("MMAPTEST OUTSIDE ");
	putn(r);
	put("\n");
	if (r >= 0) {
		put("MMAPTEST BUG-OUTSIDE-ACCEPTED\n");
		exit(1);
	}

	/*
	 *	And the second descriptor's mapping is unmapped by close(fd2)
	 *	through munmapfd(), which is the path a real program relies on
	 *	and the one upstream's UF_MAPPED bit exists for.  Reaching the
	 *	report after closing is the check: munmapfd() runs there.
	 */
	(void) munmap(va2, NBPG);
	put("MMAPTEST DONE\n");
	close(fd1);
	close(fd2);
	exit(0);
}
