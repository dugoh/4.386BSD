/*
 * mtpr.h -- the interrupt-priority functions, as machine-independent code
 * asks for them.
 *
 * On the VAX this header is the MTPR instruction (move to processor
 * register), and raising an interrupt priority is a processor register
 * write: splnet() sets the PSL to network level, splimp() to the level that
 * masks both network and disk, and so on up a hardware ladder.
 *
 * This machine has no such ladder.  There is one interrupt-enable bit and a
 * PIC mask, so locore.s models two levels -- interrupts off and interrupts
 * on -- and every spl name above zero is splhigh.  That is stated at the
 * functions themselves in i386/locore.s; this header exists because
 * 4.3BSD's net/raw_cb.c and net/raw_usrreq.c include "../machine/mtpr.h"
 * unconditionally, and a machine that has no MTPR still has to answer for
 * the names those files call.
 *
 * The prototypes live here rather than in a machine-independent header
 * because that is where upstream puts them: the spl functions are
 * machine-dependent and every machine declares its own.
 */

int	spl0();
int	splhigh();
int	splx();
int	splimp();
int	splnet();
int	splbio();
int	spltty();
int	splclock();
int	splsoftclock();
int	splsofttty();
