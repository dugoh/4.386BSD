/*
 * savecore.c -- the machine overlay for savecore.
 *
 * The VAX builds the release's own file, byte for byte (the #else arm);
 * the i386 builds the port's version (#ifdef i386).  check_machine_overlay
 * preprocesses this file for the VAX and requires the result to equal the
 * release's file; with -Di386 it must differ.
 */
#ifdef i386
/*
 * Copyright (c) 1980,1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
char copyright[] =
"@(#) Copyright (c) 1980,1986 Regents of the University of California.\n\
 All rights reserved.\n";
#endif not lint

#ifndef lint
static char sccsid[] = "@(#)savecore.c	5.13 (Berkeley) 10/22/87";
#endif not lint

/*
 * savecore
 */

#include <stdio.h>
#include <errno.h>	/* EINTR, for the retry below */
#include <signal.h>	/* SIGTTOU and friends */
#include <nlist.h>
#include <sys/param.h>
#include <sys/dir.h>
#include <sys/stat.h>
#include <sys/fs.h>
#include <sys/time.h>
#include <sys/file.h>
#include <sys/syslog.h>

#define	DAY	(60L*60L*24L)
#define	LEEWAY	(3*DAY)

#define eq(a,b) (!strcmp(a,b))
#ifdef vax
#define ok(number) ((number)&0x7fffffff)
#else
#ifdef tahoe
#define ok(number) ((number)&~0xc0000000)
#else
#define ok(number) (number)
#endif
#endif

struct nlist current_nl[] = {	/* namelist for currently running system */
#define X_DUMPDEV	0
	{ "_dumpdev" },
#define X_DUMPLO	1
	{ "_dumplo" },
#define X_TIME		2
	{ "_time" },
#define	X_DUMPSIZE	3
	{ "_dumpsize" },
#define X_VERSION	4
	{ "_version" },
#define X_PANICSTR	5
	{ "_panicstr" },
#define	X_DUMPMAG	6
	{ "_dumpmag" },
#define	X_PANICBLK	7
	{ "_panicblock" },	/* this port's versioned panic record */
	{ "" },
};

struct nlist dump_nl[] = {	/* name list for dumped system */
	{ "_dumpdev" },		/* entries MUST be the same as */
	{ "_dumplo" },		/*	those in current_nl[]  */
	{ "_time" },
	{ "_dumpsize" },
	{ "_version" },
	{ "_panicstr" },
	{ "_dumpmag" },
	{ "_panicblock" },
	{ "" },
};

char	*system;
char	*dirname;			/* directory to save dumps in */
char	*ddname;			/* name of dump device */
char	*find_dev();
dev_t	dumpdev;			/* dump device */
time_t	dumptime;			/* time the dump was taken */
int	dumplo;				/* where dump starts on dumpdev */
int	dumpsize;			/* amount of memory dumped */
int	dumpmag;			/* magic number in dump */
time_t	now;				/* current date */
char	*path();
char	*malloc();
int	report_panic();
int	clear_dump();
long	find_dumplo();
read_dumpsize();
char	*ctime();
char	vers[80];
char	core_vers[80];
char	panic_mesg[80];
/*
 *	log() passes exactly two values to fprintf, because that is how
 *	4.3BSD's log() is written.  Anything that needs a third formats into
 *	this buffer first -- a message with more format specifiers than values
 *	prints the STACK for the extras, which reads as a diagnosis and is not
 *	one.  Measured: "returned %d e%d" with three arguments printed a
 *	plausible errno that was never the errno.
 */
static char lgbuf[256];
int	panicstr;
off_t	lseek();
off_t	Lseek();
int	Verbose;
int	force;
int	clear;
extern	int errno;

main(argc, argv)
	char **argv;
	int argc;
{
	char *cp;

	argc--, argv++;
	while (argc > 0 && argv[0][0] == '-') {
		for (cp = &argv[0][1]; *cp; cp++) switch (*cp) {

		case 'f':
			force++;
			break;

		case 'v':
			Verbose++;
			break;

		case 'c':
			clear++;
			break;

		default:
		usage:
			fprintf(stderr,
			    "usage: savecore [-f] [-v] dirname [ system ]\n");
			exit(1);
		}
		argc--, argv++;
	}
	if (argc != 1 && argc != 2)
		goto usage;
	dirname = argv[0];
	if (argc == 2)
		system = argv[1];
	/*
	 *	IGNORE THE TERMINAL-STOP SIGNALS.
	 *
	 *	rc runs this with its output on /dev/console, and this process is
	 *	not in the console's foreground process group -- so writing there
	 *	is exactly what raises SIGTTOU.  Delivered while the disk driver
	 *	is sleeping on a transfer, it ends the read with EINTR: measured
	 *	as `read of sector 69461 returned -1 e4', repeatedly, on the
	 *	clear-the-magic step.  The read retries below handle the
	 *	interruption, but a program that has no terminal behaviour worth
	 *	stopping for should not be answering these signals at all.
	 */
	(void) signal(SIGTTOU, SIG_IGN);
	(void) signal(SIGTTIN, SIG_IGN);
	(void) signal(SIGTSTP, SIG_IGN);
	openlog("savecore", LOG_ODELAY, LOG_AUTH);
	if (access(dirname, W_OK) < 0) {
		Perror(LOG_ERR, "%s: %m", dirname);
		exit(1);
	}
	read_kmem();
	if (!dump_exists()) {
		if (Verbose)
			fprintf(stderr, "savecore: No dump exists.\n");
		exit(0);
	}
	if (clear) {
		clear_dump();
		exit(0);
	}
	(void) time(&now);
	if (check_kmem() != 0) {
		log(LOG_ERR, "savecore: the dump was NOT cleared\n");
		exit(1);
	}
	if (panicstr)
		syslog(LOG_CRIT, "reboot after panic: %s\n", panic_mesg);
	else
		syslog(LOG_CRIT, "reboot\n");
	report_panic();
	read_dumpsize();
	if ((!get_crashtime() || !check_space()) && !force)
		exit(1);
	/*
	 *	The magic is cleared ONLY when the core is safely on disk.
	 *	Clearing it is what lets `swapon -a' take the pages back, and
	 *	it cannot be undone -- so a failed or short copy leaves it
	 *	alone and exits nonzero, and the next boot gets another chance
	 *	at the same evidence.
	 */
	if (save_core() != 0) {
		log(LOG_ERR, "savecore: the dump was NOT cleared\n");
		exit(1);
	}
	/*
	 *	THE CORE IS ON DISK, so this machine may use its swap whatever
	 *	happens next.  A failure to clear the magic means the dump will
	 *	be saved again on the next boot, which is untidy and harmless;
	 *	it is not a reason to run without swap.
	 */
	if (clear_dump() != 0)
		log(LOG_WARNING,
		    "savecore: the dump was saved but not cleared\n");
	exit(0);
}

