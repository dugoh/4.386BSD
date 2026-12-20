/*
 * quotatest -- disc quotas: the syscalls, and the limit biting.
 *
 *	quota(2)'s argument order is 4.3BSD's, and it is (cmd, uid, dev,
 *	buf) -- the COMMAND first, not the user.  Reading it the other way
 *	round makes Q_GETDLIM into a uid and the call returns a quota for
 *	user 2.
 *
 *	4.3BSD's QUOTA option is a chain: setquota(2) tells a MOUNTED file
 *	system where its quota file is, quota(2) reads and writes one user's
 *	limits, and the UFS allocation path calls chkdq() before every block.
 *	All three links are tested here, because a quota that is recorded and
 *	never enforced is worse than none -- it tells a program it has a
 *	budget and then lets it write.
 *
 *	The sequence is deliberately ordered so the test does not defeat
 *	itself: the quota file is created BEFORE any limit exists, and the
 *	limit set is large enough for the bookkeeping and small enough that
 *	300KB plainly exceeds it.
 */
extern	int open();
extern	int close();
extern	int write();
extern	int creat();
extern	int unlink();
extern	int exit();
extern	int setquota();
extern	int quota();
extern	int fork();
extern	int setreuid();
extern	int errno;
extern	int wait();
extern	int wait3();

#define	WNOHANG		1
#define	O_WRONLY	1
#define	O_CREAT		01000
#define	O_TRUNC		02000

/*
 *	struct dqblk, exactly as h/quota.h declares it: three longs, three
 *	shorts and two chars, in that order.  Written out here rather than
 *	included because the medium has no quota.h -- and written out
 *	FAITHFULLY, because a struct that is four bytes too long would make
 *	every quota() call address the wrong user's entry.
 */
struct dqblk {
	unsigned long	dqb_bhardlimit;
	unsigned long	dqb_bsoftlimit;
	unsigned long	dqb_curblocks;
	unsigned short	dqb_ihardlimit;
	unsigned short	dqb_isoftlimit;
	unsigned short	dqb_curinodes;
	unsigned char	dqb_bwarn;
	unsigned char	dqb_iwarn;
};

/*
 *	THE DEVICE ARGUMENT IS A NUMBER, NOT A NAME.
 *
 *	quota(2)'s third argument is a dev_t and the kernel compares it
 *	against the mount table.  setquota(2) takes a device NAME, because it
 *	has to look the mount up; quota(2) is handed one.  Reading the name
 *	into quota() gives the kernel a pointer where it wanted a device
 *	number, and the call fails on a mount that is right there -- which is
 *	what happened the first time this test ran.
 *
 *	The root file system here is /dev/wd0a, which the medium's label
 *	makes major 0, minor 0 -- so the number is 0.  A machine with more
 *	than one disk would get it from stat().
 */
/*
 *	struct stat, and the dev_t in it -- which is how the device number is
 *	FOUND rather than guessed.  quota(2) wants a dev_t; the right one is
 *	the number of the file system holding the quota file, and stat("/")
 *	answers it.  Guessing 0 gives ENODEV, because the root mount's device
 *	number is whatever the boot device resolved to, not zero.
 */
struct stat {
	int		st_dev;
	int		st_ino;
	unsigned short	st_mode;
	short		st_nlink;
	int		st_uid;
	int		st_gid;
	int		st_rdev;
	long		st_size;
	long		st_atime;
	long		st_spare1;
	long		st_mtime;
	long		st_spare2;
	long		st_ctime;
	long		st_spare3;
	long		st_blksize;
	long		st_blocks;
	long		st_spare4[2];
};
extern	int	stat();

/* h/quota.h's request codes, which are NOT the 4.4BSD ones. */
#define	Q_SETDLIM	1	/* set disc limits & usage */
#define	Q_GETDLIM	2	/* get disc limits & usage */
#define	Q_SETDUSE	3	/* set disc usage only */
#define	Q_SYNC		4	/* update disc copy of quota usages */

#define	EDQUOT		69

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

puthex(v)
	int v;
{
	char b[9];
	register int i;

	for (i = 0; i < 8; i++)
		b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 0xf];
	b[8] = '\n';
	(void) write(1, b, 9);
}

