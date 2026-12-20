      SUBROUTINE CMPI(A, B, M)
      INTEGER A, B, M
      M = 0
      IF (A .LT. B) M = M + 1
      IF (A .LE. B) M = M + 2
      IF (A .EQ. B) M = M + 4
      IF (A .NE. B) M = M + 8
      IF (A .GT. B) M = M + 16
      IF (A .GE. B) M = M + 32
      RETURN
      END
      SUBROUTINE CMPR(A, B, M)
      REAL A, B
      INTEGER M
      M = 0
      IF (A .LT. B) M = M + 1
      IF (A .LE. B) M = M + 2
      IF (A .EQ. B) M = M + 4
      IF (A .NE. B) M = M + 8
      IF (A .GT. B) M = M + 16
      IF (A .GE. B) M = M + 32
      RETURN
      END
      SUBROUTINE CMPD(A, B, M)
      DOUBLE PRECISION A, B
      INTEGER M
      M = 0
      IF (A .LT. B) M = M + 1
      IF (A .LE. B) M = M + 2
      IF (A .EQ. B) M = M + 4
      IF (A .NE. B) M = M + 8
      IF (A .GT. B) M = M + 16
      IF (A .GE. B) M = M + 32
      RETURN
      END
      SUBROUTINE CMPM1(A, B, M)
      REAL A
      DOUBLE PRECISION B
      INTEGER M
      M = 0
      IF (A .LT. B) M = M + 1
      IF (A .LE. B) M = M + 2
      IF (A .EQ. B) M = M + 4
      IF (A .NE. B) M = M + 8
      IF (A .GT. B) M = M + 16
      IF (A .GE. B) M = M + 32
      RETURN
      END
      SUBROUTINE CMPM2(A, B, M)
      DOUBLE PRECISION A
      REAL B
      INTEGER M
      M = 0
      IF (A .LT. B) M = M + 1
      IF (A .LE. B) M = M + 2
      IF (A .EQ. B) M = M + 4
      IF (A .NE. B) M = M + 8
      IF (A .GT. B) M = M + 16
      IF (A .GE. B) M = M + 32
      RETURN
      END
      SUBROUTINE LOGT(A, B, M)
      LOGICAL A, B
      INTEGER M
      M = 0
      IF (A .AND. B) M = M + 1
      IF (A .OR. B) M = M + 2
      IF (.NOT. A) M = M + 4
      IF ((A .AND. B) .OR. .NOT. A) M = M + 8
      IF (.NOT. (A .OR. B)) M = M + 16
      RETURN
      END
      SUBROUTINE BLKI(N, R)
      INTEGER N, R
      IF (N .LT. 0) THEN
      R = -1
      ELSE IF (N .EQ. 0) THEN
      R = 0
      ELSE
      R = 1
      END IF
      RETURN
      END
      SUBROUTINE ARIF(X, R)
      REAL X
      INTEGER R
      R = 9
      IF (X) 10, 20, 30
   10 R = -1
      GOTO 40
   20 R = 0
      GOTO 40
   30 R = 1
   40 RETURN
      END
      SUBROUTINE DOSUM(N, R)
      INTEGER N, R, I
      R = 0
      DO 10 I = 1, N
      R = R + I
   10 CONTINUE
      RETURN
      END
      SUBROUTINE DODOWN(N, R)
      INTEGER N, R, I
      R = 0
      DO 10 I = N, 1, -1
      R = R + I
   10 CONTINUE
      RETURN
      END
      SUBROUTINE DOEMPTY(N, R)
      INTEGER N, R, I
      R = 0
      DO 10 I = N, 1
      R = R + 1
   10 CONTINUE
      RETURN
      END
      SUBROUTINE DONEST(M, N, R)
      INTEGER M, N, R, I, J
      R = 0
      DO 20 I = 1, M
      DO 10 J = 1, N
      R = R + 1
   10 CONTINUE
   20 CONTINUE
      RETURN
      END
      SUBROUTINE GOTOT(N, R)
      INTEGER N, R
      IF (N .GT. 0) GOTO 10
      R = 0
      RETURN
   10 R = 1
      RETURN
      END
      SUBROUTINE ASSGN(N, R)
      INTEGER N, R, L
      ASSIGN 10 TO L
      IF (N .GT. 0) ASSIGN 20 TO L
      GOTO L
   10 R = 1
      GOTO 30
   20 R = 2
   30 RETURN
      END
