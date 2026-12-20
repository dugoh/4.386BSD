/*
 * a.out.h for the i386 cross-linker.
 *
 * The 4.3BSD header, unchanged except for ZMAGIC's text offset: the
 * target's page is 4096 (CLSIZE*NBPG with NBPG=4096, CLSIZE=1), not the
 * VAX's 1024.  This must agree with `pagesize' in ld.c and with the
 * offset the bootstrap uses when it seeks past the header page.
 */
#include <sys/exec.h>

#define	N_BADMAG(x) \
    (((x).a_magic)!=OMAGIC && ((x).a_magic)!=NMAGIC && ((x).a_magic)!=ZMAGIC)

#define	N_TXTOFF(x) \
	((x).a_magic==ZMAGIC ? 4096 : sizeof (struct exec))
#define N_SYMOFF(x) \
	(N_TXTOFF(x) + (x).a_text+(x).a_data + (x).a_trsize+(x).a_drsize)
#define	N_STROFF(x) \
	(N_SYMOFF(x) + (x).a_syms)

struct relocation_info {
	int	r_address;
unsigned int	r_symbolnum:24,
		r_pcrel:1,
		r_length:2,
		r_extern:1,
		:4;
};

struct	nlist {
	union {
		char	*n_name;
		long	n_strx;
	} n_un;
unsigned char	n_type;
	char	n_other;
	short	n_desc;
unsigned long	n_value;
};
#define	n_hash	n_desc

#define	N_UNDF	0x0
#define	N_ABS	0x2
#define	N_TEXT	0x4
#define	N_DATA	0x6
#define	N_BSS	0x8
#define	N_COMM	0x12
#define	N_FN	0x1e
#define	N_EXT	01
#define	N_TYPE	0x1e
#define	N_STAB	0xe0
#define	N_FORMAT	"%08x"