dump_exists()
{
	register int dumpfd;
	int word;

	dumpfd = Open(ddname, O_RDONLY);
	Lseek(dumpfd, (off_t)(dumplo + ok(dump_nl[X_DUMPMAG].n_value)), L_SET);
	Read(dumpfd, (char *)&word, sizeof (word));
	close(dumpfd);
	if (Verbose && word != dumpmag) {
		printf("dumplo = %d (%d bytes)\n", dumplo/DEV_BSIZE, dumplo);
		printf("magic number mismatch: %x != %x\n", word, dumpmag);
	}
	return (word == dumpmag);
}

clear_dump()
{
	register int dumpfd;
	static char sect_buf[512];
	off_t at, sect;
	int off, n;

	/*
	 *	SAY SO WHEN THIS FAILS, and where.  A failure here happens
	 *	AFTER the core is safely on disk, so it must not be mistaken for
	 *	a failure to save -- but it does leave the dump magic in place,
	 *	which is what stops `swapon -a' from taking the pages back.  An
	 *	"I/O error" with no context reads as "the save failed", which is
	 *	the opposite of what happened.
	 */
	/*
	 *	A WHOLE SECTOR, read, changed and written back.
	 *
	 *	The zero word sits at an arbitrary byte inside the page, so a
	 *	four-byte write is not a whole block -- and the disk driver
	 *	refuses a transfer that is not a multiple of the sector size:
	 *	measured, on the 96MB swap disk, as `cannot clear the dump at
	 *	35564480: errno 5' with the four-byte version.  Reading the
	 *	sector and writing it back is the same edit expressed in units
	 *	the device can do.
	 */
	at = (off_t)(dumplo + ok(dump_nl[X_DUMPMAG].n_value));
	sect = (off_t)(at - (at % DEV_BSIZE));
	off = (int)(at - sect);
	dumpfd = open(ddname, O_RDWR);
	if (dumpfd < 0) {
		log(LOG_ERR, "savecore: cannot open the dump device: errno %d\n",
		    errno);
		return (1);
	}
	errno = 0;
	if (lseek(dumpfd, sect, L_SET) < 0) {
		log(LOG_ERR, "savecore: cannot seek to sector %d: errno %d\n",
		    (int)(sect / DEV_BSIZE), errno);
		close(dumpfd);
		return (1);
	}
	/*
	 *	RETRY ON EINTR.  The disk driver does its transfer in the
	 *	caller's context and sleeps waiting for the controller, so a
	 *	signal delivered during that sleep ends the read with EINTR --
	 *	measured here as `read of sector 69461 returned -1 e4'.  That
	 *	is an interruption, not a failure, and the answer is to ask
	 *	again rather than to give up on the dump.
	 */
	do {
		n = read(dumpfd, (char *)sect_buf, DEV_BSIZE);
	} while (n < 0 && errno == EINTR);
	if (n != DEV_BSIZE) {
		/*
		 *	Report the COUNT as well as errno.  errno is only
		 *	meaningful when the call failed, and a short return
		 *	leaves it holding whatever the last failing call set --
		 *	which reads as a diagnosis and is not one.
		 */
		(void)sprintf(lgbuf,
		    "savecore: read of sector %d returned %d errno %d\n",
		    (int)(sect / DEV_BSIZE), n, errno);
		log(LOG_ERR, "%s", lgbuf);
		close(dumpfd);
		return (1);
	}
	*(int *)(sect_buf + off) = 0;
	if (lseek(dumpfd, sect, L_SET) < 0) {
		log(LOG_ERR, "savecore: cannot seek to sector %d: errno %d\n",
		    (int)(sect / DEV_BSIZE), errno);
		close(dumpfd);
		return (1);
	}
	do {
		n = write(dumpfd, (char *)sect_buf, DEV_BSIZE);
	} while (n < 0 && errno == EINTR);
	if (n != DEV_BSIZE) {
		log(LOG_ERR, "savecore: cannot clear the dump at %d: errno %d\n",
		    (int)at, errno);
		close(dumpfd);
		return (1);
	}
	close(dumpfd);
	return (0);
}

char *
find_dev(dev, type)
	register dev_t dev;
	register int type;
{
	register DIR *dfd = opendir("/dev");
	struct direct *dir;
	struct stat statb;
	static char devname[MAXPATHLEN + 1];
	char *dp;

	strcpy(devname, "/dev/");
	while ((dir = readdir(dfd))) {
		strcpy(devname + 5, dir->d_name);
		if (stat(devname, &statb)) {
			perror(devname);
			continue;
		}
		if ((statb.st_mode&S_IFMT) != type)
			continue;
		if (dev == statb.st_rdev) {
			closedir(dfd);
			dp = malloc(strlen(devname)+1);
			strcpy(dp, devname);
			return (dp);
		}
	}
	closedir(dfd);
	log(LOG_ERR, "Can't find device %d/%d\n", major(dev), minor(dev));
	exit(1);
	/*NOTREACHED*/
}

int	cursyms[] =
    { X_DUMPDEV, X_DUMPLO, X_VERSION, X_DUMPMAG, -1 };
int	dumpsyms[] =
    { X_TIME, X_DUMPSIZE, X_VERSION, X_PANICSTR, X_DUMPMAG, -1 };
