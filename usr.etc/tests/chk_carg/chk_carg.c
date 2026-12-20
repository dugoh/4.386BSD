/* `(unsigned char)constant' passed as an argument, and next to it the
   shapes that must keep working.  echo's putchar(' ') is the failing one. */
int g();
int h1() { return g((unsigned char)' '); }
int h2() { return g((unsigned char)32); }
int h3() { char c; c = ' '; return g((unsigned char)c); }
int h4() { return g(32); }
