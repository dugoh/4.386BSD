/*
 * Copyright (c) 1982, 1986 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)mem.c	7.1 (Berkeley) 6/5/86
 */

/*
 * mem.c -- /dev/mem and /dev/kmem.
 *
 *	4.3BSD keeps these in vax/mem.c, together with /dev/null, because all
 *	three are "a character device that is not backed by a file".  This is
 *	that driver for a machine with one flat address space, and the two
 *	differences from the VAX version are both worth stating plainly
 *	rather than papering over:
 *
 *	1. On a VAX, /dev/mem is *physical* memory and /dev/kmem is the
 *	   kernel's *virtual* memory, and they differ because the VAX maps
 *	   kernel virtual addresses through page tables the kernel chooses.
 *	   This port runs the kernel at its physical address -- the linker
 *	   places it at 0x100000 and nothing relocates it -- so a kernel
 *	   address IS a physical address and the two devices answer the same
 *	   question.  They are both provided because programs ask for them by
 *	   name: route(8) opens /dev/kmem, and a /dev/kmem that does not
 *	   exist fails with ENOENT at the first thing a reader tries.
 *
 *	2. The VAX's minor 3 is Unibus memory, addressed through a separate
 *	   bus.  There is no such thing here, and a minor that pretends to be
 *	   one would return garbage with no way to tell.
 *
 *	/dev/null is NOT minor 2 here, although it is on a VAX: this port
 *	gives it a major of its own (null.c) because there was no memory
 *	driver to hang it on when it was needed.  Two drivers answering for
 *	the same node would be worse than one absence.
 *
 *	The address space is the whole of physical memory, [0, physmem*NBPG),
 *	and a request that runs past the end is EFAULT -- not a clamp, which
 *	would silently return the wrong bytes, and not a panic.
 *
 *	Access control is the node's mode, as it is on the VAX: nothing here
 *	checks a credential, and /dev/mem is 0640 root:kmem so that only root
 *	can open it.  A driver that trusted its own check instead would be
 *	the place to look for a bug; the file system's permission bits are
 *	one implementation, not two.
 */

#include "param.h"
#include <machine/i386.h>	/* NBPG */
#include "systm.h"
#include "dir.h"
#include "user.h"
#include "uio.h"
#include "errno.h"

extern	int	physmem;	/* in pages, from the boot's memory probe */

memread(dev, uio)
	dev_t dev;
	struct uio *uio;
{

	return (mmrw(dev, uio, UIO_READ));
}

memwrite(dev, uio)
	dev_t dev;
	struct uio *uio;
{

	return (mmrw(dev, uio, UIO_WRITE));
}

/*
 * mmrw -- the transfer, one iovec at a time.
 *
 * uiomove() does the copy and the offset arithmetic, so this only has to
 * answer "is the range addressable?" and hand over a pointer.  The loop is
 * 4.3BSD's shape, less the page-mapping it does for a VAX: here the address
 * in the iovec is already the address to use.
 */
mmrw(dev, uio, rw)
	dev_t dev;
	struct uio *uio;
	enum uio_rw rw;
{
	register int o;
	register u_int c;
	register struct iovec *iov;
	int error = 0;

	while (uio->uio_resid > 0 && error == 0) {
		iov = uio->uio_iov;
		if (iov->iov_len == 0) {
			uio->uio_iov++;
			uio->uio_iovcnt--;
			if (uio->uio_iovcnt < 0)
				panic("mmrw");
			continue;
		}
		switch (minor(dev)) {

/* minor device 0 is physical memory */
/* minor device 1 is kernel memory, which is physical memory here */
		case 0:
		case 1:
			o = (int)uio->uio_offset;
			if (o < 0 || (u_int)o >= (u_int)physmem * NBPG)
				goto fault;
			c = (u_int)iov->iov_len;
			if ((u_int)o + c > (u_int)physmem * NBPG)
				goto fault;
			error = uiomove((caddr_t)o, (int)c, rw, uio);
			continue;

		default:
			goto fault;
		}
	}
	return (error);
fault:
	return (EFAULT);
}