int
main()
{
	int fd, i, r;
	struct dqblk dq;
	struct stat st;
	char buf[512];
	int rootdev = 0;

	put("QUOTATEST START\n");

	if (stat("/", &st) < 0) {
		put("QUOTATEST BUG-NO-STAT\n");
		exit(1);
	}
	rootdev = st.st_dev;
	put("QUOTATEST DEV ");
	putn(rootdev);
	put("\n");

	for (;;) {
		int d = 0;

		if (wait3(&d, WNOHANG, 0) <= 0)
			break;
	}

	/*
	 *	The quota file, before any limit exists.
	 */
	fd = creat("/quotas", 0644);
	if (fd < 0) {
		put("QUOTATEST BUG-NO-QUOTAFILE\n");
		exit(1);
	}
	for (i = 0; i < 512; i++)
		buf[i] = 0;
	for (i = 0; i < 8; i++)
		(void) write(fd, buf, sizeof (buf));
	(void) close(fd);
	put("QUOTATEST QUOTAFILE\n");

	/*
	 *	Point the root file system at it.  This is the syscall that
	 *	does what `quotaon' does on a machine that has a quotaon.
	 */
	if (setquota("/dev/wd0a", "/quotas") < 0) {
		put("QUOTATEST BUG-SETQUOTA\n");
		exit(1);
	}
	put("QUOTATEST ON\n");

	/*
	 *	THE LIMIT IS TESTED ON ANOTHER USER, and that is not a
	 *	workaround -- it is how 4.3BSD's quotas work.  The root process
	 *	gets the Q_NDQ entry at boot ("this account has no disc
	 *	quota"), and dqp() refuses to hand back a dquot for it, so a
	 *	limit set on root would be a limit the kernel ignores.  A quota
	 *	recorded and never enforced is worse than none.
	 *
	 *	SET BEFORE GET, and the order matters: discquota() treats a
	 *	zeroed entry as "no quota" and returns NODQUOT, so a GET on a
	 *	user who has never had a limit correctly fails with ESRCH.  The
	 *	SET creates the entry -- setdlim() allocates a dquot when dqp()
	 *	has none -- and the GET then reads it back.
	 */
	dq.dqb_bhardlimit = 200;
	dq.dqb_bsoftlimit = 200;
	dq.dqb_curblocks = 0;
	dq.dqb_ihardlimit = dq.dqb_isoftlimit = dq.dqb_curinodes = 0;
	dq.dqb_bwarn = dq.dqb_iwarn = 0;
	r = quota(Q_SETDLIM, 1, rootdev, (char *)&dq);
	put("QUOTATEST SET ");
	putn(r);
	put(" ERRNO ");
	putn(errno);
	put("\n");
	if (r < 0) {
		put("QUOTATEST BUG-SETQUOTALIMIT\n");
		exit(1);
	}
	dq.dqb_bhardlimit = dq.dqb_bsoftlimit = 0;
	r = quota(Q_GETDLIM, 1, rootdev, (char *)&dq);
	put("QUOTATEST GET ");
	putn(r);
	put(" hard ");
	putn((int)dq.dqb_bhardlimit);
	put("\n");
	if (r < 0) {
		put("QUOTATEST BUG-GETQUOTA\n");
		exit(1);
	}
	if (dq.dqb_bhardlimit != 200) {
		put("QUOTATEST BUG-LIMIT-NOT-STORED\n");
		exit(1);
	}

	/*
	 *	The child writes 300KB as uid 1 and reports whether the limit
	 *	stopped it: exit 0 means EDQUOT arrived, 1 means the write went
	 *	through and the quota is a fiction.
	 */
	r = fork();
	if (r < 0) {
		put("QUOTATEST BUG-FORK\n");
		exit(1);
	}
	if (r == 0) {
		if (setreuid(1, 1) < 0)
			exit(2);
		fd = open("/tmp/qdata", O_WRONLY|O_CREAT|O_TRUNC, 0644);
		if (fd < 0)
			exit(3);
		for (i = 0; i < 512; i++)
			buf[i] = 'x';
		for (i = 0; i < 600; i++)
			if (write(fd, buf, sizeof (buf)) < 0)
				exit(0);	/* EDQUOT: enforced */
		(void) close(fd);
		exit(1);		/* wrote it all: not enforced */
	}
	r = 0;
	if (wait(&r) < 0) {
		put("QUOTATEST BUG-WAIT\n");
		exit(1);
	}
	put("QUOTATEST CHILD ");
	putn(r);
	put("\n");
	if (r != 0) {
		put("QUOTATEST BUG-LIMIT-NOT-ENFORCED\n");
		exit(1);
	}
	put("QUOTATEST ENFORCED\n");

	(void) unlink("/tmp/qdata");
	put("QUOTATEST DONE\n");
	exit(0);
}