read_kmem()
{
	register char *cp;
	FILE *fp;
	char *dump_sys;
	int kmem, i;
	
	dump_sys = system ? system : "/vmunix";
	nlist("/vmunix", current_nl);
	nlist(dump_sys, dump_nl);
	/*
	 * Some names we need for the currently running system,
	 * others for the system that was running when the dump was made.
	 * The values obtained from the current system are used
	 * to look for things in /dev/kmem that cannot be found
	 * in the dump_sys namelist, but are presumed to be the same
	 * (since the disk partitions are probably the same!)
	 */
	for (i = 0; cursyms[i] != -1; i++)
		if (current_nl[cursyms[i]].n_value == 0) {
			log(LOG_ERR, "/vmunix: %s not in namelist\n",
			    current_nl[cursyms[i]].n_name);
			exit(1);
		}
	for (i = 0; dumpsyms[i] != -1; i++)
		if (dump_nl[dumpsyms[i]].n_value == 0) {
			log(LOG_ERR, "%s: %s not in namelist\n", dump_sys,
			    dump_nl[dumpsyms[i]].n_name);
			exit(1);
		}
	kmem = Open("/dev/kmem", O_RDONLY);
	Lseek(kmem, (long)current_nl[X_DUMPDEV].n_value, L_SET);
	Read(kmem, (char *)&dumpdev, sizeof (dumpdev));
	Lseek(kmem, (long)current_nl[X_DUMPLO].n_value, L_SET);
	Read(kmem, (char *)&dumplo, sizeof (dumplo));
	Lseek(kmem, (long)current_nl[X_DUMPMAG].n_value, L_SET);
	Read(kmem, (char *)&dumpmag, sizeof (dumpmag));
	dumplo *= DEV_BSIZE;
	ddname = find_dev(dumpdev, S_IFBLK);
	/*
	 *	The offset from /dev/kmem is the running kernel's, and the
	 *	running kernel has never dumped anything, so it is 0 whatever
	 *	the last boot did.  Ask the device instead -- see find_dumplo().
	 */
	{
		register long dl;

		dl = find_dumplo();
		if (dl >= 0)
			dumplo = dl;
	}
	fp = fdopen(kmem, "r");
	if (fp == NULL) {
		log(LOG_ERR, "Couldn't fdopen kmem\n");
		exit(1);
	}
	if (system)
		return;
	fseek(fp, (long)current_nl[X_VERSION].n_value, L_SET);
	fgets(vers, sizeof (vers), fp);
	fclose(fp);
}

/*
 *	label_nblks -- the size of the area according to the label at sector 0.
 *
 *	0 when sector 0 does not hold a label, which is the answer for a
 *	partition that does not start at the beginning of its disk.
 */
/*
 *	The label's magic, and where its fields sit inside the 276-byte record
 *	at byte 64 of sector 0.  Spelled as offsets rather than through struct
 *	disklabel because the user-visible struct has a union with POINTERS in
 *	it, so sizeof and the field offsets differ between a kernel build and
 *	a userland one -- and a label read with the wrong layout is a number
 *	that looks right.
 */
#define	DL_MAGIC	0x82564557
#define	DL_OFF		64
#define	DL_NPART	138
#define	DL_PART		148

long
label_nblks()
{
	unsigned char rec[512];
	int fd, npart;
	unsigned long off, size;
	long total;

	fd = Open(ddname, O_RDONLY);
	if (lseek(fd, (off_t)0, L_SET) < 0 ||
	    read(fd, (char *)rec, sizeof (rec)) != sizeof (rec)) {
		close(fd);
		return (0);
	}
	close(fd);
	/* The label sits at byte 64 of the sector; see pack_label(). */
	if (*(unsigned long *)(rec + DL_OFF) != DL_MAGIC)
		return (0);
	npart = *(unsigned short *)(rec + DL_OFF + DL_NPART);
	if (npart < 2 || npart > 8)
		return (0);
	/*
	 *	Partition b, which is what a dump area is.  Its size in the
	 *	label is a count of 512-byte sectors; the total is what bounds
	 *	the scan.
	 */
	off = DL_OFF + DL_PART + 16;	/* entry 1: size, offset, ... */
	size = *(unsigned long *)(rec + off);
	total = (long)size;
	return (total);
}

/*
 *	find_dumplo -- where the dump actually starts, in bytes.
 *
 *	dumpsys() writes the dump at `psize - pages*(NBPG/512)', so that it ENDS
 *	at the end of the partition.  That is zero only while the partition is no
 *	bigger than RAM -- true of the 16MB root-disk partition this was first
 *	tested on, and false of any machine whose swap area is large enough to
 *	hold all of memory, which is what a complete dump needs.
 *
 *	The value in /dev/kmem is the RUNNING kernel's, and the running kernel
 *	has never called dumpsys(): it still holds the zero it was born with.  So
 *	trusting it finds the dump only on the small machine this was first
 *	tested on, and on a larger one it would read zeros, decide there was no
 *	dump, and let `swapon -a' hand the evidence to the pager.
 *
 *	The dump is page-aligned inside its own area, so the search steps a page
 *	at a time and stops at the first page whose dumpmag word matches.  One
 *	four-byte read per candidate -- 4064 of them here, a few thousand on a
 *	larger machine -- which at boot is nothing next to being wrong.
 *
 *	A false positive needs a page that happens to hold 0x8fca0101 exactly
 *	where dumpmag sits.  The dumped kernel's own `dumplo' is then checked
 *	against the candidate, and a real dump always agrees with itself because
 *	dumpsys() sets that variable before wddump() writes the page holding it.
 */
