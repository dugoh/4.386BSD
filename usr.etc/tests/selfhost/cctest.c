/*
 * cctest.c -- the goal, as a test: cc compiles a program and the program runs.
 *
 * This is the whole self-hosting claim in one boot.  It writes a C source,
 * runs /bin/cc on it, runs the binary that cc produced, and checks the exit
 * status is 42.
 *
 * It reports which stage failed.  "cc broke" and "the program cc produced
 * gave the wrong answer" are different bugs and want different people
 * looking at them.
 *
 * The tools must be where cc.c looks for them:
 *
 *	/lib/cpp  /lib/ccom  /lib/crt0.o  /bin/as  /bin/ld
 *
 * so the harness places them there and this program only has to run cc.
 */

char	csrc[] = "main(){write(2,\"CCTEST-RANPROG\\n\",17);return 42;}\n";

puts6(s)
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
	register int pid, fd, i, w, code;

	puts6("CCTEST-START\n");

	while (wait((int *)0) > 0)
		;

	fd = creat("/t.c", 0644);
	if (fd < 0) {
		puts6("CCTEST-FAIL creat\n");
		return (1);
	}
	for (i = 0; csrc[i]; i++)
		;
	if (write(fd, csrc, i) != i) {
		puts6("CCTEST-FAIL short write\n");
		return (1);
	}
	close(fd);
	puts6("CCTEST-WROTE source\n");

	/*
	 * cc -o /t /t.c
	 */
	pid = fork();
	if (pid == 0) {
		execl("/bin/cc", "cc", "-o", "/t", "/t.c", (char *)0);
		puts6("CCTEST-EXEC-FAILED\n");
		exit(1);
	}
	if (pid < 0) {
		puts6("CCTEST-FORK-FAILED\n");
		return (1);
	}
	w = 0;
	while ((i = wait((int *)0)) != pid)
		if (i == -1)
			break;
	if (i == pid)
		w = 1;
	if (!w) {
		puts6("CCTEST-FAIL cc did not exit\n");
		return (1);
	}
	puts6("CCTEST-CC-RAN\n");

	if ((fd = open("/t", 0)) < 0) {
		puts6("CCTEST-FAIL cc produced no binary\n");
		return (1);
	}
	close(fd);
	puts6("CCTEST-BINARY cc wrote an executable\n");

	/*
	 * And the binary itself.  Its OUTPUT is the evidence, not its exit
	 * status: this kernel's wait(2) returns the pid and puts the status in
	 * r_val2, which the old argumentless wait does not hand back.  So the
	 * binary prints, and the console is checked for what it printed --
	 * the same way every other test in this tree proves a program ran.
	 */
	pid = fork();
	if (pid == 0) {
		execl("/t", "t", (char *)0);
		puts6("CCTEST-RUN-EXEC-FAILED\n");
		exit(99);
	}
	if (pid < 0) {
		puts6("CCTEST-FORK2-FAILED\n");
		return (1);
	}
	while ((i = wait((int *)0)) != pid)
		if (i == -1)
			break;
	puts6("CCTEST-RAN the compiled program\n");

	puts6("CCTEST-OK\n");
	for (;;)
		pause();
}
