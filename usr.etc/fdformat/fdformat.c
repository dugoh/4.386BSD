/*
 * fdformat.c -- format a 3.5in 1.44MB floppy disk on the i386.
 *
 *	The i386 counterpart of the VAX's rxformat(8): the 8272 floppy
 *	controller formats a track at a time, and the fd driver exposes
 *	that as the FDFORMAT ioctl.  The geometry is the one the driver
 *	supports (80 cylinders, 2 heads, 18 sectors of 512 bytes); each
 *	track is formatted with a 0x54 gap and filled with 0xf6, which is
 *	what an MFM 1.44MB track expects.
 *
 *	The device is the raw form, /dev/rfd0a at character major 12: as
 *	rxformat(8) opens the raw RX device, so this opens the raw floppy.
 *	The block device /dev/fd0a accepts the same ioctl (it reaches
 *	fdioctl through bdevsw), but the raw node is the one that also
 *	reads and writes the medium directly, which is what -v needs.
 *	Formatting destroys the contents of the disk; as rxformat does,
 *	it asks for confirmation when standard input is a terminal.
 */

#ifndef lint
static char sccsid[] = "@(#)fdformat.c	1.0";
#endif

#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/disklabel.h>

extern char *malloc();
extern int isatty();
extern int strcmp();
extern long lseek();

#define	FD_CYL		80
#define	FD_HEAD		2
#define	FD_NSECT	18
#define	FD_SECSIZE	512
#define	FD_GAP		0x54
#define	FD_FILL		0xf6

char	*buf;

main(argc, argv)
	int argc;
	char *argv[];
{
	register int fd, i, c, cyl, head, verbose = 0;
	char *dev;
	struct fdformat f;

	if (argc == 3 && strcmp(argv[1], "-v") == 0) {
		verbose++;
		dev = argv[2];
	} else if (argc == 2) {
		dev = argv[1];
	} else
		usage();

	if ((fd = open(dev, O_RDWR)) < 0) {
		perror(dev);
		exit(1);
	}
	if (isatty(fileno(stdin))) {
		printf("Format %s (y/n)? ", dev);
		i = c = getchar();
		while (c != '\n' && c != EOF)
			c = getchar();
		if (i != 'y')
			exit(0);
	} else
		printf("Formatting %s\n", dev);

	/*
	 *	One ioctl per track.  The controller needs a seek to the
	 *	cylinder first (the driver does it), and the 4-byte ID
	 *	descriptors for every sector go to the controller through
	 *	DMA.
	 */
	for (cyl = 0; cyl < FD_CYL; cyl++) {
		for (head = 0; head < FD_HEAD; head++) {
			f.fdf_cyl = cyl;
			f.fdf_head = head;
			f.fdf_nsect = FD_NSECT;
			f.fdf_secsize = FD_SECSIZE;
			f.fdf_gap = FD_GAP;
			f.fdf_fill = FD_FILL;
			if (ioctl(fd, FDFORMAT, &f) < 0) {
				perror(dev);
				printf("fdformat: failed on cylinder %d head %d\n",
				    cyl, head);
				exit(1);
			}
		}
	}
	if (verbose) {
		if ((buf = (char *)malloc(FD_NSECT * FD_SECSIZE)) == 0) {
			fprintf(stderr, "fdformat: cannot allocate verify buffer\n");
			exit(1);
		}
		for (cyl = 0; cyl < FD_CYL; cyl++) {
			for (head = 0; head < FD_HEAD; head++) {
				long off = ((long)cyl * FD_HEAD + head) *
				    FD_NSECT * FD_SECSIZE;
				if (lseek(fd, off, L_SET) < 0 ||
				    read(fd, buf, FD_NSECT * FD_SECSIZE) !=
				    FD_NSECT * FD_SECSIZE) {
					printf("fdformat: %s: read failed at cylinder %d head %d\n",
					    dev, cyl, head);
					exit(1);
				}
				for (i = 0; i < FD_NSECT * FD_SECSIZE; i++)
					if (buf[i] != (char)FD_FILL) {
						printf("fdformat: %s: verify failed at cylinder %d head %d\n",
						    dev, cyl, head);
						exit(1);
					}
			}
		}
	}
	close(fd);
	exit(0);
}

usage()
{
	fprintf(stderr, "usage: fdformat [-v] special\n");
	exit(1);
}
