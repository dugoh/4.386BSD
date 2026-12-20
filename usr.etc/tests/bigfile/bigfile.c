/*
 * bigfile -- a file big enough to need the SECOND indirect block.
 *
 *	README lists this as untested: `nc_bigfile()` in the kernel writes past
 *	NDADDR and reads back through i_ib[0], and /vmunix is read as whole
 *	blocks past NDADDR, but nothing reaches i_ib[1].  That is a real path in
 *	bmap() -- a different array element, a different allocation, and one
 *	more level of indirection to get wrong -- so "large files work" is a
 *	claim with a hole in it until something writes one.
 *
 *	WHY THIS IS CHEAP.  bmap() allocates the indirect blocks for the block
 *	number it is asked for, even when the data blocks beneath them stay
 *	holes.  So a single byte at the right offset allocates i_ib[0], i_ib[1]
 *	and one data block -- a 16MB file in name, three blocks on disk.  Writing
 *	16MB to prove it would spend minutes of emulator time to test the same
 *	code.
 *
 *	The offset is computed from the geometry rather than hard-coded:
 *	direct blocks 0..NDADDR-1, i_ib[0] covers the next NINDIR, and the block
 *	after that is the first one i_ib[1] can name.  NINDIR is 2048 on this
 *	file system (8KB blocks, 4-byte block numbers), so the boundary is
 *	block 2060.  If geometry changes, the boundary moves with it.
 */
extern	int open();
extern	int close();
extern	int creat();
extern	int write();
extern	int read();
extern	int lseek();
extern	int unlink();
extern	int exit();
extern	int fork();
extern	int wait();
extern	int wait3();

#define	WNOHANG		1
#define	O_RDWR		2

/* inode.h's NDADDR; fs.h's NINDIR is bsize/sizeof(daddr_t) = 8192/4 */
#define	NDADDR		12
#define	NINDIR		2048
#define	BSIZE		8192

#define	FIRST_IB1_BLK	(NDADDR + NINDIR)	/* first block i_ib[1] names */
#define	OFF		(FIRST_IB1_BLK * BSIZE)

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

int
main()
{
	int fd, i, r;
	long off;
	char a, b;

	put("BIGFILE START\n");
	put("BIGFILE OFF ");
	putn(OFF);
	put("\n");

	for (;;) {
		int d = 0;

		if (wait3(&d, WNOHANG, 0) <= 0)
			break;
	}

	/*
	 *	Sparse: one byte at the first block i_ib[1] can reach.  The
	 *	write allocates the two indirect blocks and one data block.
	 */
	fd = creat("/big", 0644);
	if (fd < 0) {
		put("BIGFILE BUG-NO-CREAT\n");
		exit(1);
	}
	off = lseek(fd, OFF, 0);
	put("BIGFILE SEEK ");
	putn((int)off);
	put("\n");
	if (off != OFF) {
		put("BIGFILE BUG-SEEK\n");
		exit(1);
	}
	a = 'Q';
	if (write(fd, &a, 1) != 1) {
		put("BIGFILE BUG-WRITE\n");
		exit(1);
	}
	(void) close(fd);
	put("BIGFILE WROTE\n");

	/*
	 *	And read it back through a fresh descriptor, so the read path
	 *	walks i_ib[1] itself rather than finding the block the write
	 *	just left in the buffer cache under the same name.
	 */
	fd = open("/big", O_RDWR);
	if (fd < 0) {
		put("BIGFILE BUG-NO-OPEN\n");
		exit(1);
	}
	if (lseek(fd, OFF, 0) != OFF) {
		put("BIGFILE BUG-SEEK2\n");
		exit(1);
	}
	b = 0;
	r = read(fd, &b, 1);
	put("BIGFILE READ ");
	putn(r);
	put(" BYTE ");
	putn((int)(unsigned char)b);
	put("\n");
	(void) close(fd);
	if (r != 1 || b != 'Q') {
		put("BIGFILE BUG-IB1\n");
		exit(1);
	}

	/*
	 *	One block EARLIER is the last block i_ib[0] can name -- a hole
	 *	here, since nothing wrote it.  Reading it must give zeroes and
	 *	not the byte we just wrote, which is the cheapest way to show
	 *	the two indirect blocks are separate.
	 */
	fd = open("/big", O_RDWR);
	if (fd < 0 || lseek(fd, OFF - BSIZE, 0) < 0) {
		put("BIGFILE BUG-OPEN3\n");
		exit(1);
	}
	b = 1;
	r = read(fd, &b, 1);
	(void) close(fd);
	put("BIGFILE PRIOR ");
	putn(r);
	put(" BYTE ");
	putn((int)(unsigned char)b);
	put("\n");
	if (r != 1 || b != 0) {
		put("BIGFILE BUG-PRIOR-NOT-HOLE\n");
		exit(1);
	}

	(void) unlink("/big");
	put("BIGFILE DONE\n");
	exit(0);
}
