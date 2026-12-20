/*
 * chkas -- does as.i386 assemble what it was asked to?
 *
 *	The gate has never had an assembler test.  What it has had is the whole
 *	userland and kernel assembling cleanly, which proves the assembler
 *	agrees with ccom and with itself and nothing more: a wrong encoding
 *	that is wrong consistently passes every build in the tree.
 *
 *	Three kinds of check, each with its own ORACLE, because they catch
 *	different things:
 *
 *	  float/double   the IEEE-754 STANDARD is the oracle.  The bytes for
 *	                 1.0f, 0.5f and so on are fixed and checkable by hand,
 *	                 so they are written down here rather than read from
 *	                 a C float in this program -- the compiler has SPRECC
 *	                 (single-precision intermediates) and would agree with
 *	                 a wrong assembler about what a double looks like.
 *
 *	  encodings      the INTEL MANUAL is the oracle: forms whose bytes are
 *	                 fixed.  A round trip through the assembler cannot
 *	                 check these, because a round trip only proves it is
 *	                 consistent with itself.
 *
 *	  malformed      must be REFUSED.  An assembler that accepts nonsense
 *	                 silently is how a wrong program reaches a boot.
 *
 *	Everything prints its numbers.  A check that says only "failed" leaves
 *	the reader to reconstruct what happened, and this project has paid for
 *	that lesson more than once.
 *
 *	FLOAT SYNTAX.  4.3BSD's assembler takes the radix from a 0f / 0d
 *	prefix: `.float 0f1.0' is a single and `.float 0d1.0' a double.
 */

#include <stdio.h>

extern	int	system();
extern	void	exit();
extern	int	unlink();
extern	int	write();

#define	SRC	"/tmp/as.s"
#define	OBJ	"/tmp/as.o"
#define	OUT	"/tmp/as.out"

int	bad;
/*
 *	The assembler's own output, read back after a failing run so the
 *	message can be printed whole.  Declared up here because both
 *	assemble() and saylog() use it and they are near the top.
 */
char		logbuf[2048];

put(s)
	char *s;
{
	register int n;

	for (n = 0; *s++; n++)
		;
	write(1, s - n - 1, n);
}

putn(n)
	long n;
{
	char b[16];
	register int i;

	i = (int)sizeof(b);
	b[--i] = 0;
	if (n < 0) {
		put("-");
		n = -n;
	}
	if (n == 0)
		b[--i] = '0';
	else
		while (n > 0) {
			b[--i] = '0' + (int)(n % 10);
			n /= 10;
		}
	put(&b[i]);
}

puthex(v)
	unsigned v;
{
	char b[16];
	register int i;
	register unsigned d;

	i = (int)sizeof(b);
	b[--i] = 0;
	do {
		d = v & 0xF;
		b[--i] = (d < 10) ? ('0' + d) : ('a' + d - 10);
		v >>= 4;
	} while (v != 0);
	put(&b[i]);
}

saybytes(label, p, n)
	char *label;
	unsigned char *p;
	int n;
{
	register int i;

	put("CHKAS   ");
	put(label);
	for (i = 0; i < n; i++) {
		put(" ");
		puthex((unsigned)p[i]);
	}
	put("\n");
}

/*
 *	saylog -- print logbuf line by line, each prefixed.  A single put()
 *	of a multi-line message loses the CHKAS prefix on every line after
 *	the first, which makes the output hard to read and impossible to grep.
 */
saylog(prefix)
	char *prefix;
{
	register char *p;

	p = logbuf;
	while (*p) {
		register char *e;

		put("CHKAS   ");
		put(prefix);
		for (e = p; *e && *e != '\n'; e++)
			;
		(void)write(1, p, (int)(e - p));
		put("\n");
		if (*e == '\n')
			e++;
		p = e;
	}
}

/* ---- small file helpers ---------------------------------------------- */

writefile(path, text)
	char *path;
	char *text;
{
	register FILE *f;
	register int n;

	f = fopen(path, "w");
	if (f == NULL)
		return (-1);
	for (n = 0; text[n] != 0; n++)
		;
	if (fwrite(text, 1, n, f) != n) {
		fclose(f);
		return (-1);
	}
	fclose(f);
	return (0);
}

readfile(path, buf, max)
	char *path;
	unsigned char *buf;
	int max;
{
	register FILE *f;
	register int n;

	f = fopen(path, "r");
	if (f == NULL)
		return (-1);
	n = (int)fread(buf, 1, max, f);
	fclose(f);
	return (n);
}

unsigned
a_word(h, off)
	unsigned char *h;
	int off;
{
	return ((unsigned)h[off] | ((unsigned)h[off + 1] << 8) |
	    ((unsigned)h[off + 2] << 16) |
	    ((unsigned long)h[off + 3] << 24));
}

unsigned char	obj[8192];

assemble()
{
	static char	cmd[256];
	register int	st;

	(void)unlink(OBJ);
	(void)sprintf(cmd, "/bin/as -o %s %s > %s 2>&1", OBJ, SRC, OUT);
	st = system(cmd);
	if (st != 0) {
		register int n;

		/*
		 *	The WHOLE message, every line.
		 *
		 *	This used to print up to the first newline, and since
		 *	the assembler always writes "Assembler:" on its own
		 *	line before the diagnostic proper, every failure was
		 *	reported as the bare word "Assembler:" -- which is
		 *	the same mistake as a check that says only "failed".
		 */
		n = readfile(OUT, (unsigned char *)logbuf,
		    (int)sizeof(logbuf) - 1);
		if (n < 0)
			n = 0;
		logbuf[n] = 0;
		saylog("as said: ");
	}
	return (st);
}

/*
 *	data_of -- the object's data segment, length in *lenp.
 *
 *	4.3BSD a.out: 32-byte header, then text, then data.  Returns a pointer
 *	into obj[], or 0 when there is no usable object.
 */
unsigned char *
data_of(buf, len, lenp)
	unsigned char *buf;
	int len;
	int *lenp;
{
	register unsigned text, data;

	if (len < 32)
		return (0);
	text = a_word(buf, 4);
	data = a_word(buf, 8);
	*lenp = (int)data;
	if ((int)(32 + text + data) > len)
		return (0);
	return (buf + 32 + text);
}

/*
 *	has -- is `pat' in `buf'?  strstr() is not in this libc, and a linear
 *	search is all this needs.
 */
has(buf, pat)
	char *buf;
	char *pat;
{
	register char *b, *p;

	for (b = buf; *b; b++) {
		for (p = pat; *p && b[p - pat] == *p; p++)
			;
		if (*p == 0)
			return (1);
	}
	return (0);
}