long
find_dumplo()
{
	struct stat sb;
	register long d, nblk;
	int fd, word, got;
	off_t magoff;

	/*
	 *	HOW BIG THE DEVICE IS.
	 *
	 *	stat() answers this for a regular file and answers 0 for a
	 *	block device, which is what this runs against on a real
	 *	machine -- so the size has to come from the label when stat()
	 *	has nothing to say.  Sector 0 of the device holds a label when
	 *	the partition starts at the beginning of the disk, which is
	 *	exactly the case for a whole-disk swap area (wd1b); for a
	 *	partition in the middle of a disk it does not, and then there
	 *	is nothing better than upstream's behaviour: no scan, and the
	 *	offset from /dev/kmem is used.
	 */
	if (stat(ddname, &sb) < 0)
		return (-1);
	nblk = sb.st_size / DEV_BSIZE;
	if (nblk <= 0)
		nblk = label_nblks();
	magoff = ok(dump_nl[X_DUMPMAG].n_value);
	fd = Open(ddname, O_RDONLY);
	for (d = 0; d < nblk; d += NBPG / DEV_BSIZE) {
		if (lseek(fd, (off_t)(d * DEV_BSIZE) + magoff, L_SET) < 0)
			break;
		got = read(fd, (char *)&word, sizeof (word));
		if (got != sizeof (word))
			break;
		if (word != dumpmag)
			continue;
		/*
		 *	The dump's own idea of where it is, when it can be read:
		 *	it has to agree, or this is some other page that happens
		 *	to hold the magic.
		 */
		{
			long self;

			self = -1;
			if (lseek(fd, (off_t)(d * DEV_BSIZE) +
			    ok(dump_nl[X_DUMPLO].n_value), L_SET) >= 0 &&
			    read(fd, (char *)&self, sizeof (self)) ==
			    sizeof (self) && self != d)
				continue;
		}
		close(fd);
		return (d * DEV_BSIZE);
	}
	close(fd);
	return (-1);
}

check_kmem()
{
	FILE *fp;
	register char *cp;

	fp = fopen(ddname, "r");
	if (fp == NULL) {
		Perror(LOG_ERR, "%s: %m", ddname);
		exit(1);
	}
	fseek(fp, (off_t)(dumplo+ok(dump_nl[X_VERSION].n_value)), L_SET);
	fgets(core_vers, sizeof (core_vers), fp);
	fclose(fp);
	if (!eq(vers, core_vers) && system == 0) {
		/*
		 *	REFUSE, do not warn.
		 *
		 *	A dump is read by the offsets the namelist gives, so a
		 *	dump from a different system is read at the wrong
		 *	addresses and produces numbers that LOOK like answers.
		 *	Upstream logs a warning and saves the core anyway,
		 *	which is how an operator ends up with a plausible
		 *	post-mortem of the wrong kernel.
		 *
		 *	What this CAN tell apart: a dump from another system
		 *	-- a different release, or another port altogether --
		 *	and two builds of THIS tree: conf/newvers.sh stamps
		 *	version[] with the build number, the date and the
		 *	machine at every link, so a rebuilt kernel names itself.
		 *	Leaving the dump in place on a mismatch costs one
		 *	orbit of the operator's time and keeps the evidence.
		 */
		log(LOG_ERR, "savecore: the dump is from another system:\n");
		log(LOG_ERR, "\t%s\n", vers);
		log(LOG_ERR, "and\t%s\n", core_vers);
		if (!force) {
			log(LOG_ERR,
			    "savecore: not saving it; use -f to keep anyway\n");
			return (1);
		}
	}
	fp = fopen(ddname, "r");
	fseek(fp, (off_t)(dumplo + ok(dump_nl[X_PANICSTR].n_value)), L_SET);
	fread((char *)&panicstr, sizeof (panicstr), 1, fp);
	if (panicstr) {
		register int c, n;

		fseek(fp, dumplo + ok(panicstr), L_SET);
		/*
		 *	BOUNDED, and it stops on EOF.  Upstream's loop is
		 *	`do *cp = getc(fp); while (*cp++);' -- which walks off
		 *	the end of panic_mesg[80] for any panic message longer
		 *	than 79 characters (a legitimate thing to have), and
		 *	never terminates at all on a short read, because EOF
		 *	arrives as -1 and a char holds it as 0xff, which is
		 *	not zero.  That writes 0xff through memory until it
		 *	faults -- as root, at boot, driven by whatever is in
		 *	the dump.
		 */
		cp = panic_mesg;
		n = 0;
		while (n < (int)sizeof (panic_mesg) - 1) {
			c = getc(fp);
			if (c == EOF)
				break;
			*cp++ = (char)c;
			n++;
			if (c == '\0')
				break;
		}
		*cp = '\0';
	}
	fclose(fp);
	return (0);
}

/*
 *	report_panic -- say what the machine died of, in the operator's terms.
 *
 *	4.3BSD's savecore prints "reboot after panic: <message>" and stops
 *	there.  This kernel leaves more than a message: panicblock holds the
 *	trap-frame registers and the frame chain, written by panic() or by
 *	trap() at the moment of the fault.  Printing them here means the person
 *	who reboots the machine sees the pc that faulted without having to be
 *	at the console when it happened -- which is the whole reason the
 *	record exists.
 *
 *	Addresses are printed raw.  savecore runs before the symbol table of
 *	the crashed kernel is guaranteed to be the one on disk, and naming an
 *	address with the WRONG namelist is worse than not naming it: `adb -k'
 *	on /usr/crash/vmcore.N is the tool that resolves them, and it has the
 *	saved vmunix beside it.
 */
#define	PBMAGIC		0x504e4342
#define	PBREG		10
#define	PBFRAME		16

report_panic()
{
	register int fd, i, nf;
	int rec[2 + PBREG + 1 + PBFRAME];
	char msg[128];
	char *p;

	fd = Open(ddname, O_RDONLY);
	Lseek(fd, (off_t)(dumplo + ok(dump_nl[X_PANICBLK].n_value)), L_SET);
	if (Read(fd, (char *)rec, sizeof (rec)) != sizeof (rec)) {
		close(fd);
		return;
	}
	if (rec[0] != PBMAGIC) {
		close(fd);
		return;
	}
	/*
	 *	The message is a pointer into the crashed kernel's memory, so
	 *	it is read through the dump at the same offset.  Bounded, and
	 *	terminated by hand: a corrupt pointer must not send this off the
	 *	end of the device.
	 */
	Lseek(fd, (off_t)(dumplo + ok(rec[1])), L_SET);
	nf = Read(fd, msg, sizeof (msg) - 1);
	close(fd);
	if (nf <= 0)
		return;
	msg[nf] = '\0';
	for (p = msg; *p; p++)
		if (*p == '\n')
			*p = '\0';

	printf("panic record: %s\n", msg);
	{
		static char *rn[] = { "edi", "esi", "ebp", "ebx", "edx",
		    "ecx", "eax", "pc", "ps", "esp" };

		for (i = 0; i < PBREG; i++)
			printf("  %s %08x%s", rn[i], rec[2 + i],
			    (i % 2) ? "\n" : "   ");
	}
	i = 2 + PBREG;
	nf = rec[i];
	printf("  %d frame(s):", nf);
	for (i = 1; i <= nf && i <= PBFRAME; i++)
		printf(" %08x", rec[2 + PBREG + i]);
	printf("\n");
}

