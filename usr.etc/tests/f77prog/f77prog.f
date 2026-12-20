      PROGRAM F77PROG
      INTEGER N
      N = 0
      N = N + 41
      N = N + 1
      IF (N .NE. 42) STOP 'F77PROG WRONG'
      STOP 'F77PROG DONE'
      END