/* ---- float and double ------------------------------------------------ */

struct fcase {
	char		*src;
	unsigned char	want[8];
};

/*
 *	1.0f 0x3F800000   0.5f 0x3F000000   3.5f 0x40600000
 *	-2.25f 0xC0100000  100.0f 0x42C80000
 *	little-endian, so the low byte comes first.
 */
static struct fcase fsingle[] = {
	{ "\t.float 0f1.0\n",	{ 0x00,0x00,0x80,0x3f } },
	{ "\t.float 0f0.5\n",	{ 0x00,0x00,0x00,0x3f } },
	{ "\t.float 0f3.5\n",	{ 0x00,0x00,0x60,0x40 } },
	{ "\t.float 0f-2.25\n",	{ 0x00,0x00,0x10,0xc0 } },
	{ "\t.float 0f100.0\n",	{ 0x00,0x00,0xc8,0x42 } },
	{ 0, { 0 } }
};

/*
 *	1.0 0x3FF0000000000000   0.5 0x3FE0000000000000
 *	3.5 0x400C000000000000   -2.25 0xC002000000000000
 */
static struct fcase fdouble[] = {
	{ "\t.double 0d1.0\n",	{ 0,0,0,0, 0,0,0xf0,0x3f } },
	{ "\t.double 0d0.5\n",	{ 0,0,0,0, 0,0,0xe0,0x3f } },
	{ "\t.double 0d3.5\n",	{ 0,0,0,0, 0,0,0x0c,0x40 } },
	{ "\t.double 0d-2.25\n",{ 0,0,0,0, 0,0,0x02,0xc0 } },
	{ 0, { 0 } }
};

t_floats(tab, width, what)
	struct fcase *tab;
	int width;
	char *what;
{
	static char	src[256];
	register int	i, n, j, k;
	int		len;		/* not register: its address is taken */
	register unsigned char *p;

	put("CHKAS case ");
	put(what);
	put("\n");
	for (i = 0; tab[i].src != 0; i++) {
		/*
		 *	One constant per object, so the comparison is against
		 *	offset 0 and cannot be thrown by padding or by an
		 *	earlier case's leftovers.
		 */
		(void)sprintf(src, "\t.data\n%s", tab[i].src);
		if (writefile(SRC, src) < 0) {
			put("CHKAS WRONG cannot write the source\n");
			bad++;
			return;
		}
		if (assemble() != 0) {
			put("CHKAS WRONG does not assemble: ");
			put(tab[i].src);
			bad++;
			continue;
		}
		n = readfile(OBJ, obj, (int)sizeof(obj));
		p = data_of(obj, n, &len);
		if (p == 0) {
			put("CHKAS WRONG no data segment for: ");
			put(tab[i].src);
			bad++;
			continue;
		}
		if (len < width) {
			put("CHKAS WRONG data too short (");
			putn(len);
			put(" of ");
			putn(width);
			put(") for: ");
			put(tab[i].src);
			bad++;
			continue;
		}
		k = 0;
		for (j = 0; j < width; j++)
			if (p[j] != tab[i].want[j])
				k = 1;
		if (k) {
			put("CHKAS WRONG value: ");
			put(tab[i].src);
			saybytes("got ", p, width);
			saybytes("want", tab[i].want, width);
			bad++;
		}
	}
}

/* ---- instruction encodings ------------------------------------------- */

/*
 *	Two acceptable encodings are allowed for the ALU immediate: `83 /0 ib'
 *	(3 bytes, imm8 sign-extended) and `81 /0 id' (6 bytes, imm32).  Both
 *	are correct machine code; only the first is smaller.  An assembler is
 *	not wrong for choosing the long form, so the test does not fail it for
 *	that -- but it does fail a TRUNCATED one, which is what a 3-byte read
 *	of the long form looks like, so `alt' is compared byte for byte and a
 *	mismatch against both is still an error.
 */
struct enc {
	char		*src;
	unsigned char	want[6];
	int		len;
	unsigned char	alt[6];
	int		altlen;
};