get_crashtime()
{
	int dumpfd;
	time_t clobber = (time_t)0;

	dumpfd = Open(ddname, O_RDONLY);
	Lseek(dumpfd, (off_t)(dumplo + ok(dump_nl[X_TIME].n_value)), L_SET);
	Read(dumpfd, (char *)&dumptime, sizeof dumptime);
	close(dumpfd);
	if (dumptime == 0) {
		if (Verbose)
			printf("Dump time is zero.\n");
		return (0);
	}
	printf("System went down at %s", ctime(&dumptime));
	if (dumptime < now - LEEWAY || dumptime > now + LEEWAY) {
		printf("dump time is unreasonable\n");
		return (0);
	}
	return (1);
}

char *
path(file)
	char *file;
{
	register char *cp = malloc(strlen(file) + strlen(dirname) + 2);

	(void) strcpy(cp, dirname);
	(void) strcat(cp, "/");
	(void) strcat(cp, file);
	return (cp);
}

check_space()
{
	struct stat dsb;
	register char *ddev;
	int dfd, spacefree;
	struct fs fs;

	if (stat(dirname, &dsb) < 0) {
		Perror(LOG_ERR, "%s: %m", dirname);
		exit(1);
	}
	ddev = find_dev(dsb.st_dev, S_IFBLK);
	dfd = Open(ddev, O_RDONLY);
	Lseek(dfd, SBOFF, L_SET);
	Read(dfd, (char *)&fs, sizeof (fs));
	close(dfd);
 	spacefree = freespace(&fs, fs.fs_minfree) * fs.fs_fsize / 1024;
	/*
	 *	The dump needs room too.  Upstream compares free space with
	 *	`minfree' alone and reads the dump size afterwards, so a core
	 *	larger than the free space is written until the file system
	 *	fills and then reported as a success.
	 */
 	if (spacefree < read_number("minfree") + (long)dumpsize * NBPG / 1024) {
		log(LOG_WARNING, "Dump omitted, not enough space on device\n");
		return (0);
	}
	if (freespace(&fs, fs.fs_minfree) < 0)
		log(LOG_WARNING,
		    "Dump performed, but free space threshold crossed\n");
	return (1);
}

read_number(fn)
	char *fn;
{
	char lin[80];
	register FILE *fp;

	fp = fopen(path(fn), "r");
	if (fp == NULL)
		return (0);
	if (fgets(lin, 80, fp) == NULL) {
		fclose(fp);
		return (0);
	}
	fclose(fp);
	return (atoi(lin));
}

#define	BUFPAGES	(256*1024/NBPG)		/* 1/4 Mb */

/*
 *	read_dumpsize -- how many pages the dump says it holds.
 *
 *	Kept apart from save_core() because check_space() needs it BEFORE the
 *	core is written: upstream checks free space against `minfree' alone and
 *	reads the size afterwards, so a sixteen-megabyte core can be written to
 *	a file system with only minfree free.  A zero or unreadable count is
 *	left at zero and the caller decides what that means.
 */
read_dumpsize()
{
	int fd, n;

	dumpsize = 0;
	fd = Open(ddname, O_RDONLY);
	Lseek(fd, (off_t)(dumplo + ok(dump_nl[X_DUMPSIZE].n_value)), L_SET);
	n = Read(fd, (char *)&dumpsize, sizeof (dumpsize));
	close(fd);
	if (n != sizeof (dumpsize) || dumpsize < 0)
		dumpsize = 0;
}

/*
 *	save_core -- write vmunix.N and vmcore.N, and SAY whether it worked.
 *
 *	It returns 0 only when the whole core was written.  The caller clears
 *	the dump magic on success, and clearing it is irreversible: the pages
 *	go back to the pager and nothing can recover them.  So "wrote
 *	something, exit 0" is the wrong answer in every case where the copy
 *	stopped early -- it destroys the evidence and reports that it saved
 *	it.
 */
save_core()
{
	register int n;
	register char *cp;
	register int ifd, ofd, bounds;
	register FILE *fp;
	long want, got;

	cp = malloc(BUFPAGES*NBPG);
	if (cp == 0) {
		fprintf(stderr, "savecore: Can't allocate i/o buffer.\n");
		return (1);
	}
	bounds = read_number("bounds");
	ifd = Open(system?system:"/vmunix", O_RDONLY);
	(void)sprintf(cp, "vmunix.%d", bounds);
	ofd = Create(path(cp), 0644);
	while((n = Read(ifd, cp, BUFSIZ)) > 0)
		Write(ofd, cp, n);
	close(ifd);
	close(ofd);
	ifd = Open(ddname, O_RDONLY);
	read_dumpsize();
	if (dumpsize <= 0) {
		log(LOG_ERR, "savecore: the dump says it holds no pages\n");
		close(ifd);
		free(cp);
		return (1);
	}
	(void)sprintf(cp, "vmcore.%d", bounds);
	ofd = Create(path(cp), 0644);
	Lseek(ifd, (off_t)dumplo, L_SET);
	log(LOG_NOTICE, "Saving %d bytes of image in vmcore.%d\n",
	    NBPG*dumpsize, bounds);
	want = (long)dumpsize * NBPG;
	got = 0;
	while (dumpsize > 0) {
		register int want;

		want = (dumpsize > BUFPAGES ? BUFPAGES : dumpsize) * NBPG;
		do {
			n = read(ifd, cp, want);
		} while (n < 0 && errno == EINTR);
		if (n <= 0) {
			/*
			 *	Say WHERE, not merely that.  A read that fails at
			 *	a particular block is a disk or partition problem;
			 *	one that fails at the same offset every time is
			 *	something else again, and "I/O error" alone
			 *	cannot tell them apart.
			 */
			fprintf(stderr,
			    "savecore: read %d bytes at +%d failed: errno %d\n",
			    want, (int)got, errno);
			log(LOG_WARNING, "WARNING: vmcore may be incomplete\n");
			break;
		}
		{
			register int w;

			do {
				w = write(ofd, cp, n);
			} while (w < 0 && errno == EINTR);
			if (w != n) {
				fprintf(stderr,
				    "savecore: write failed at +%d e%d\n",
				    (int)got, errno);
				log(LOG_WARNING,
				    "WARNING: vmcore may be incomplete\n");
				break;
			}
		}
		got += n;
		dumpsize -= n/NBPG;
	}
	close(ifd);
	close(ofd);
	free(cp);
	if (got != want) {
		log(LOG_ERR, "savecore: wrote %d of %d bytes; the dump is kept\n",
		    (int)got, (int)want);
		return (1);
	}
	fp = fopen(path("bounds"), "w");
	fprintf(fp, "%d\n", bounds+1);
	fclose(fp);
	return (0);
}

