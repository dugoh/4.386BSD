/* A byte operation whose operands are both in memory.  x86 cannot encode
   one, and this compiler emitted "orb -13(%ebp),-14(%ebp)" for the shell's
   `q |= c' in trim(). */
char ga, gb;
int f1() { ga |= gb; return ga; }
int f2() { register char q, c; q = 1; c = 2; q |= c; return q; }
int f3() { char a[4]; register int i; for (i = 0; i < 4; i++) a[i] |= gb; return a[0]; }
