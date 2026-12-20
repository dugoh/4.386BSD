/*
 * dkbadtest -- the DEC STD 144 bad-sector table is obeyed by the wd driver.
 *
 *	bad144(8) already runs on the i386: it reads the label, finds the
 *	last track and writes the table.  What this proves is the OTHER
 *	half -- that the kernel uses the table: a block declared bad is
 *	read and written at its replacement sector instead, the original
 *	block is left alone, DIOCSBAD puts a new table in force at once,
 *	and a table written to the disk is found again when the device is
 *	reopened.
 *
 *	The work is done on a scratch region of the medium, in the tail
 *	the geometry leaves after partition b (the medium's a ends at
 *	278488 and b at 311000; the last track starts at
 *	size - nsectors).  Nothing in the file system or the swap area is
 *	touched, and each gate stage builds its own image.
 *
 *	The label tells the test the geometry; nothing is hardcoded except
 *	the size of a sector.
 */
#include <sys/types.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/disklabel.h>
#include <sys/dkbad.h>

extern	int open(), close(), read(), write(), ioctl(), exit();
extern	long lseek();

static	char	buf[512], got[512];
static	char	abuf[512], bbuf[512];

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
	char	d[12];
	register int i, j;

	if (n < 0) {
		write(1, "-", 1);
		n = -n;
	}
	i = 0;
	do {
		b[i++] = '0' + n % 10;
		n /= 10;
	} while (n > 0);
	for (j = 0; j < i; j++)
		d[j] = b[i - 1 - j];
	write(1, d, i);
}

fail(why)
	char *why;
{
	put("DKBTEST FAIL ");
	put(why);
	put("\nDKBTEST DONE\n");
	exit(1);
}

same(a, b)
	char *a, *b;
{
	register int i;

	for (i = 0; i < 512; i++)
		if (a[i] != b[i])
			return (0);
	return (1);
}

rdblk(fd, blk, b)
	int fd;
	long blk;
	char *b;
{

	if (lseek(fd, blk * 512L, 0) < 0)
		return (0);
	return (read(fd, b, 512) == 512);
}

wrblk(fd, blk, b)
	int fd;
	long blk;
	char *b;
{

	if (lseek(fd, blk * 512L, 0) < 0)
		return (0);
	return (write(fd, b, 512) == 512);
}

main()
{
	struct disklabel lp;
	struct dkbad db, empty;
	register struct bt_bad *bt;
	register int i;
	int fd, c, t, s;
	long size, repl, badblk;

	put("DKBTEST START\n");
	fd = open("/dev/rwd0c", O_RDWR);
	if (fd < 0)
		fail("open /dev/rwd0c");
	if (ioctl(fd, DIOCGDINFO, &lp) < 0)
		fail("DIOCGDINFO");
	size = (long)lp.d_ncylinders * lp.d_secpercyl;
	if (lp.d_nsectors <= 0 || lp.d_secpercyl <= 0 || size <= 0)
		fail("label geometry");
	repl = size - lp.d_nsectors - 1;
	badblk = repl - 200;
	put("DKBTEST GEOM ");
	putn((int)lp.d_ncylinders);
	put(" ");
	putn((int)lp.d_ntracks);
	put(" ");
	putn((int)lp.d_nsectors);
	put(" ");
	putn((int)repl);
	put(" ");
	putn((int)badblk);
	put("\n");

	/*
	 *	Two known sectors: the replacement slot is the one the table
	 *	will name, and the "bad" block is two hundred sectors before
	 *	it.  Before any table exists both are addressed directly.
	 */
	for (i = 0; i < 512; i++) {
		abuf[i] = 'A';
		bbuf[i] = 'B';
		buf[i] = 'O';
	}
	if (!wrblk(fd, repl, abuf))
		fail("write replacement directly");
	if (!wrblk(fd, badblk, buf))
		fail("write bad block directly");

	/*
	 *	Build the table: one bad sector, the terminator after it.
	 */
	for (i = 0; i < (int)sizeof (db); i++)
		((char *)&db)[i] = 0;
	db.bt_csn = 1;
	db.bt_mbz = 0;
	db.bt_flag = 0;
	bt = db.bt_bad;
	for (i = 0; i < 126; i++) {
		bt[i].bt_cyl = 0xffff;
		bt[i].bt_trksec = 0xffff;
	}
	c = badblk / lp.d_secpercyl;
	s = badblk % lp.d_secpercyl;
	t = s / lp.d_nsectors;
	s = s % lp.d_nsectors;
	bt[0].bt_cyl = c;
	bt[0].bt_trksec = (t << 8) | s;

	/*
	 *	Put the table in force with the ioctl bad144(8) uses.
	 */
	if (ioctl(fd, DIOCSBAD, &db) < 0)
		fail("DIOCSBAD set");
	if (!wrblk(fd, badblk, bbuf))
		fail("write through bad block");
	if (!rdblk(fd, repl, got))
		fail("read replacement");
	if (!same(got, bbuf))
		fail("the write did not land on the replacement sector");
	if (!rdblk(fd, badblk, got))
		fail("read bad block");
	if (!same(got, bbuf))
		fail("a read of the bad block did not return the replacement");
	put("DKBTEST MAP ok\n");

	/*
	 *	With the table cleared the bad block is its own address
	 *	again, and still holds what was put there directly.
	 */
	for (i = 0; i < (int)sizeof (empty); i++)
		((char *)&empty)[i] = 0;
	for (i = 0; i < 126; i++) {
		empty.bt_bad[i].bt_cyl = 0xffff;
		empty.bt_bad[i].bt_trksec = 0xffff;
	}
	if (ioctl(fd, DIOCSBAD, &empty) < 0)
		fail("DIOCSBAD clear");
	if (!rdblk(fd, badblk, got))
		fail("read bad block after clear");
	for (i = 0; i < 512; i++)
		buf[i] = 'O';
	if (!same(got, buf))
		fail("the original block was overwritten through the table");
	put("DKBTEST CLEAR ok\n");

	/*
	 *	Now the on-disk copy: write the table into the first sector of
	 *	the last track, close, reopen.  wdopen() reads the table from
	 *	the drive, so the mapping must be back without any ioctl.
	 */
	if (!wrblk(fd, size - lp.d_nsectors, (char *)&db))
		fail("write table to the last track");
	close(fd);
	fd = open("/dev/rwd0c", O_RDWR);
	if (fd < 0)
		fail("reopen");
	if (!rdblk(fd, badblk, got))
		fail("read bad block after reopen");
	if (!same(got, bbuf))
		fail("the table on the disk was not read at open");
	put("DKBTEST DISK ok\n");
	close(fd);
	put("DKBTEST RESULT ok\n");
	put("DKBTEST DONE\n");
	exit(0);
}