/*
 * Versions of std routines that exit on error.
 */
Open(name, rw)
	char *name;
	int rw;
{
	int fd;

	fd = open(name, rw);
	if (fd < 0) {
		Perror(LOG_ERR, "%s: %m", name);
		exit(1);
	}
	return (fd);
}

Read(fd, buff, size)
	int fd, size;
	char *buff;
{
	int ret;

	ret = read(fd, buff, size);
	if (ret < 0) {
		/*
		 *	Three arguments, always.  Perror() takes (level, msg,
		 *	s) and passes s to perror() -- so a two-argument call
		 *	makes it perror() whatever happened to be on the stack,
		 *	which here was the integer 1: the process died with a
		 *	memory fault AT ADDRESS 1 while trying to report a read
		 *	error, and the error itself was never printed.  Upstream
		 *	has the same two-argument calls.
		 */
		Perror(LOG_ERR, "read: %m", "");
		exit(1);
	}
	return (ret);
}

off_t
Lseek(fd, off, flag)
	int fd, flag;
	long off;
{
	long ret;

	ret = lseek(fd, off, flag);
	if (ret == -1) {
		Perror(LOG_ERR, "lseek: %m", "");
		exit(1);
	}
	return (ret);
}

Create(file, mode)
	char *file;
	int mode;
{
	register int fd;

	fd = creat(file, mode);
	if (fd < 0) {
		Perror(LOG_ERR, "%s: %m", file);
		exit(1);
	}
	return (fd);
}

Write(fd, buf, size)
	int fd, size;
	char *buf;
{

	if (write(fd, buf, size) < size) {
		Perror(LOG_ERR, "write: %m", "");
		exit(1);
	}
}

log(level, msg, a1, a2)
	int level;
	char *msg;
{

	fprintf(stderr, msg, a1, a2);
	syslog(level, msg, a1, a2);
}

Perror(level, msg, s)
	int level;
	char *msg;
{
	int oerrno = errno;
	
	perror(s);
	errno = oerrno;
	syslog(level, msg, s);
}

#else
/*
 * Copyright (c) 1980,1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 */

#ifndef lint
char copyright[] =
"@(#) Copyright (c) 1980,1986 Regents of the University of California.\n\
 All rights reserved.\n";
#endif not lint

#ifndef lint
static char sccsid[] = "@(#)savecore.c	5.13 (Berkeley) 10/22/87";
#endif not lint

/*
 * savecore
 */

#include <stdio.h>
#include <nlist.h>
#include <sys/param.h>
#include <sys/dir.h>
#include <sys/stat.h>
#include <sys/fs.h>
#include <sys/time.h>
#include <sys/file.h>
#include <sys/syslog.h>

#define	DAY	(60L*60L*24L)
#define	LEEWAY	(3*DAY)

#define eq(a,b) (!strcmp(a,b))
#ifdef vax
#define ok(number) ((number)&0x7fffffff)
#else
#ifdef tahoe
#define ok(number) ((number)&~0xc0000000)
#else
#define ok(number) (number)
#endif
#endif

struct nlist current_nl[] = {	/* namelist for currently running system */
#define X_DUMPDEV	0
	{ "_dumpdev" },
#define X_DUMPLO	1
	{ "_dumplo" },
#define X_TIME		2
	{ "_time" },
#define	X_DUMPSIZE	3
	{ "_dumpsize" },
#define X_VERSION	4
	{ "_version" },
#define X_PANICSTR	5
	{ "_panicstr" },
#define	X_DUMPMAG	6
	{ "_dumpmag" },
	{ "" },
};

struct nlist dump_nl[] = {	/* name list for dumped system */
	{ "_dumpdev" },		/* entries MUST be the same as */
	{ "_dumplo" },		/*	those in current_nl[]  */
	{ "_time" },
	{ "_dumpsize" },
	{ "_version" },
	{ "_panicstr" },
	{ "_dumpmag" },
	{ "" },
};

char	*system;
char	*dirname;			/* directory to save dumps in */
char	*ddname;			/* name of dump device */
char	*find_dev();
dev_t	dumpdev;			/* dump device */
time_t	dumptime;			/* time the dump was taken */
int	dumplo;				/* where dump starts on dumpdev */
int	dumpsize;			/* amount of memory dumped */
int	dumpmag;			/* magic number in dump */
time_t	now;				/* current date */
char	*path();
char	*malloc();
char	*ctime();
char	vers[80];
char	core_vers[80];
char	panic_mesg[80];
int	panicstr;
off_t	lseek();
off_t	Lseek();
int	Verbose;
int	force;
int	clear;
extern	int errno;

