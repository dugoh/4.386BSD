C     What does 4.3BSD's f77 make of `STOP 3'?
C
C     s_stop.c calls exit(0) unconditionally, and takes the code in a
C     `long *' it never reads.  So the source suggests STOP n exits 0
C     whatever n is -- but that source is what the PORT does, not what
C     the 4.3BSD behaviour is.  The oracle decides; this is the probe.
      STOP 3
      END
