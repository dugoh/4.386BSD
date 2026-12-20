C     F77IO -- formatted output and input, the first exercise of libI77.
C
C     Every record starts with the same tag, so the host can pick it out
C     of a console that also carries kernel output, and every field is
C     narrow, so a wrong edit descriptor, width or rounding changes the
C     CHARACTERS and not merely the meaning.
C
C     The VAX oracle compiles and runs this same file: the expected text
C     is the oracle's own output, not a recollection of the standard.
C
      PROGRAM F77IO
      INTEGER I, J, K, M
      REAL X, Y, Z
      DOUBLE PRECISION D
      CHARACTER*8 S
      CHARACTER*20 BUF

      I = 42
      J = 7
      X = 3.25
      Y = -0.5
      D = 1.0D0 / 3.0D0
      S = 'ABC'

C     I and A, with a literal prefix.
      WRITE(6,10) I, S
   10 FORMAT('F77IO int ',I4,1X,'str [',A,']')

C     F with different widths, so zero padding and rounding both show.
      WRITE(6,20) X, Y
   20 FORMAT('F77IO real ',F8.3,1X,F6.2,1X,F5.0)

C     D and E: the two forms that need the most significant digits.
      WRITE(6,30) D, D
   30 FORMAT('F77IO dbl ',D23.16,1X,E12.4)

C     A repetition count over integer fields.
      WRITE(6,40) J, J, J
   40 FORMAT('F77IO rep ',3I3)

C     1X and a repeat count on the blank.
      WRITE(6,50) I
   50 FORMAT('F77IO x ',3X,I2)

C An internal READ: parse a record already in memory, then re-emit it
C     through a different format.  This is the round trip -- if the READ
C     side disagreed about a field width the numbers below would not be
C     the ones written above.
      BUF = '  123  4.5'
      READ(BUF,60) K, Z
   60 FORMAT(I5,F5.1)
      WRITE(6,70) K, Z
   70 FORMAT('F77IO read ',I4,1X,F5.1)

      STOP 'F77IO DONE'
      END
