/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)msgbuf.h	7.1 (Berkeley) 6/4/86
 */

#define	MSG_MAGIC	0x063061
#define	MSG_BSIZE	(4096 - 4 * sizeof (long))
struct	msgbuf {
	long	msg_magic;
	long	msg_bufx;
	long	msg_bufr;
	/*
	 *	PORT: bytes valid in the ring, 0..MSG_BSIZE.
	 *
	 *	Without it the only way to tell a full ring from an empty one
	 *	is to compare msg_bufr with msg_bufx, and after the writer has
	 *	wrapped they are equal in both states.  When printf's output
	 *	first exceeded 4 KB during boot (one line longer than before)
	 *	msg_bufx wrapped to 7 with msg_bufr still 0, and FIONREAD
	 *	reported the log as 7 bytes long: the whole of the self-test
	 *	summary -- the tail the klogtest program looks for -- was
	 *	unreachable through a ring whose reader could not see it had
	 *	been lapped.  The count is maintained by putchar() in
	 *	subr_prf.c and consumed by logread()/logioctl() in subr_log.c.
	 */
	long	msg_cnt;
	char	msg_bufc[MSG_BSIZE];
};
#ifdef KERNEL
struct	msgbuf msgbuf;
#endif
