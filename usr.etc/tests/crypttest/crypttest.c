/*
 * crypttest -- does libc's crypt() produce DES crypt()?
 *
 *	login, passwd, su and getpass all rest on crypt(3), and a wrong
 *	crypt is not a wrong answer a user can notice: it either refuses a
 *	correct password or accepts one.  So it is checked against values
 *	that come from somewhere other than this tree.
 *
 *	The reference is the host's own crypt(3), which is the same
 *	traditional DES algorithm:
 *
 *		perl -e 'print crypt("password","sa")'   ->  sa3tHJ3/KuYvI
 *
 *	Those four pairs were produced that way and are written here
 *	literally.  A port of the DES tables that transposed one entry would
 *	still round-trip with itself -- crypt(crypt(x)) proves nothing --
 *	so the comparison has to be against an outside implementation.
 *
 *	getpass() is only linked here, not exercised: it reads a line from
 *	/dev/tty with echo off, and this program runs as init with nothing
 *	at the keyboard.  The build stage proves it links, which is what
 *	login and passwd need from it; its behaviour is checked when a
 *	getty/login path exists to type at.
 */

#include <stdio.h>

extern	char *crypt();

/*
 * Password, salt, expected.  The expected values are from the host's
 * crypt(3), not from this implementation.
 */
struct vec {
	char *pw;
	char *salt;
	char *want;
};

static struct vec vecs[] = {
	{ "password", "sa", "sa3tHJ3/KuYvI" },
	{ "abc",      "12", "12BWKETBcM70Q" },
	{ "x",        "yy", "yyp8hX9t85B6." },
	{ "",         "xx", "xx95eIq3U1EUg" },
	{ (char *)0,  (char *)0,  (char *)0 },
};

main()
{
	register struct vec *v;
	register int bad;
	char *got;

	printf("CRYPTTEST START\n");

	bad = 0;
	for (v = vecs; v->pw != (char *)0; v++) {
		got = crypt(v->pw, v->salt);
		printf("CRYPTTEST %s %s -> %s\n", v->salt, v->pw, got);
		if (got == (char *)0) {
			printf("CRYPTTEST FAIL crypt returned NULL\n");
			bad++;
			continue;
		}
		if (got[0] != v->salt[0] || got[1] != v->salt[1]) {
			printf("CRYPTTEST FAIL salt not echoed\n");
			bad++;
			continue;
		}
		if (strcmp(got, v->want) != 0) {
			printf("CRYPTTEST FAIL want %s\n", v->want);
			bad++;
		}
	}

	/*
	 * The same call twice must give the same answer: crypt keeps
	 * state in the E table as well as block, and a version that did
	 * not reset it would pass one call and fail the next.
	 */
	got = crypt("password", "sa");
	if (strcmp(got, "sa3tHJ3/KuYvI") != 0) {
		printf("CRYPTTEST FAIL second call differs: %s\n", got);
		bad++;
	}

	/*
	 * And the result is 13 characters, which is the 2-character salt
	 * plus the 11 the 64-bit block encodes.
	 */
	if (strlen(got) != 13) {
		printf("CRYPTTEST FAIL length %d\n", (int)strlen(got));
		bad++;
	}

	if (bad) {
		printf("CRYPTTEST FAIL %d bad\n", bad);
		printf("CRYPTTEST DONE\n");
		exit(1);
	}
	printf("CRYPTTEST OK\n");
	printf("CRYPTTEST DONE\n");
	exit(0);
}
