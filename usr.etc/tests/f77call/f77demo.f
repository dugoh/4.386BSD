      SUBROUTINE F77ADD(X, Y, Z)
      REAL X, Y, Z
      Z = X + Y
      RETURN
      END
      SUBROUTINE F77LOC(N, OUT)
      INTEGER N, OUT
      INTEGER K, M
      K = N
      M = K * 3
      OUT = M + 1
      RETURN
      END
      SUBROUTINE F77CHAIN(N, OUT)
      INTEGER N, OUT
      INTEGER M
      M = N
      CALL F77LOC(M, OUT)
      RETURN
      END