main(argc, argv)
	char **argv;
	int argc;
{
	char *cp;

	argc--, argv++;
	while (argc > 0 && argv[0][0] == '-') {
		for (cp = &argv[0][1]; *cp; cp++) switch (*cp) {

		case 'f':
			force++;
			break;

		case 'v':
			Verbose++;
			break;

		case 'c':
			clear++;
			break;

		default:
		usage:
			fprintf(stderr,
			    "usage: savecore [-f] [-v] dirname [ system ]\n");
			exit(1);
		}
		argc--, argv++;
	}
	if (argc != 1 && argc != 2)
		goto usage;
	dirname = argv[0];
	if (argc == 2)
		system = argv[1];
	openlog("savecore", LOG_ODELAY, LOG_AUTH);
	if (access(dirname, W_OK) < 0) {
		Perror(LOG_ERR, "%s: %m", dirname);
		exit(1);
	}
	read_kmem();
	if (!dump_exists()) {
		if (Verbose)
			fprintf(stderr, "savecore: No dump exists.\n");
		exit(0);
	}
	if (clear) {
		clear_dump();
		exit(0);
	}
	(void) time(&now);
	check_kmem();
	if (panicstr)
		syslog(LOG_CRIT, "reboot after panic: %s\n", panic_mesg);
	else
		syslog(LOG_CRIT, "reboot\n");
	if ((!get_crashtime() || !check_space()) && !force)
		exit(1);
	save_core();
	clear_dump();
	exit(0);
}

dump_exists()
{
	register int dumpfd;
	int word;

	dumpfd = Open(ddname, O_RDONLY);
	Lseek(dumpfd, (off_t)(dumplo + ok(dump_nl[X_DUMPMAG].n_value)), L_SET);
	Read(dumpfd, (char *)&word, sizeof (word));
	close(dumpfd);
	if (Verbose && word != dumpmag) {
		printf("dumplo = %d (%d bytes)\n", dumplo/DEV_BSIZE, dumplo);
		printf("magic number mismatch: %x != %x\n", word, dumpmag);
	}
	return (word == dumpmag);
}

clear_dump()
{
	register int dumpfd;
	int zero = 0;

	dumpfd = Open(ddname, O_WRONLY);
	Lseek(dumpfd, (off_t)(dumplo + ok(dump_nl[X_DUMPMAG].n_value)), L_SET);
	Write(dumpfd, (char *)&zero, sizeof (zero));
	close(dumpfd);
}

char *
find_dev(dev, type)
	register dev_t dev;
	register int type;
{
	register DIR *dfd = opendir("/dev");
	struct direct *dir;
	struct stat statb;
	static char devname[MAXPATHLEN + 1];
	char *dp;

	strcpy(devname, "/dev/");
	while ((dir = readdir(dfd))) {
		strcpy(devname + 5, dir->d_name);
		if (stat(devname, &statb)) {
			perror(devname);
			continue;
		}
		if ((statb.st_mode&S_IFMT) != type)
			continue;
		if (dev == statb.st_rdev) {
			closedir(dfd);
			dp = malloc(strlen(devname)+1);
			strcpy(dp, devname);
			return (dp);
		}
	}
	closedir(dfd);
	log(LOG_ERR, "Can't find device %d/%d\n", major(dev), minor(dev));
	exit(1);
	/*NOTREACHED*/
}

int	cursyms[] =
    { X_DUMPDEV, X_DUMPLO, X_VERSION, X_DUMPMAG, -1 };
int	dumpsyms[] =
    { X_TIME, X_DUMPSIZE, X_VERSION, X_PANICSTR, X_DUMPMAG, -1 };
read_kmem()
{
	register char *cp;
	FILE *fp;
	char *dump_sys;
	int kmem, i;
	
	dump_sys = system ? system : "/vmunix";
	nlist("/vmunix", current_nl);
	nlist(dump_sys, dump_nl);
	/*
	 * Some names we need for the currently running system,
	 * others for the system that was running when the dump was made.
	 * The values obtained from the current system are used
	 * to look for things in /dev/kmem that cannot be found
	 * in the dump_sys namelist, but are presumed to be the same
	 * (since the disk partitions are probably the same!)
	 */
	for (i = 0; cursyms[i] != -1; i++)
		if (current_nl[cursyms[i]].n_value == 0) {
			log(LOG_ERR, "/vmunix: %s not in namelist\n",
			    current_nl[cursyms[i]].n_name);
			exit(1);
		}
	for (i = 0; dumpsyms[i] != -1; i++)
		if (dump_nl[dumpsyms[i]].n_value == 0) {
			log(LOG_ERR, "%s: %s not in namelist\n", dump_sys,
			    dump_nl[dumpsyms[i]].n_name);
			exit(1);
		}
	kmem = Open("/dev/kmem", O_RDONLY);
	Lseek(kmem, (long)current_nl[X_DUMPDEV].n_value, L_SET);
	Read(kmem, (char *)&dumpdev, sizeof (dumpdev));
	Lseek(kmem, (long)current_nl[X_DUMPLO].n_value, L_SET);
	Read(kmem, (char *)&dumplo, sizeof (dumplo));
	Lseek(kmem, (long)current_nl[X_DUMPMAG].n_value, L_SET);
	Read(kmem, (char *)&dumpmag, sizeof (dumpmag));
	dumplo *= DEV_BSIZE;
	ddname = find_dev(dumpdev, S_IFBLK);
	fp = fdopen(kmem, "r");
	if (fp == NULL) {
		log(LOG_ERR, "Couldn't fdopen kmem\n");
		exit(1);
	}
	if (system)
		return;
	fseek(fp, (long)current_nl[X_VERSION].n_value, L_SET);
	fgets(vers, sizeof (vers), fp);
	fclose(fp);
}

check_kmem()
{
	FILE *fp;
	register char *cp;

	fp = fopen(ddname, "r");
	if (fp == NULL) {
		Perror(LOG_ERR, "%s: %m", ddname);
		exit(1);
	}
	fseek(fp, (off_t)(dumplo+ok(dump_nl[X_VERSION].n_value)), L_SET);
	fgets(core_vers, sizeof (core_vers), fp);
	fclose(fp);
	if (!eq(vers, core_vers) && system == 0) {
		log(LOG_WARNING, "Warning: vmunix version mismatch:\n");
		log(LOG_WARNING, "\t%s\n", vers);
		log(LOG_WARNING, "and\t%s\n", core_vers);
	}
	fp = fopen(ddname, "r");
	fseek(fp, (off_t)(dumplo + ok(dump_nl[X_PANICSTR].n_value)), L_SET);
	fread((char *)&panicstr, sizeof (panicstr), 1, fp);
	if (panicstr) {
		fseek(fp, dumplo + ok(panicstr), L_SET);
		cp = panic_mesg;
		do
			*cp = getc(fp);
		while (*cp++);
	}
	fclose(fp);
}

