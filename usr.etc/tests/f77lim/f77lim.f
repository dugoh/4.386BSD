      SUBROUTINE II2(OUT)
C     INTEGER*2 at its limits, through the assignment form.
      INTEGER*2 OUT
      OUT = 32767
      RETURN
      END
      SUBROUTINE IN2(OUT)
      INTEGER*2 OUT
      OUT = -32768
      RETURN
      END
      SUBROUTINE DI2(OUT)
C     The same through DATA, which goes into .data instead of an immediate.
      INTEGER*2 OUT, C
      DATA C /32767/
      OUT = C
      RETURN
      END
      SUBROUTINE II4(OUT)
      INTEGER*4 OUT
      OUT = 2147483647
      RETURN
      END
      SUBROUTINE IN4(OUT)
      INTEGER*4 OUT
C     Written as -2147483647 - 1: a bare -2147483648 is unary minus applied
C     to a literal that does not fit, which some compilers parse as an
C     overflow before the sign is applied.  This folds to the same value.
      OUT = -2147483647 - 1
      RETURN
      END
      SUBROUTINE DI4(OUT)
      INTEGER*4 OUT, C
      DATA C /-2147483647/
      OUT = C - 1
      RETURN
      END
      SUBROUTINE RMX(OUT)
C     The largest REAL that is still a REAL: 0x7F7FFFFF.
      REAL OUT
      OUT = 3.4028234663852886E+38
      RETURN
      END
      SUBROUTINE RCV(OUT)
C     An ordinary value, so a failure above cannot be blamed on REAL
C     constants in general.
      REAL OUT
      OUT = 1.5
      RETURN
      END
