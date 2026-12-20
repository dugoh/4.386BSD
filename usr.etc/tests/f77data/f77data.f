C	F77DATA -- does storage that should be filled at load time get filled?
C
C	NO OTHER TEST IN THIS TREE EXERCISED IT, and that is why this file
C	exists.  Every Fortran program here before it proves arithmetic,
C	control flow, formatted I/O or the calling convention; not one had a
C	DATA statement, a BLOCK DATA program unit, or an initialised COMMON.
C	Mainframe ZORK was the first program to need any of them, and on the
C	i386 target it started in an empty room -- the sure symptom of storage
C	that should have been filled at load time and was not.
C
C	THE CASES ARE CHOSEN TO SEPARATE THREE THINGS that a single value
C	cannot: whether DATA arrives at all, whether a SEPARATE BLOCK DATA
C	object's data arrives, and whether a value wider than one byte
C	survives the trip.
C
C	  L      a local array with its own DATA.  Initialisation that
C	         belongs to the unit that declares it.
C	  A      a BLOCK DATA unit filling a named COMMON.  A separate object
C	         file with no executable code, whose only content is data
C	         bound to a common block by name.
C	  SMALL  values under 256, where byte order inside a word cannot
C	         matter.  These passed the first time this test ran.
C	  WIDE   values above 255, which is where the first run DID fail:
C	         1024 came back as 4.
C	  BOZ    an octal constant in a DATA statement, which FORTRAN 77
C	         permits.  Written in the LEADING form O'...', which is the
C	         one this lexer knows -- the trailing '...'O form is a GNU
C	         extension it does not parse at all, and rewriting those is
C	         one of the steps the ZORK import needs.
C
C	WIDE is tested with ordinary decimal constants as well as the octal
C	one, because a BOZ-only failure and a byte-order failure look
C	identical from a single case.  256 is here because it moves exactly
C	one bit into the next byte, which is the cheapest way to see a swap.
C
C	Each case has its own WRONG message, so a failure names itself.
C
	PROGRAM F77DATA
	INTEGER A(3), W(4), L(3), B, C, K
	COMMON /BLK/ A, B, C
	COMMON /WIDE/ W
	DATA L /11, 22, 33/
	DATA K /7/
	WRITE(6,900) L(1), L(2), L(3)
	WRITE(6,900) A(1), A(2), A(3)
	WRITE(6,900) B, C, K
	WRITE(6,900) W(1), W(2), W(3), W(4)
	IF (L(2) .NE. 22) STOP 'F77DATA WRONG LOCAL'
	IF (A(1) .NE. 101) STOP 'F77DATA WRONG BLOCK'
	IF (A(3) .NE. 103) STOP 'F77DATA WRONG BLOCK'
	IF (B .NE. 1024) STOP 'F77DATA WRONG BOZ'
	IF (K .NE. 7) STOP 'F77DATA WRONG SCALAR'
	IF (W(1) .NE. 255) STOP 'F77DATA WRONG WIDE-255'
	IF (W(2) .NE. 256) STOP 'F77DATA WRONG WIDE-256'
	IF (W(3) .NE. 1024) STOP 'F77DATA WRONG WIDE-1024'
	IF (W(4) .NE. 70000) STOP 'F77DATA WRONG WIDE-70000'
	STOP 'F77DATA DONE'
  900 FORMAT(' F77DATA',4I8)
	END
C
	BLOCK DATA BDATA
	INTEGER A(3), W(4), B, C
	COMMON /BLK/ A, B, C
	COMMON /WIDE/ W
	DATA A /101, 102, 103/
	DATA B /O'2000'/
	DATA C /9/
	DATA W /255, 256, 1024, 70000/
	END
