/*
 * idxprobe.c -- the two shapes that differ, side by side.
 *
 * `char *names[5]; names[k][0]' miscompiles to a read of the POINTER's own
 * bytes, while the same expression through a `char **pp' is correct.  This
 * file contains both, and nothing else, so the generated assembly can be
 * read side by side without hunting for it in 2000 lines.
 *
 * Compiled by the same ccom the port uses, on the VAX, and the .s kept on
 * the host -- so the question "what does the compiler emit" is answered by
 * reading assembly, not by inferring from a wrong runtime value.
 */

extern	char *names[5];
extern	char **pnames;
extern	int *ints[3];
extern	int **pints;

/*
 * The declared-array form.  The failure.
 */
viaarray(k)
	register int k;
{
	return (names[k][0]);
}

/*
 * The same thing through a pointer variable, pointing at the same array.
 * The control: this one is correct.
 */
viapointer(k)
	register int k;
{
	return (pnames[k][0]);
}

/*
 * The same distinction for int *, so the answer does not depend on the
 * element being a byte.
 */
intarray(k)
	register int k;
{
	return (*ints[k]);
}

intpointer(k)
	register int k;
{
	return (*pints[k]);
}

/*
 * And the two halves separately, to say which one loses the indirection:
 * the address of the element, then the byte through it.
 */
char	*
addrofarray(k)
	register int k;
{
	return (names[k]);
}

char
througharray(k)
	register int k;
{
	register char *q;

	q = names[k];
	return (*q);
}
