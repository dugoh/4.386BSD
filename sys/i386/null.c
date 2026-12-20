/*
 * null.c -- /dev/null.
 *
 *	4.3BSD keeps this in vax/mem.c, as minor 2 of the memory device:
 *	/dev/mem, /dev/kmem and /dev/null are one driver there because they
 *	are one idea -- a character device that is not backed by anything.
 *	This port has no memory device, so there is no mem.c to hang it on,
 *	and the choice was between writing a memory driver it does not need
 *	and giving the null file a row of its own.
 *
 *	The row is the honest answer.  /dev/null is not a placeholder: it is
 *	the file every shell script redirects to, and its absence was the
 *	first thing anyone noticed about a freshly installed system.
 *
 *	The semantics are the ones the rest of the system assumes:
 *
 *	read	always at end of file, so read(2) returns 0
 *	write	accepts everything and keeps nothing
 *	ioctl	ENOTTY, which is what a character device that is not a
 *		terminal says, and what a program finds out by trying
 *
 *	Nothing here allocates, sleeps or locks, which is why it needs no
 *	interrupt handling and no per-unit state: every node with this major
 *	is the same file.
 */

#include "param.h"
#include "systm.h"
#include "uio.h"
#include "errno.h"

/*
 * The read is empty, not zero-filled.
 *
 * uio->uio_resid is left alone, so read(2) copies nothing and returns the
 * difference -- zero bytes, which is end of file.  Reading /dev/null must
 * not block, so an empty read is not an error here.
 */
nullread(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	dev = dev;
	uio = uio;

	return (0);
}

/*
 * And the write is discarded -- but CONSUMED, and the difference is the
 * whole of this function.
 *
 * rwuio() computes write(2)'s return value as `count - uio->uio_resid', so a
 * driver that returns 0 without touching uio_resid tells the caller it wrote
 * NOTHING.  This used to do exactly that, under a comment claiming it
 * matched 4.3BSD.  It did not: upstream's mmrw() (vax/mem.c, the case
 * labelled `EOF/RATHOLE') sets `c = iov->iov_len' and falls through to
 * `uio->uio_resid -= c'.  Checked against the source rather than remembered,
 * which is how the comment came to be wrong in the first place.
 *
 * What the bug cost is worth stating, because nothing failed loudly.  Every
 * `write(fd, buf, n)' to /dev/null returned 0, and each caller then did the
 * thing its own source says it does -- checked against that source, not
 * against intuition:
 *
 *	cp file /dev/null	bin/cp.c: `if (write(fnew, buf, n) != n)' ->
 *				Perror(to) and exit 1.  A copy to the bit
 *				bucket reported a write failure.
 *	while (n > 0)		never advances: n -= 0 for ever.  No program
 *		n -= write(...)	shipped here is written that way, but it is
 *				the shape a copy loop is supposed to be
 *				allowed to have.
 *	printf to /dev/null	stdio/flsbuf.c: `if (rn != n)' -> _IOERR and
 *				EOF.  Output is lost and ferror() is set.
 *	sh's own output		io.c and print.c ignore write()'s return
 *				value, so a shell writing to /dev/null loses
 *				the text and says nothing.
 *
 * and stderr redirected to /dev/null is in every shell script on the
 * machine, this project's own `2>/dev/null' included.  None of that is a
 * crash, which is why it went unnoticed.
 *
 * The loop is upstream's: it walks the iovecs rather than zeroing uio_resid
 * in one step.  Zeroing would be observably identical, because the only
 * thing rwuio reads afterwards is uio_resid -- but the walk is the shape
 * 4.3BSD uses, it costs nothing, and it leaves iov_base, iov_len and
 * uio_offset consistent for any caller that looks at them instead of
 * trusting the return value.
 */
nullwrite(dev, uio)
	dev_t dev;
	struct uio *uio;
{
	register struct iovec *iov;
	register int c;

	dev = dev;
	while (uio->uio_resid > 0) {
		iov = uio->uio_iov;
		/*
		 * A zero-length iovec is SKIPPED, not consumed.  Adding it
		 * would leave uio_resid where it was and this loop would
		 * never end -- which is the same bug in a smaller place.
		 * Upstream advances past it for the same reason, and panics
		 * if the count goes negative rather than walking off the
		 * array.
		 */
		if (iov->iov_len == 0) {
			uio->uio_iov++;
			uio->uio_iovcnt--;
			if (uio->uio_iovcnt < 0)
				panic("nullwrite");
			continue;
		}
		c = iov->iov_len;
		iov->iov_base += c;
		iov->iov_len -= c;
		uio->uio_offset += c;
		uio->uio_resid -= c;
	}
	return (0);
}

/*
 * null_devioctl -- the ioctl for the /dev/null character major.
 *
 *	Named apart from nullioctl() in sys/tty_conf.c, which is the *line
 *	discipline's* and returns -1.  Both were called nullioctl, so the
 *	kernel link carried two definitions of one symbol and which one a
 *	caller got was the linker's choice -- deterministic in practice and
 *	nondeterministic in principle, which is worse than either answer.
 *	4.3BSD has only the line-discipline one; the port gave /dev/null a
 *	file of its own and coined a second.
 */
null_devioctl(dev, com, data, flag)
	dev_t dev;
	int com;
	caddr_t data;
	int flag;
{
	dev = dev;
	com = com;
	data = data;
	flag = flag;

	return (ENOTTY);
}
