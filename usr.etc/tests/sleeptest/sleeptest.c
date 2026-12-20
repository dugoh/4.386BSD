/*
 * sleeptest -- where does sleep(3) hang?
 *
 *	One program, one question, four cases, in the order that isolates the
 *	cause.  Each case prints before and after, so a hang names itself.
 *
 *	1  the parent sleeps		-- the baseline that already worked
 *	2  a forked child sleeps	-- the reported failure
 *	3  the child, after exec'ing nothing but re-entering through fork
 *	4  a child that polls the clock without sleeping
 */
extern	int fork();
extern	int wait();
extern	int wait3();
extern	int exit();
extern	int write();
extern	int sleep();
extern	int gettimeofday();
extern	int pipe();
extern	int read();
extern	int dup2();

#define	WNOHANG		1

struct timeval { long tv_sec, tv_usec; };

put(s)
	char *s;
{
	register int n;

	for (n = 0; s[n]; n++)
		;
	(void) write(1, s, n);
}

putn(v)
	int v;
{
	char b[12];
	register int i = 0, neg = 0;

	if (v < 0) {
		neg = 1;
		v = -v;
	}
	do {
		b[i++] = '0' + v % 10;
		v /= 10;
	} while (v);
	if (neg)
		b[i++] = '-';
	while (i--)
		(void) write(1, &b[i], 1);
}

int
main()
{
	int pid, st, i;
	struct timeval tv0, tv;
	long started, now;
	double d;

	put("SLEEPTEST START\n");

	for (;;) {
		int d = 0;

		if (wait3(&d, WNOHANG, 0) <= 0)
			break;
	}

	/* 1 -- the parent, which is known to work */
	put("SLEEPTEST PARENT-BEFORE\n");
	(void)sleep(1);
	put("SLEEPTEST PARENT-AFTER\n");

	/* 2 -- parent and child sleeping AT THE SAME TIME */
	put("SLEEPTEST CONCURRENT-START\n");
	pid = fork();
	if (pid == 0) {
		put("SLEEPTEST C2-BEFORE\n");
		(void)sleep(1);
		put("SLEEPTEST C2-AFTER\n");
		exit(0);
	}
	put("SLEEPTEST P2-BEFORE\n");
	(void)sleep(1);
	put("SLEEPTEST P2-AFTER\n");
	st = 0;
	(void)wait(&st);
	put("SLEEPTEST C2-STATUS ");
	putn(st);
	put("\n");

	/* 3 -- the child does FLOAT WORK, then both sleep at once */
	put("SLEEPTEST FLOAT-START\n");
	pid = fork();
	if (pid == 0) {
		d = 1.0;
		for (i = 0; i < 20; i++)
			d = d / 3.0 + 1.0;
		put("SLEEPTEST C3-BEFORE\n");
		(void)sleep(1);
		put("SLEEPTEST C3-AFTER\n");
		exit(0);
	}
	d = 2.0;
	for (i = 0; i < 20; i++)
		d = d / 3.0 + 1.0;
	put("SLEEPTEST P3-BEFORE\n");
	(void)sleep(1);
	put("SLEEPTEST P3-AFTER\n");
	st = 0;
	(void)wait(&st);
	put("SLEEPTEST C3-STATUS ");
	putn(st);
	put("\n");

	/* 4 -- a child that polls the clock, no sleep */
	pid = fork();
	if (pid == 0) {
		(void)gettimeofday(&tv0, (struct timeval *)0);
		started = tv0.tv_sec;
		for (i = 0; i < 100000; i++) {
			(void)gettimeofday(&tv, (struct timeval *)0);
			now = tv.tv_sec;
			if (now > started)
				break;
		}
		put("SLEEPTEST CHILD-POLLED ");
		putn(i);
		put("\n");
		exit(0);
	}
	st = 0;
	(void)wait(&st);
	put("SLEEPTEST POLL-STATUS ");
	putn(st);
	put("\n");

	put("SLEEPTEST DONE\n");
	exit(0);
}
