C     LDIO -- list-directed output, which nothing in this port has run.
C
C     Every Fortran test before F6 wrote FORMATTED records, and the one
C     thing they had in common is that the compiler emitted a format
C     block.  A list-directed WRITE is a different code path end to end:
C     the compiler passes a type and a length to do_lio instead of a
C     block, and libI77 decides the format itself.
C
C     So this answers a question the port has never asked: does
C     list-directed output work at all?  Built with the VAX-built passes
C     and the hand link -- the recipe every earlier test used -- a
C     failure here is libI77 or the runtime, and not the driver.
C
C     Record one is a string and record two a real: a string goes
C     straight through, a number has to be converted, and those are two
C     different amounts of libI77.
      PROGRAM LDIO
      REAL X
      INTEGER K

      K = 7
      X = 2.5
      WRITE(6,*) 'LDIO-A str'
      WRITE(6,*) X, K
      STOP 'LDIO DONE'
      END
