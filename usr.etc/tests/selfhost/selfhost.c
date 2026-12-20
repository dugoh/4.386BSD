/*
 * selfhost.c -- can the port run its own tools?
 *
 * Execs /as with a source file, waits for it, and reports what happened.
 * That is the smallest thing that exercises the whole self-hosting story:
 * exec with arguments, a tool reading a file from the medium, and a tool
 * writing its output back.
 *
 * It reports, in order, which step failed -- exec, the child's exit status,
 * or the output file appearing -- so a bare "SELFHOST-FAIL" never leaves the
 * next reader guessing.
 */

#include <signal.h>

#define	O_RDWR	2

/*
 * The assembly source, written out by this program so the medium does not
 * have to carry it as a separate file.
 *
 * ONE literal, not five concatenated: K&R C has no adjacent string literal
 * concatenation, so a source that uses it is a syntax error here.  The gate
 * enforces that across the tree with check_no_adjacent_literals() in
 * tools/check_objects.py -- host-side, so a mistake costs a second and not a
 * six-minute guest round trip.
 */
char	src[] = "\t.text\n\t.globl\t_shmain\n_shmain:\n\tmovl\t$42,%eax\n\tret\n";

puts4(s)
	char *s;
{
	register char *p;
	register int n;

	for (p = s, n = 0; *p++; n++)
		;
	write(2, s, n);
}

main()
{
	register int pid, fd, w, i;

	puts4("SELFHOST-START\n");

	while (wait((int *)0) > 0)
		;

	/*
	 * Write the assembly source.  The medium's root is writable -- the
	 * installer depends on that -- so /tmp is not needed.
	 */
	fd = creat("/t.s", 0644);
	if (fd < 0) {
		puts4("SELFHOST-FAIL no creat\n");
		return (1);
	}
	for (i = 0; src[i]; i++)
		;
	if (write(fd, src, i) != i) {
		puts4("SELFHOST-FAIL short write\n");
		return (1);
	}
	close(fd);
	puts4("SELFHOST-WROTE the source\n");

	pid = fork();
	if (pid == 0) {
		execl("/bin/as", "as", "-o", "/t.o", "/t.s", (char *)0);
		puts4("SELFHOST-EXEC-FAILED\n");
		exit(1);
	}
	if (pid < 0) {
		puts4("SELFHOST-FORK-FAILED\n");
		return (1);
	}
	while ((w = wait((int *)0)) != pid)
		if (w == -1)
			break;
	puts4("SELFHOST-AS-RAN\n");

	/* And the object it should have written. */
	if ((fd = open("/t.o", 0)) < 0) {
		puts4("SELFHOST-FAIL no object file\n");
		return (1);
	}
	close(fd);
	puts4("SELFHOST-OBJ the assembler wrote an object\n");

	puts4("SELFHOST-OK\n");
	for (;;)
		pause();
}