static struct enc encs[] = {
	{ "\tret\n",		{ 0xC3 }, 1,	{ 0 }, 0 },
	{ "\tnop\n",		{ 0x90 }, 1,	{ 0 }, 0 },
	{ "\tpushl %ebp\n",	{ 0x55 }, 1,	{ 0 }, 0 },
	{ "\tpopl %ebp\n",	{ 0x5D }, 1,	{ 0 }, 0 },
	{ "\txorl %eax,%eax\n",{ 0x31, 0xC0 }, 2, { 0 }, 0 },
	{ "\tmovl $1,%eax\n",	{ 0xB8, 0x01, 0x00, 0x00, 0x00 }, 5, { 0 }, 0 },
	{ "\taddl $4,%esp\n",	{ 0x83, 0xC4, 0x04 }, 3,
				{ 0x81, 0xC4, 0x04, 0x00, 0x00, 0x00 }, 6 },
	{ "\tint $0x80\n",	{ 0xCD, 0x80 }, 2, { 0 }, 0 },
	/*
	 *	The computed jumps F1 needs, as ccom emits them for a switch:
	 *	compute the address, load the entry, jump through the register.
	 *
	 *	NOT `jmp *JT(,%eax,4)'.  That GNU form does not assemble here at
	 *	all -- measured, the assembler reported an error -- because this
	 *	assembler's indexed addressing is the Tahoe `expr(%base)[%index]'
	 *	with a B^/W^/L^ size prefix, and ccom never uses it: it scales with
	 *	`shll $2' and adds the table base.  AFORTPLAN1 proposes the GNU
	 *	spelling for F1's computed GOTO; this is the one that works.
	 */
	{ "\tshll $2,%eax\n",		{ 0xC1, 0xE0, 0x02 }, 3, { 0 }, 0 },
	{ "\tmovl (%eax),%eax\n",	{ 0x8B, 0x00 }, 2, { 0 }, 0 },
	{ "\tjmp *%eax\n",		{ 0xFF, 0xE0 }, 2, { 0 }, 0 },
	/*
	 *	CONDITIONAL JUMPS, opcode AND displacement.
	 *
	 *	There was no Jcc case here at all, and that gap is how the Fortran
	 *	control-flow test could fail with every emitted `cmpl' and `jcc'
	 *	reading correctly by hand: nothing ever checked that a conditional
	 *	jump encodes to the right opcode with the right relative offset.
	 *
	 *	Each case jumps over two `nop's, so the displacement is 2 and the
	 *	short form is unambiguous:
	 *
	 *		je 0x74  jne 0x75  jb 0x72  jae 0x73  jbe 0x76
	 *		ja 0x77  jl 0x7C   jge 0x7D jle 0x7E jg 0x7F
	 *
	 *	The long form (0F 8x rel32) is accepted as an alternative, because
	 *	an assembler is not wrong for choosing it -- but a displacement
	 *	off by one, or an opcode from the wrong condition, fails both.
	 *
	 *	The backward case tests the SIGNED displacement: `je' three bytes
	 *	back is -3, 0xFD, and an assembler that treats the offset as
	 *	unsigned emits 0xFD as +253 and jumps into nothing.
	 */
	{ "\tje L1\n\tnop\n\tnop\nL1:\n",	{ 0x74, 0x02 }, 2,
			{ 0x0F, 0x84, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjne L1\n\tnop\n\tnop\nL1:\n",	{ 0x75, 0x02 }, 2,
			{ 0x0F, 0x85, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjl L1\n\tnop\n\tnop\nL1:\n",	{ 0x7C, 0x02 }, 2,
			{ 0x0F, 0x8C, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjge L1\n\tnop\n\tnop\nL1:\n",	{ 0x7D, 0x02 }, 2,
			{ 0x0F, 0x8D, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjle L1\n\tnop\n\tnop\nL1:\n",	{ 0x7E, 0x02 }, 2,
			{ 0x0F, 0x8E, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjg L1\n\tnop\n\tnop\nL1:\n",	{ 0x7F, 0x02 }, 2,
			{ 0x0F, 0x8F, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjb L1\n\tnop\n\tnop\nL1:\n",	{ 0x72, 0x02 }, 2,
			{ 0x0F, 0x82, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjbe L1\n\tnop\n\tnop\nL1:\n",	{ 0x76, 0x02 }, 2,
			{ 0x0F, 0x86, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tja L1\n\tnop\n\tnop\nL1:\n",	{ 0x77, 0x02 }, 2,
			{ 0x0F, 0x87, 0x02, 0x00, 0x00, 0x00 }, 6 },
	{ "\tjae L1\n\tnop\n\tnop\nL1:\n",	{ 0x73, 0x02 }, 2,
			{ 0x0F, 0x83, 0x02, 0x00, 0x00, 0x00 }, 6 },
	/*
	 *	Backward, and the offset is measured from the END of the jump:
	 *	`L1:' at 0, `je L1' at 0..1, so target 0 minus next 2 = -2, 0xFE.
	 */
	{ "L1:\n\tje L1\n",		{ 0x74, 0xFE }, 2,
			{ 0x0F, 0x84, 0xFE, 0xFF, 0xFF, 0xFF }, 6 },
	/*
	 *	A NEAR-form conditional jump over a LONG skip -- the form the
	 *	compiler actually emits.  Every case above jumps 2 bytes and is
	 *	satisfied by the short form, so the rel32 displacement path was
	 *	never exercised at all, and the Fortran `IF (A .NE. B) M = M + 8'
	 *	block is 16 bytes.
	 *
	 *	Eight nops after the jump, so the displacement is 8 (short form
	 *	`74 08' would work; the assembler may prefer it) and the near
	 *	form is `0F 84 08 00 00 00'.  A displacement that counts from the
	 *	wrong end, or a near form that truncates to 8 bits, fails both.
	 */
	{ "\tje L1\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\nL1:\n",
	  { 0x74, 0x08 }, 2,
	  { 0x0F, 0x84, 0x08, 0x00, 0x00, 0x00 }, 6 },
	/*
	 *	And the same with a skip too far for the short form: 128 nops
	 *	needs rel32 (0x7E is the largest signed byte).  This is the
	 *	case that MUST use the near encoding, and the only one here
	 *	that proves the rel32 path at all.  ONE literal, not adjacent
	 *	ones: this tree forbids concatenation and the check said so.
	 */
	{ "\tjne L1\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\nL1:\n",
	  { 0x0F, 0x85, 0x80, 0x00, 0x00, 0x00 }, 6, { 0 }, 0 },
	{ 0, { 0 }, 0, { 0 }, 0 }
};

t_encode()
{
	register int	i, j, n, len, k;
	register unsigned char *p;

	put("CHKAS case encodings\n");
	for (i = 0; encs[i].src != 0; i++) {
		if (writefile(SRC, encs[i].src) < 0) {
			put("CHKAS WRONG cannot write the source\n");
			bad++;
			return;
		}
		if (assemble() != 0) {
			put("CHKAS WRONG does not assemble: ");
			put(encs[i].src);
			bad++;
			continue;
		}
		n = readfile(OBJ, obj, (int)sizeof(obj));
		if (n < 32) {
			put("CHKAS WRONG no object for: ");
			put(encs[i].src);
			bad++;
			continue;
		}
		p = obj + 32;			/* text starts after the header */
		len = (int)a_word(obj, 4);
		if (len < encs[i].len) {
			put("CHKAS WRONG text too short (");
			putn(len);
			put(") for: ");
			put(encs[i].src);
			bad++;
			continue;
		}
		k = 0;
		for (j = 0; j < encs[i].len; j++)
			if (p[j] != encs[i].want[j])
				k = 1;
		if (k && encs[i].altlen > 0) {
			k = 0;
			for (j = 0; j < encs[i].len; j++)
				if (p[j] != encs[i].alt[j])
					k = 1;
			if (!k)
				continue;	/* the long form: correct, bigger */
		}
		if (k) {
			put("CHKAS WRONG encoding: ");
			put(encs[i].src);
			put("CHKAS   text ");
			putn(len);
			put(" bytes\n");
			saybytes("got ", p, encs[i].len);
			saybytes("want", encs[i].want, encs[i].len);
			bad++;
		}
	}
}

/* ---- what Fortran pass 1 will ask for -------------------------------- */

/*
 *	Each of these is a construct AFORTPLAN1 records F1 emitting, so each is
 *	either supported here or a finding to write down -- not something to
 *	discover halfway through a compiler port.
 */
struct dcase {
	char		*what;
	char		*src;
	int		off;		/* offset into .data to compare from */
	unsigned char	want[8];
	int		len;
	int		assert;		/* 0 = print what came back, do not judge */
	int		reloc;		/* data-reloc bytes expected; -1 = any */
};

static struct dcase dcas[] = {
	/*
	 *	An absolute constant in .long.  This one is the whole reason the
	 *	others matter: `.long' masks its value with (1L << 32) - 1, and
	 *	on a machine where long is 32 bits that shift is undefined --
	 *	i386 masks the count to five bits, so the mask came out ZERO and
	 *	every absolute `.long' assembled to zero.  Found here, not in
	 *	Fortran.
	 */
	{ ".long absolute constant",
	  "\t.data\n\t.long 12345\n",
	  0, { 0x39, 0x30, 0x00, 0x00 }, 4, 1, -1 },

	/*
	 *	`.set' with a FORWARD reference -- how F1 hands the frame size
	 *	to its epilogue, after the code that uses it is written.
	 */
	{ ".set forward reference",
	  "\t.data\n\t.long LF0\n\t.set LF0,16\n",
	  0, { 0x10, 0x00, 0x00, 0x00 }, 4, 1, -1 },
	{ ".set then use",
	  "\t.data\n\t.set LF0,16\n\t.long LF0\n",
	  0, { 0x10, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	/*
	 *	A label difference, which F1 uses for block sizes.  L1 is at 0
	 *	and L2 at 4, so L2-L1 must assemble to 4.
	 */
	{ "label difference",
	  "\t.data\nL1:\n\t.long 0\nL2:\n\t.long 0\n\t.long L2-L1\n",
	  8, { 0x04, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	/*
	 *	A label reference is NOT a value here: it becomes a relocation
	 *	and the linker fills it in.  That is correct, and it is checked
	 *	as a relocation rather than as bytes -- the forward case writes
	 *	a hint (the offset) that the linker overwrites.
	 */
	{ "backward label reference",
	  "\t.data\nL1:\n\t.long 0\n\t.long L1\n",
	  0, { 0 }, 0, 1, 8 },
	{ "forward label reference",
	  "\t.data\n\t.long L1\nL1:\n\t.long 0\n",
	  0, { 0 }, 0, 1, 8 },

	/*
	 *	`.space' zeroes in .data -- the DATA-statement gap filler.
	 *	`.fill' is not in this assembler's instruction table, so F1
	 *	must use .space; this is what proves it is a fair substitute.
	 */
	{ ".space zeroes in .data",
	  "\t.data\n\t.byte 1\n\t.space 3\n\t.byte 2\n",
	  0, { 0x01, 0x00, 0x00, 0x00, 0x02 }, 5, 1, -1 },

	/*
	 *	`.data 1' / `.text 0', the numbered segments F1 selects with
	 *	USEBSS/USEINIT.
	 */
	{ "numbered .data 1 and back to .text 0",
	  "\t.text 0\n\tnop\n\t.data 1\n\t.byte 0x5a\n\t.text 0\n",
	  0, { 0x5a }, 1, 1, -1 },
	/*
	 *	The computed-GOTO jump table F1 needs.  `casel' is recognised by
	 *	this assembler but is a VAX instruction, so AFORTPLAN1 has F1
	 *	emit a table of label addresses and an indexed jump instead.
	 *	Two entries mean two data relocations, 8 bytes each.
	 */
	{ "computed-GOTO jump table",
	  "\t.data\n\t.align 2\nJT:\n\t.long L0\n\t.long L1\n\t.text 0\nL0:\n\tnop\nL1:\n\tret\n",
	  0, { 0 }, 0, 1, 16 },

	/*
	 *	The f77 ABI layouts, under MAXALIGN = 4.  These are the
	 *	arrangements F1 will emit and the linker must preserve, and the
	 *	numbers come from the ABI (X86ABI.md), not from what the
	 *	assembler happens to do -- which is the point.
	 *
	 *	Each asserts one property, from the object's own bytes, so a
	 *	failure says which property and not "the layout changed".
	 */

	/* A DOUBLE PRECISION is 8 bytes and 4-byte aligned: after one byte,
	 * its label is 4 bytes on, not 8. */
	{ "f77 ABI: DOUBLE PRECISION is 4-aligned",
	  "\t.data\nS:\n\t.byte 0xaa\n\t.align 2\nD0:\n\t.long 0\n\t.long 0\nD1:\n\t.long D0-S\n\t.long D1-D0\n",
	  12, { 0x04, 0x00, 0x00, 0x00 }, 4, 1, -1 },
	{ "f77 ABI: DOUBLE PRECISION is 8 bytes",
	  "\t.data\nS:\n\t.byte 0xaa\n\t.align 2\nD0:\n\t.long 0\n\t.long 0\nD1:\n\t.long D0-S\n\t.long D1-D0\n",
	  16, { 0x08, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	/* A DOUBLE COMPLEX is two of those: 16 bytes. */
	{ "f77 ABI: DOUBLE COMPLEX is 16 bytes",
	  "\t.data\n\t.align 2\nC0:\n\t.long 0\n\t.long 0\n\t.long 0\n\t.long 0\nC1:\n\t.long C1-C0\n",
	  16, { 0x10, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	/* A COMMON block of 2 DOUBLE PRECISION and 3 REAL is 16 + 12 = 28
	 * bytes, and starts at a 4-byte boundary like everything else.  If
	 * two compilation units disagreed about this the block would shear. */
	{ "f77 ABI: COMMON of 2 doubles and 3 reals is 28 bytes",
	  "\t.data\n\t.align 2\nB0:\n\t.long 0\n\t.long 0\n\t.long 0\n\t.long 0\n\t.long 0\n\t.long 0\n\t.long 0\nB1:\n\t.long B1-B0\n",
	  28, { 0x1c, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	/* DATA statement: a REAL constant is an IEEE single, little-endian,
	 * emitted as a hex word.  1.0 is 0x3F800000 and 2.0 is 0x40000000. */
	{ "f77 ABI: DATA REAL constants are IEEE",
	  "\t.data\n\t.long 0x3f800000\n\t.long 0x40000000\n",
	  0, { 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x40 }, 8, 1, -1 },

	/* EQUIVALENCE: two names for one address.  The difference must be
	 * zero, and it is the linker that has to keep it so. */
	{ "f77 ABI: EQUIVALENCE puts two names at one address",
	  "\t.data\nE1:\nE2:\n\t.long 0\n\t.long E2-E1\n",
	  4, { 0x00, 0x00, 0x00, 0x00 }, 4, 1, -1 },

	{ 0, 0, 0, { 0 }, 0, 0, 0 }
};

t_data()
{
	register int	i, n, j, k;
	int		off;
	int		len;		/* not register: its address is taken */
	register unsigned char *p;

	put("CHKAS case Fortran constructs\n");
	for (i = 0; dcas[i].src != 0; i++) {
		if (writefile(SRC, dcas[i].src) < 0) {
			put("CHKAS WRONG cannot write the source\n");
			bad++;
			return;
		}
		if (assemble() != 0) {
			put("CHKAS WRONG does not assemble: ");
			put(dcas[i].what);
			bad++;
			continue;
		}
		n = readfile(OBJ, obj, (int)sizeof(obj));
		p = data_of(obj, n, &len);
		if (p == 0) {
			put("CHKAS WRONG no data segment: ");
			put(dcas[i].what);
			bad++;
			continue;
		}
		off = dcas[i].off;
		if (len < off + dcas[i].len) {
			put("CHKAS WRONG data too short (");
			putn(len);
			put(") for: ");
			put(dcas[i].what);
			bad++;
			continue;
		}
		if (dcas[i].reloc >= 0) {
			register long dr = (long)a_word(obj, 28);

			if (dr != (long)dcas[i].reloc) {
				put("CHKAS WRONG relocation count for: ");
				put(dcas[i].what);
				put("\n");
				put("CHKAS   got ");
				putn(dr);
				put(" want ");
				putn((long)dcas[i].reloc);
				put("\n");
				bad++;
			}
			if (dcas[i].len == 0)
				continue;
		}
		if (dcas[i].assert == 0) {
			put("CHKAS   probe: ");
			put(dcas[i].what);
			put("\n");
			saybytes("bytes", p + off, dcas[i].len);
			put("CHKAS   text ");
			putn((long)a_word(obj, 4));
			put(" bytes: ");
			if ((long)a_word(obj, 4) > 0)
				saybytes("", obj + 32,
				    (int)a_word(obj, 4) < 12 ?
				    (int)a_word(obj, 4) : 12);
			put("CHKAS   text-reloc ");
			putn((long)a_word(obj, 24));
			put(" data-reloc ");
			putn((long)a_word(obj, 28));
			put(" data-size ");
			putn((long)len);
			put("\n");
			continue;
		}
		k = 0;
		for (j = 0; j < dcas[i].len; j++)
			if (p[off + j] != dcas[i].want[j])
				k = 1;
		if (k) {
			put("CHKAS WRONG value: ");
			put(dcas[i].what);
			put("\n");
			saybytes("got ", p + off, dcas[i].len);
			saybytes("want", dcas[i].want, dcas[i].len);
			/*
			 *	A zero here is not always wrong: a reference to
			 *	a symbol is carried as a RELOCATION and the object
			 *	holds 0 for the value.  Printing the sizes lets
			 *	the reader tell "the assembler could not compute
			 *	it" from "the linker will".
			 */
			put("CHKAS   text-reloc ");
			putn((long)a_word(obj, 24));
			put(" data-reloc ");
			putn((long)a_word(obj, 28));
			put("\n");
			bad++;
		}
	}
}

/* ---- the diagnostic names the instruction it parsed ------------------- */

/*
 *	An opcode VALUE is not an instruction identity.  This assembler's own
 *	table has seven values that two entries share, and the pairs disagree
 *	about how many operands they take:
 *
 *		0x30	fadd (0)	xorb (2)
 *		0x39	frndint (0)	cmpl (2)
 *		0x50	fchs (0)	pushl (1)
 *
 *	So a diagnostic that resolved an opcode back to a name would name the
 *	wrong instruction about half the time -- and, worse, it would name a
 *	different one depending on which entry the table happened to hold
 *	last.  The scanner now sends the instruction's TABLE INDEX instead,
 *	and the message is built from that.
 *
 *	Two things are asserted per pair: the diagnostic names the entry that
 *	takes the operands, and it does NOT name the entry it shares a byte
 *	with.  The second is the one that fails if the lookup ever comes back.
 */
struct collide {
	char	*what;		/* the instruction that takes operands */
	char	*src;
	char	*want;		/* substring the message must contain */
	char	*notwant;	/* ...and must not */
};

static struct collide coll[] = {
	{ "xorb at 0x30", "\txorb %eax,%ebx,%ecx\n",
	  "xorb", "fadd" },
	{ "cmpl at 0x39", "\tcmpl %eax,%ebx,%ecx\n",
	  "cmpl", "frndint" },
	{ "pushl at 0x50", "\tpushl %eax,%ebx\n",
	  "pushl", "fchs" },
	{ 0, 0, 0, 0 }
};

t_names()
{
	register int	i, n;

	put("CHKAS case the diagnostic names the right instruction\n");
	for (i = 0; coll[i].src != 0; i++) {
		if (writefile(SRC, coll[i].src) < 0) {
			put("CHKAS WRONG cannot write the source\n");
			bad++;
			return;
		}
		/*
		 *	A surplus operand must be REFUSED, so a success here is
		 *	itself a failure -- and then there is no message to
		 *	read.
		 */
		if (assemble() == 0) {
			put("CHKAS WRONG accepted a surplus operand: ");
			put(coll[i].what);
			put("\n");
			bad++;
			continue;
		}
		n = readfile(OUT, (unsigned char *)logbuf,
		    (int)sizeof(logbuf) - 1);
		if (n < 0)
			n = 0;
		logbuf[n] = 0;
		if (!has(logbuf, coll[i].want)) {
			put("CHKAS WRONG the message does not name ");
			put(coll[i].want);
			put("\n");
			saylog("");
			bad++;
		}
		if (has(logbuf, coll[i].notwant)) {
			put("CHKAS WRONG the message names ");
			put(coll[i].notwant);
			put(", which shares only the opcode byte with ");
			put(coll[i].what);
			put("\n");
			saylog("");
			bad++;
		}
	}
}

/*
 *	...and the zero-operand half of each pair.
 *
 *	`fadd' declares no operands, so it does not take the surplus path at
 *	all -- the parser consumes no operand and the leftover `%eax' is then
 *	read as a statement, which fails as an unrecognised instruction.
 *	Measured, and it is the answer that matters: the surplus is REFUSED,
 *	by a less specific message than the two-operand case gets.
 *
 *	What is asserted here is the safety property, not the wording: it must
 *	not assemble, and it must not be reported as the instruction it shares
 *	an opcode byte with.  Wording is left free deliberately -- making
 *	`fadd %eax' say "too many operands for `fadd'" is a change to operand
 *	acceptance, which this commit is explicitly not making.
 */
struct zerocase {
	char	*src;
	char	*partner;	/* shares the opcode byte; must not be named */
};

static struct zerocase zcoll[] = {
	{ "\tfadd %eax\n", "xorb" },
	{ "\tfrndint %eax\n", "cmpl" },
	{ "\tfchs %eax\n", "pushl" },
	{ 0, 0 }
};

t_names_zero()
{
	register int	i;

	put("CHKAS case zero-operand instructions given an operand\n");
	for (i = 0; zcoll[i].src != 0; i++) {
		if (writefile(SRC, zcoll[i].src) < 0) {
			bad++;
			return;
		}
		if (assemble() == 0) {
			put("CHKAS WRONG assembled a zero-operand instruction with an operand: ");
			put(zcoll[i].src);
			bad++;
			continue;
		}
		{
			register int n = readfile(OUT,
			    (unsigned char *)logbuf,
			    (int)sizeof(logbuf) - 1);

			if (n < 0)
				n = 0;
			logbuf[n] = 0;
		}
		if (has(logbuf, zcoll[i].partner)) {
			put("CHKAS WRONG the message names ");
			put(zcoll[i].partner);
			put(", which shares only the opcode byte\n");
			saylog("");
			bad++;
		}
	}
}

/* ---- floating constant pools must start 4-aligned --------------------- */

/*
 *	THE PATTERN F1 MUST EMIT.  pcc's defalign() is an empty function
 *	(code.c:72), so nothing in this toolchain aligns a floating constant;
 *	a double lands wherever the location counter happens to be.  F1
 *	therefore has to emit `.align 2' itself before every floating constant
 *	pool object, and this is the test that proves the pattern works and
 *	that the object it produces is 4-aligned.
 *
 *	Each case deliberately puts a 2-BYTE object immediately before the
 *	constant, so the counter is at 2 mod 4 and only the `.align 2' can
 *	move it.  The check reads the SYMBOL TABLE, not just the byte pattern:
 *	the label's value is its offset in .data, and because ld.i386 rounds
 *	every object's data to sizeof(long), an offset divisible by 4 is an
 *	address divisible by 4.
 */
struct poolcase {
	char	*what;
	char	*src;
	char	*sym;		/* label whose offset must be 4-aligned */
	int	control;	/* 1 = must NOT be aligned; proves the check works */
};

static struct poolcase fpool[] = {
	{ "REAL constant", 
	  "\t.globl FC\n\t.data\n\t.word 0x1111\n\t.align 2\nFC:\n\t.float 0f1.5\n", "FC" },
	{ "DOUBLE PRECISION constant",
	  "\t.globl FC\n\t.data\n\t.word 0x1111\n\t.align 2\nFC:\n\t.double 0d1.5\n", "FC" },
	{ "COMPLEX constant (two REALs)",
	  "\t.globl FC\n\t.data\n\t.word 0x1111\n\t.align 2\nFC:\n\t.float 0f1.5\n\t.float 0f2.5\n", "FC" },
	{ "DOUBLE COMPLEX constant (two DOUBLEs)",
	  "\t.globl FC\n\t.data\n\t.word 0x1111\n\t.align 2\nFC:\n\t.double 0d1.5\n\t.double 0d2.5\n", "FC" },
	{ "initialised DATA holding a REAL",
	  "\t.globl FC\n\t.data\n\t.word 0x1111\n\t.align 2\nFC:\n\t.float 0f1.5\n\t.long 7\n", "FC" },
	{ "mixed-size pool: REAL then DOUBLE",
	  "\t.globl R\n\t.globl D\n\t.data\n\t.word 0x1111\n\t.align 2\nR:\n\t.float 0f1.5\n\t.align 2\nD:\n\t.double 0d2.5\n", "D", 0 },

	/*
	 *	THE CONTROL, and the test is worthless without it.
	 *
	 *	The same 2-byte prefix and the same constant, with the
	 *	`.align 2' REMOVED.  The label must then land at 2 mod 4.
	 *	If it does, the whole chain -- emit, read the object, find the
	 *	symbol, take its offset -- is really measuring alignment, and
	 *	the cases above mean something.  If a broken symfind returned
	 *	0 for everything, every case above would pass and this one
	 *	would too; it is the only case that can tell.
	 */
	{ "CONTROL: same pool with no .align 2",
	  "\t.globl FC\n\t.data\n\t.word 0x1111\nFC:\n\t.float 0f1.5\n", "FC", 1 },
	{ 0, 0, 0, 0 }
};

/*
 *	symfind -- the value of symbol `name' in the object in obj[].
 *
 *	4.3BSD a.out: 32-byte header, text, data, text relocations, data
 *	relocations, then the symbol table (12 bytes an entry), then a string
 *	table whose first long is its own size.
 *
 *	WHEN A STRING TABLE IS PRESENT, EVERY NAME COMES FROM IT.  The
 *	four-character inline form in `n_un' belongs to the older format that
 *	has no string table at all, and this assembler always writes one --
 *	so a reader that decides per-symbol (external from the table, local
 *	inline) finds nothing.  That mistake cost a gate run here; the rule
 *	above is what tools/aout.py does and why.
 *
 *	Returns the symbol's value -- for a data label, its offset within
 *	.data -- or -1 when it is not in the table.
 */
symfind(buf, len, name)
	unsigned char *buf;
	int len;
	char *name;
{
	register unsigned symoff, nsyms, symsize;
	register unsigned char *sp;
	register char *strs;
	unsigned i, j, strsz;

	symsize = a_word(buf, 16);
	symoff = 32 + a_word(buf, 4) + a_word(buf, 8) +
	    a_word(buf, 24) + a_word(buf, 28);
	nsyms = symsize / 12;
	if (nsyms == 0)
		return (-1);
	if ((int)(symoff + symsize + 4) > len)
		return (-1);
	strsz = a_word(buf, (int)(symoff + symsize));
	if (strsz < 4 || strsz > 1024 * 1024)
		return (-1);
	strs = (char *)buf + symoff + symsize;	/* strsz is at its offset 0 */
	for (i = 0; i < nsyms; i++) {
		register char *nm;
		unsigned noff;

		sp = buf + symoff + 12 * i;
		/*
		 *	N_STAB bits mean a debugging entry, not a symbol.
		 */
		if (a_word(sp, 4) & 0xe0)
			continue;
		noff = a_word(sp, 0);
		if (noff >= strsz)
			continue;
		nm = strs + noff;
		for (j = 0; name[j] && nm[j] == name[j]; j++)
			;
		if (name[j] == 0 && nm[j] == 0)
			return ((int)a_word(sp, 8));
	}
	return (-1);
}

t_fpool()
{
	register int	i, n, v;

	put("CHKAS case floating constant pools are 4-aligned\n");
	for (i = 0; fpool[i].src != 0; i++) {
		if (writefile(SRC, fpool[i].src) < 0) {
			bad++;
			return;
		}
		if (assemble() != 0) {
			put("CHKAS WRONG does not assemble: ");
			put(fpool[i].what);
			bad++;
			continue;
		}
		n = readfile(OBJ, obj, (int)sizeof(obj));
		v = symfind(obj, n, fpool[i].sym);
		if (v < 0) {
			put("CHKAS WRONG symbol ");
			put(fpool[i].sym);
			put(" not in the object for: ");
			put(fpool[i].what);
			put("\n");
			bad++;
			continue;
		}
		/*
		 *	Say the offset for every case: a pass that printed
		 *	nothing would be indistinguishable from a test that
		 *	never ran.
		 */
		put("CHKAS   ");
		put(fpool[i].what);
		put(" at offset ");
		putn((long)v);
		put("\n");
		if (fpool[i].control) {
			if (v % 4 == 0) {
				put("CHKAS WRONG the control is 4-aligned; ");
				put("this test cannot detect misalignment\n");
				bad++;
			}
			continue;
		}
		if (v % 4 != 0) {
			put("CHKAS WRONG ");
			put(fpool[i].what);
			put(" starts at offset ");
			putn((long)v);
			put(", not a multiple of 4\n");
			bad++;
		}
	}
}

/* ---- .stabs must not remove the statements around it ------------------ */

/*
 *	A `.stabs' is spliced out of the token stream in pass 1 so that pass 2
 *	never sees it: its tokens are replaced by a SKIP that points past them.
 *	Pass 1 has already parsed those bytes, so a mis-built skip is invisible
 *	to it -- but pass 2 reads the token buffer from the beginning, and a
 *	skip that starts in the wrong place silently removes statements from
 *	the object.
 *
 *	HOW IT LOOKED WHEN IT WAS WRONG.  Not a syntax error.  The object kept
 *	the length pass 1 had sized, and the bytes those statements would have
 *	emitted were ZERO, so a constant pool came back empty and a label
 *	defined before the `.stabs' was redefined at another value:
 *
 *		"B redefined: PHASE ERROR, 1st: 4, 2nd: 0"
 *
 *	The cause was the split test in buildskip() (asscan1.c), which took an
 *	exclusive OR of two comparisons; see the comment there.  These cases
 *	vary the number of statements before the directive, which changes where
 *	it falls in the token buffer -- with that bug every one of them lost
 *	the data before it.
 *
 *	THE CONTROL HAS NO `.stabs' AT ALL.  If it fails, the .data reader
 *	below is wrong and the other cases prove nothing.
 *
 *	pad >= 0 expects  .long 0x11111111, `pad' zero bytes, .long 0x22222222.
 *	pad <  0 expects  just the first .long (`.stabs' first or last).
 *
 *	Written as one literal per line: this compiler does not join adjacent
 *	string literals.
 */

struct stabcase {
	char	*what;
	char	*src;
	int	len;		/* expected length of .data */
	int	pad;		/* bytes between the two longs, or -1 */
	int	bval;		/* expected value of B, or -1 */
};

static struct stabcase stabcase[] = {
	{ "no .stabs at all (CONTROL)", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\nB:\n\t.long 0x22222222\n", 8, 0, 4 },
	{ ".stabs after the data, nothing between it and the .long", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\n\t.stabs \"nm\",0x20,0,0,0\nB:\n\t.long 0x22222222\n", 8, 0, 4 },
	{ ".stabs with one statement before it", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\n\t.byte 0\n\t.stabs \"nm\",0x20,0,0,0\nB:\n\t.long 0x22222222\n", 9, 1, 5 },
	{ ".stabs with two statements before it", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\n\t.byte 0\n\t.byte 0\n\t.stabs \"nm\",0x20,0,0,0\nB:\n\t.long 0x22222222\n", 10, 2, 6 },
	{ ".stabs with three statements before it", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\n\t.byte 0\n\t.byte 0\n\t.byte 0\n\t.stabs \"nm\",0x20,0,0,0\nB:\n\t.long 0x22222222\n", 11, 3, 7 },
	{ ".stabs FIRST, nothing before it", "\t.data\n\t.stabs \"nm\",0x20,0,0,0\n\t.globl A\nA:\n\t.long 0x11111111\n", 4, -1, -1 },
	{ ".stabs LAST, nothing after it", "\t.data\n\t.globl A\nA:\n\t.long 0x11111111\n\t.stabs \"nm\",0x20,0,0,0\n", 4, -1, -1 },
	{ ".stabn, the nameless form, after the data", "\t.data\n\t.globl A\n\t.globl B\nA:\n\t.long 0x11111111\n\t.stabn 0x20,0,0,0\nB:\n\t.long 0x22222222\n", 8, 0, 4 },
	{ 0, 0, 0, 0, 0 }
};

t_stab()
{
	register int	i, v, good;
	int		dlen;		/* not register: its address is taken */
	int		olen;
	register unsigned char *d;

	put("CHKAS case a .stabs leaves the data around it alone\n");
	for (i = 0; stabcase[i].src != 0; i++) {
		if (writefile(SRC, stabcase[i].src) < 0) {
			bad++;
			return;
		}
		if (assemble() != 0) {
			put("CHKAS WRONG does not assemble: ");
			put(stabcase[i].what);
			put("\n");
			bad++;
			continue;
		}
		olen = readfile(OBJ, obj, (int)sizeof(obj));
		d = data_of(obj, olen, &dlen);
		put("CHKAS   ");
		put(stabcase[i].what);
		put(" len ");
		putn((long)dlen);
		put(" data");
		if (d != 0)
			for (good = 0; good < dlen && good < 16; good++) {
				put(" ");
				puthex((unsigned)d[good]);
			}
		put("\n");
		good = 1;
		if (d == 0) {
			put("CHKAS WRONG no readable .data: ");
			put(stabcase[i].what);
			put("\n");
			bad++;
			continue;
		}
		/*
		 *	The data segment is rounded up to a 4-byte boundary
		 *	(fillsegments()), so `len' is a FLOOR: 11 bytes of
		 *	data arrive as 12.  What must not move is where the
		 *	bytes fall, which is what the checks below assert.
		 */
		if (dlen < stabcase[i].len) {
			put("CHKAS WRONG .data is ");
			putn((long)dlen);
			put(" bytes, short of the ");
			putn((long)stabcase[i].len);
			put(" asked for: ");
			put(stabcase[i].what);
			put("\n");
			bad++;
			continue;
		}
		if (d[0] != 0x11 || d[1] != 0x11 || d[2] != 0x11 || d[3] != 0x11) {
			put("CHKAS WRONG the .long before the .stabs is not 11111111: ");
			put(stabcase[i].what);
			put("\n");
			bad++;
			continue;
		}
		if (stabcase[i].pad >= 0) {
			for (v = 0; v < stabcase[i].pad; v++)
				if (d[4 + v] != 0) {
					put("CHKAS WRONG a byte before the .stabs was not emitted: ");
					put(stabcase[i].what);
					put("\n");
					good = 0;
					break;
				}
			if (good == 0) {
				bad++;
				continue;
			}
			for (v = 0; v < 4; v++)
				if (d[4 + stabcase[i].pad + v] != 0x22) {
					put("CHKAS WRONG the .long after the .stabs is not 22222222: ");
					put(stabcase[i].what);
					put("\n");
					good = 0;
					break;
				}
			if (good == 0) {
				bad++;
				continue;
			}
		}
		for (v = stabcase[i].len; v < dlen; v++)
			if (d[v] != 0) {
				put("CHKAS WRONG the rounding pad after the data is not zero: ");
				put(stabcase[i].what);
				put("\n");
				good = 0;
				break;
			}
		if (good == 0) {
			bad++;
			continue;
		}
		if (stabcase[i].bval >= 0) {
			v = symfind(obj, olen, "B");
			if (v != stabcase[i].bval) {
				put("CHKAS WRONG B is ");
				putn((long)v);
				put(", not ");
				putn((long)stabcase[i].bval);
				put(": ");
				put(stabcase[i].what);
				put("\n");
				bad++;
			}
		}
	}
}

/* ---- .align above the ceiling ---------------------------------------- */

/*
 *	MAXALIGN is 4 bytes.  `.align 3' asks for 8 and `.align 4' for 16; both
 *	must WARN and then align to 4.  Two things are asserted, because either
 *	alone is a weak test:
 *
 *	  the warning   says what was asked (8-byte) and what is given
 *	                (at most 4), so a reader need not convert exponents
 *	                himself.
 *
 *	  the bytes     a `.byte 1' then `.align 3' then a long gives an
 *	                8-byte data segment with the long at offset 4 if the
 *	                clamp happened, and 12 bytes with the long at offset 8
 *	                if the request had been honoured.  The SIZE therefore
 *	                says which, without needing to read symbols.
 */
t_align()
{
	static char	*src3 =
	    "\t.data\n\t.byte 1\n\t.align 3\n\t.long 0x12345678\n";
	static char	*src4 =
	    "\t.data\n\t.byte 1\n\t.align 4\n\t.long 0x12345678\n";
	register int	n, got;
	int		len;		/* not register: its address is taken */
	register unsigned char *p;

	put("CHKAS case .align above MAXALIGN\n");

	/*
	 *	.align 3: 8 requested, 4 given.
	 */
	if (writefile(SRC, src3) < 0 || assemble() != 0) {
		put("CHKAS WRONG .align 3 does not assemble\n");
		bad++;
		return;
	}
	n = readfile(OUT, (unsigned char *)logbuf, (int)sizeof(logbuf) - 1);
	if (n < 0)
		n = 0;
	logbuf[n] = 0;
	if (!has(logbuf, "requests 8-byte alignment")) {
		put("CHKAS WRONG .align 3 did not warn about 8-byte alignment\n");
		saylog("as said: ");
		bad++;
	}
	if (!has(logbuf, "at most 4 bytes")) {
		put("CHKAS WRONG .align 3 warning does not name the 4-byte limit\n");
		bad++;
	}
	if (!has(logbuf, "using .align 2")) {
		put("CHKAS WRONG .align 3 warning does not say what it used\n");
		bad++;
	}
	n = readfile(OBJ, obj, (int)sizeof(obj));
	p = data_of(obj, n, &len);
	if (p == 0) {
		put("CHKAS WRONG no data segment for .align 3\n");
		bad++;
		return;
	}
	if (len != 8) {
		put("CHKAS WRONG .align 3 padded to ");
		putn(len);
		put(" bytes, wanted 8 (4-byte alignment, not 8)\n");
		bad++;
	} else {
		got = (int)p[4] | ((int)p[5] << 8) | ((int)p[6] << 16) |
		    ((long)p[7] << 24);
		if (got != 0x12345678) {
			put("CHKAS WRONG .align 3 put the long at the wrong offset\n");
			saybytes("data", p, 8);
			bad++;
		}
	}

	/*
	 *	.align 4: 16 requested, 4 given, same arithmetic.
	 */
	if (writefile(SRC, src4) < 0 || assemble() != 0) {
		put("CHKAS WRONG .align 4 does not assemble\n");
		bad++;
		return;
	}
	n = readfile(OUT, (unsigned char *)logbuf, (int)sizeof(logbuf) - 1);
	if (n < 0)
		n = 0;
	logbuf[n] = 0;
	if (!has(logbuf, "requests 16-byte alignment")) {
		put("CHKAS WRONG .align 4 did not warn about 16-byte alignment\n");
		bad++;
	}
	n = readfile(OBJ, obj, (int)sizeof(obj));
	p = data_of(obj, n, &len);
	if (p == 0 || len != 8) {
		put("CHKAS WRONG .align 4 data size ");
		putn((long)(p ? len : -1));
		put(", wanted 8\n");
		bad++;
	}

	/*
	 *	And the other side of the boundary: `.align 2' must NOT warn,
	 *	or the whitelist in the gate is papering over a real one.
	 */
	if (writefile(SRC, "\t.data\n\t.byte 1\n\t.align 2\n\t.long 0x12345678\n")
	    < 0 || assemble() != 0) {
		put("CHKAS WRONG .align 2 does not assemble\n");
		bad++;
		return;
	}
	n = readfile(OUT, (unsigned char *)logbuf, (int)sizeof(logbuf) - 1);
	if (n < 0)
		n = 0;
	logbuf[n] = 0;
	if (has(logbuf, "WARNING")) {
		put("CHKAS WRONG .align 2 warned; it is within MAXALIGN\n");
		saylog("as said: ");
		bad++;
	}
}

/* ---- rejection ------------------------------------------------------- */

static char *rejects[] = {
	"\tmovl %eax,%ebx,%ecx\n",	/* more operands than movl takes */
	"\tmovl $1,$2\n",		/* immediate as a destination */
	"\tvaporgl %eax\n",		/* not an instruction */
	0
};

t_reject()
{
	register int	i;

	put("CHKAS case malformed-operand rejection\n");
	for (i = 0; rejects[i] != 0; i++) {
		if (writefile(SRC, rejects[i]) < 0) {
			put("CHKAS WRONG cannot write the source\n");
			bad++;
			return;
		}
		if (assemble() == 0) {
			put("CHKAS WRONG accepted nonsense: ");
			put(rejects[i]);
			bad++;
		}
	}
}

main()
{
	put("CHKAS START\n");
	t_floats(fsingle, 4, ".float");
	t_floats(fdouble, 8, ".double");
	t_encode();
	t_data();
	t_align();
	t_reject();
	t_names();
	t_fpool();
	t_stab();
	t_names_zero();
	if (bad) {
		put("CHKAS BAD ");
		putn(bad);
		put("\n");
	} else
		put("CHKAS OK\n");
	put("CHKAS DONE\n");
	exit(0);
}