get_crashtime()
{
	int dumpfd;
	time_t clobber = (time_t)0;

	dumpfd = Open(ddname, O_RDONLY);
	Lseek(dumpfd, (off_t)(dumplo + ok(dump_nl[X_TIME].n_value)), L_SET);
	Read(dumpfd, (char *)&dumptime, sizeof dumptime);
	close(dumpfd);
	if (dumptime == 0) {
		if (Verbose)
			printf("Dump time is zero.\n");
		return (0);
	}
	printf("System went down at %s", ctime(&dumptime));
	if (dumptime < now - LEEWAY || dumptime > now + LEEWAY) {
		printf("dump time is unreasonable\n");
		return (0);
	}
	return (1);
}

char *
path(file)
	char *file;
{
	register char *cp = malloc(strlen(file) + strlen(dirname) + 2);

	(void) strcpy(cp, dirname);
	(void) strcat(cp, "/");
	(void) strcat(cp, file);
	return (cp);
}

check_space()
{
	struct stat dsb;
	register char *ddev;
	int dfd, spacefree;
	struct fs fs;

	if (stat(dirname, &dsb) < 0) {
		Perror(LOG_ERR, "%s: %m", dirname);
		exit(1);
	}
	ddev = find_dev(dsb.st_dev, S_IFBLK);
	dfd = Open(ddev, O_RDONLY);
	Lseek(dfd, SBOFF, L_SET);
	Read(dfd, (char *)&fs, sizeof (fs));
	close(dfd);
 	spacefree = freespace(&fs, fs.fs_minfree) * fs.fs_fsize / 1024;
 	if (spacefree < read_number("minfree")) {
		log(LOG_WARNING, "Dump omitted, not enough space on device\n");
		return (0);
	}
	if (freespace(&fs, fs.fs_minfree) < 0)
		log(LOG_WARNING,
		    "Dump performed, but free space threshold crossed\n");
	return (1);
}

read_number(fn)
	char *fn;
{
	char lin[80];
	register FILE *fp;

	fp = fopen(path(fn), "r");
	if (fp == NULL)
		return (0);
	if (fgets(lin, 80, fp) == NULL) {
		fclose(fp);
		return (0);
	}
	fclose(fp);
	return (atoi(lin));
}

#define	BUFPAGES	(256*1024/NBPG)		/* 1/4 Mb */

save_core()
{
	register int n;
	register char *cp;
	register int ifd, ofd, bounds;
	register FILE *fp;

	cp = malloc(BUFPAGES*NBPG);
	if (cp == 0) {
		fprintf(stderr, "savecore: Can't allocate i/o buffer.\n");
		return;
	}
	bounds = read_number("bounds");
	ifd = Open(system?system:"/vmunix", O_RDONLY);
	(void)sprintf(cp, "vmunix.%d", bounds);
	ofd = Create(path(cp), 0644);
	while((n = Read(ifd, cp, BUFSIZ)) > 0)
		Write(ofd, cp, n);
	close(ifd);
	close(ofd);
	ifd = Open(ddname, O_RDONLY);
	Lseek(ifd, (off_t)(dumplo + ok(dump_nl[X_DUMPSIZE].n_value)), L_SET);
	Read(ifd, (char *)&dumpsize, sizeof (dumpsize));
	(void)sprintf(cp, "vmcore.%d", bounds);
	ofd = Create(path(cp), 0644);
	Lseek(ifd, (off_t)dumplo, L_SET);
	log(LOG_NOTICE, "Saving %d bytes of image in vmcore.%d\n",
	    NBPG*dumpsize, bounds);
	while (dumpsize > 0) {
		n = Read(ifd, cp,
		    (dumpsize > BUFPAGES ? BUFPAGES : dumpsize) * NBPG);
		if (n == 0) {
			log(LOG_WARNING, "WARNING: vmcore may be incomplete\n");
			break;
		}
		Write(ofd, cp, n);
		dumpsize -= n/NBPG;
	}
	close(ifd);
	close(ofd);
	fp = fopen(path("bounds"), "w");
	fprintf(fp, "%d\n", bounds+1);
	fclose(fp);
	free(cp);
}

/*
 * Versions of std routines that exit on error.
 */
Open(name, rw)
	char *name;
	int rw;
{
	int fd;

	fd = open(name, rw);
	if (fd < 0) {
		Perror(LOG_ERR, "%s: %m", name);
		exit(1);
	}
	return (fd);
}

Read(fd, buff, size)
	int fd, size;
	char *buff;
{
	int ret;

	ret = read(fd, buff, size);
	if (ret < 0) {
		Perror(LOG_ERR, "read: %m");
		exit(1);
	}
	return (ret);
}

off_t
Lseek(fd, off, flag)
	int fd, flag;
	long off;
{
	long ret;

	ret = lseek(fd, off, flag);
	if (ret == -1) {
		Perror(LOG_ERR, "lseek: %m");
		exit(1);
	}
	return (ret);
}

Create(file, mode)
	char *file;
	int mode;
{
	register int fd;

	fd = creat(file, mode);
	if (fd < 0) {
		Perror(LOG_ERR, "%s: %m", file);
		exit(1);
	}
	return (fd);
}

Write(fd, buf, size)
	int fd, size;
	char *buf;
{

	if (write(fd, buf, size) < size) {
		Perror(LOG_ERR, "write: %m");
		exit(1);
	}
}

log(level, msg, a1, a2)
	int level;
	char *msg;
{

	fprintf(stderr, msg, a1, a2);
	syslog(level, msg, a1, a2);
}

Perror(level, msg, s)
	int level;
	char *msg;
{
	int oerrno = errno;
	
	perror(s);
	errno = oerrno;
	syslog(level, msg, s);
}

#endif
