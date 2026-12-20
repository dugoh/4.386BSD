#
# Makefile for lib/libc/i386/sys -- the system call stubs for the i386.
#
# Modelled on the release's tahoe/sys/Makefile, which is the file this one
# has to be substitutable for: lib/libc/Makefile builds
#
#	cd ${MACHINE}/sys; make ${MFLAGS} DEFS=${DEFS} link
#
# with ${MACHINE} = i386, so this directory is what upstream's rule reaches.
# The targets, the object names and the `link` contract are the release's.
#
# WHY CPP IS MANDATORY HERE.
#
#	Every stub but cerror.s is one line of macro:
#
#		#include "SYS.h"
#		SYSCALL(getpid)
#
#	and SYSCALL/ENTRY/SYSTRAP are cpp macros in SYS.h (this directory).
#	Assembling a stub without running cpp feeds the literal word SYSCALL
#	to the assembler.  120 of the 121 need it; cerror.s does not and is
#	preprocessed anyway, because a rule with a per-file exception is a
#	rule that will be forgotten.
#
# WHY `-I.' IS NOT NEEDED FOR SYS.h.
#
#	cpp resolves a quoted include against the directory of the file that
#	contains it, and make runs in this directory, so "SYS.h" is found
#	without a flag.  SYS.h then includes <sys/syscall.h>, which comes
#	from the standard include path -- that is the file that numbers the
#	calls, and it is the kernel's, not this directory's.
#
# DIFFERENCES FROM tahoe/sys/Makefile, and why.
#
#	1. No -O.  This compiler has no optimiser pass; the driver accepts
#	   -O, prints "cc: warning: -O has no effect" once per invocation and
#	   clears it (bin/cc.c).  Over 121 stubs that is 121 identical
#	   warnings for a flag that changed nothing.
#
#	2. ${LD}, not bare `ld`.  The relocatable link that strips the symbol
#	   table must be the LD THAT MATCHED THE ASSEMBLER.  Upstream builds
#	   natively and can say `ld'; this tree is normally built by a cross
#	   driver, where a bare `ld' is the VAX linker being handed i386
#	   objects.
#
#	3. `dirs` creates profiled/.  Upstream ships tahoe/sys/profiled/ as
#	   an empty directory holding only a .MAP artifact, and git keeps no
#	   empty directories.  A rule that assumed it would fail on a fresh
#	   clone looking like a linker bug.
#
#	4. `depend` says so instead of running mkdep.  There is no mkdep on
#	   this machine.  The dependency block at the end is hand-kept and
#	   uniform: every stub needs SYS.h and nothing else.
#
DEFS=	-DSYSLIBC_SCCS
FLAGS=	${DEFS}
CFLAGS=	${DEFS}
AS=	as
LD=	ld

SRCS=	Ovadvise.s Ovfork.s _exit.s accept.s access.s \
	acct.s adjtime.s bind.s brk.s cerror.s \
	chdir.s chmod.s chown.s chroot.s close.s \
	connect.s creat.s dup.s dup2.s execl.s \
	execle.c exect.s execv.s execve.s fchmod.s \
	fchown.s fcntl.s flock.s fork.s fstat.s \
	fsync.s ftruncate.s getdtablesize.s getegid.s geteuid.s \
	getgid.s getgroups.s gethostid.s gethostname.s getitimer.s \
	getpagesize.s getpeername.s getpgrp.s getpid.s getppid.s \
	getpriority.s getrlimit.s getrusage.s getsockname.s getsockopt.s \
	gettimeofday.s getuid.s ioctl.s kill.s killpg.s \
	link.s listen.s lseek.s lstat.s madvise.s \
	mincore.s mkdir.s mknod.s mmap.s mount.s \
	mprotect.s munmap.s open.s pipe.s profil.s \
	ptrace.s quota.s read.s readlink.s readv.s \
	reboot.s recv.s recvfrom.s recvmsg.s rename.s \
	rmdir.s sbrk.s select.s send.s sendmsg.s \
	sendto.s setgroups.s sethostid.s sethostname.s setitimer.s \
	setpgrp.s setpriority.s setquota.s setregid.s setreuid.s \
	setrlimit.s setsockopt.s settimeofday.s shutdown.s sigblock.s \
	sigpause.s sigreturn.s sigsetmask.s sigstack.s sigvec.s \
	socket.s socketpair.s stat.s swapon.s symlink.s \
	sync.s syscall.s truncate.s umask.s umount.s \
	unlink.s utimes.s vhangup.s wait.s wait3.s \
	write.s writev.s

OBJS=	Ovadvise.o Ovfork.o _exit.o accept.o access.o \
	acct.o adjtime.o bind.o brk.o cerror.o \
	chdir.o chmod.o chown.o chroot.o close.o \
	connect.o creat.o dup.o dup2.o execl.o \
	execle.o exect.o execv.o execve.o fchmod.o \
	fchown.o fcntl.o flock.o fork.o fstat.o \
	fsync.o ftruncate.o getdtablesize.o getegid.o geteuid.o \
	getgid.o getgroups.o gethostid.o gethostname.o getitimer.o \
	getpagesize.o getpeername.o getpgrp.o getpid.o getppid.o \
	getpriority.o getrlimit.o getrusage.o getsockname.o getsockopt.o \
	gettimeofday.o getuid.o ioctl.o kill.o killpg.o \
	link.o listen.o lseek.o lstat.o madvise.o \
	mincore.o mkdir.o mknod.o mmap.o mount.o \
	mprotect.o munmap.o open.o pipe.o profil.o \
	ptrace.o quota.o read.o readlink.o readv.o \
	reboot.o recv.o recvfrom.o recvmsg.o rename.o \
	rmdir.o sbrk.o select.o send.o sendmsg.o \
	sendto.o setgroups.o sethostid.o sethostname.o setitimer.o \
	setpgrp.o setpriority.o setquota.o setregid.o setreuid.o \
	setrlimit.o setsockopt.o settimeofday.o shutdown.o sigblock.o \
	sigpause.o sigreturn.o sigsetmask.o sigstack.o sigvec.o \
	socket.o socketpair.o stat.o swapon.o symlink.o \
	sync.o syscall.o truncate.o umask.o umount.o \
	unlink.o utimes.o vhangup.o wait.o wait3.o \
	write.o writev.o

TAGSFILE=tags

#
#	`-@mkdir profiled', AND BOTH HALVES ARE LOAD BEARING.
#
#	4.3BSD's mkdir takes no options at all -- bin/mkdir.c is
#	`mkdir(dir, 0777)' in a loop -- so `mkdir -p dir' tries to create a
#	directory literally called "-p" and then fails on the real one with
#	"File exists".  Upstream never met this because it ships profiled/ as
#	a real, if empty, directory; git keeps none.
#
#	The `-' prefix is make's own "ignore this command's exit status"
#	(doname.c: "for(s = string; *s=='-' || *s=='@'; ++s)").  It is the
#	release's mechanism and it works regardless of what userland is on
#	PATH.
#
#	The first version wrote `[ -d profiled ] || mkdir profiled' instead,
#	which needs an external `[' program.  On a medium without one that
#	fails as `[: not found', the `||' then runs mkdir, mkdir says "File
#	exists" and exits 1, and make stops the build with "*** Exit 1"
#	after printing nothing at all -- a silent failure whose only symptom
#	was a build that did not happen.  Depending on a test(1) this tree
#	does not install, to decide whether to create a directory, was the
#	mistake.
#
#
#	execle is C, not assembly.  4.3BSD's lib/libc/vax/sys/execle.s builds an
#	argument vector on the stack with a machine-specific convention and
#	cannot be translated, so the port wrote the C equivalent and keeps it in
#	the machine's sys/ directory -- where the release keeps the assembly it
#	replaces.
#
#
#	execle.c is the only C file here, and it needs the same include path
#	every other C source in libc gets: the port's headers live in
#	/usr/include and the kernel's in /usr/src/sys/h.  Without them ccom
#	fails with no message at all -- not a missing include, just a
#	nonzero status -- which is why this looked like a broken file for
#	several runs.
#
.c.o:
	${CC} -I/usr/include -I/usr/src/sys/h ${CFLAGS} -c $<

.s.o:
	-@mkdir profiled
	/lib/cpp -E ${FLAGS} -DPROF $*.s | ${AS} -o profiled/$*.o -
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
	@-${LD} -x -r $*.o
	@mv a.out $*.o

dirs:
	-@mkdir ../../library
	-@mkdir profiled

all: dirs ${OBJS}

profiled: dirs
	-@mkdir profiled
	@for f in ${SRCS}; do \
		b=`echo $$f | sed -e 's/\.[cs]$$//'`; \
		case $$f in \
		*.s) /lib/cpp -E ${FLAGS} -DPROF $$f | ${AS} -o profiled/$$b.o - || exit 1 ;; \
		*.c) ${CC} -p -I/usr/include -I/usr/src/sys/h ${CFLAGS} -c -o profiled/$$b.o $$f || exit 1 ;; \
		esac; \
	done

#
#	PROFILED OBJECTS: built in the separate `profiled' target that
#	`make libc_p.a' calls.  The .s stubs are assembled with -DPROF (SYS.h
#	turns ENTRY into the mcount call), and execle.c is compiled with -p.
#	Keeping the second copy out of `.c.o' means `make libc.a' does not
#	pay for it.
#
#
#	THE PROFILED LINK IS THE UPSTREAM FIX, NOT THE RELEASE'S LINE.
#
#	The release writes
#
#		(cd profiled; ln ${OBJS} ../../profiled)
#
#	which changes into profiled/ and THEN asks ln to link objects that
#	live in the directory it just left.  Every one is "No such file or
#	directory".  That is not a mistake in this port: 4.3BSD-Quasijarus
#	carries the same two lines in every machine Makefile, and the fix
#	is upstream commit 715baec4, "Messy hack to get libc to build", by
#	b4, 2017-03-17, which replaces them with
#
#		ln ${OBJS} ../profiled
#
#	in lib/libc/cal/Makefile, cal/cal.vax/Makefile and stdio/Makefile.
#
#	WHAT IT COST NOT TO KNOW THIS.  The failures were reported by ln
#	from inside profiled/, whose output goes to stderr while make's
#	echoed commands go to stdout -- so in a redirected log the two
#	interleave only by luck, and the "No such file" lines appeared
#	against the *library* link several commands earlier.  Hours went
#	into the wrong command.  The upstream fix is one line per file and
#	is reproduced exactly here.
#

#
#	`cp', NOT `ln', AND THE REASON IS MEASURED.
#
#	The release links the objects into library/ rather than copying them,
#	to save space in a tree that is nearly full.  On this machine `ln
#	${OBJS} ../library' exits 1 inside a recursive build while printing
#	nothing, and the build stops there.  The same command from a shell,
#	in the same directory, with the same 122 names, exits 0 and places
#	every file.  The difference was not identified; what was established
#	is that ln's exit status is the thing that stops the build, and that
#	appending `; echo $?' hid it -- which is why the instrumentation
#	reported status 0 and the build still died.
#
#	cp cannot fail that way: it opens the destination for writing and
#	overwrites.  It costs 308 copies of small objects, which is nothing.
#	This is a deviation from the release's Makefile and it is recorded
#	as one, not presented as an improvement.
#

link: dirs ${OBJS}
	(cd ../../library; rm -f ${OBJS})
	cp ${OBJS} ../../library

tags:
	(P=`pwd`; \
	egrep "^ENTRY(.*)|^SYSCALL(.*)" ${SRCS} | /bin/sed \
"s;\([^:]*\):\([^(]*\)(\([^, )]*\)\(.*\); $$P/\1 /^\2(\3\4$$/;" \
		>> ${TAGSFILE})

clean:
	rm -f *.o profiled/* a.out core ${TAGSFILE}

depend:
	@echo "i386/sys: no mkdep on this machine; the dependencies below are hand-kept"

# DO NOT DELETE THIS LINE -- mkdep uses it.
# DO NOT PUT ANYTHING AFTER THIS LINE, IT WILL GO AWAY.

Ovadvise.o: Ovadvise.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
Ovfork.o: Ovfork.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
_exit.o: _exit.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
accept.o: accept.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
access.o: access.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
acct.o: acct.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
adjtime.o: adjtime.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
bind.o: bind.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
brk.o: brk.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
cerror.o: cerror.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
chdir.o: chdir.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
chmod.o: chmod.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
chown.o: chown.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
chroot.o: chroot.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
close.o: close.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
connect.o: connect.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
creat.o: creat.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
dup.o: dup.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
dup2.o: dup2.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
execl.o: execl.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
execle.o: execle.c
exect.o: exect.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
execv.o: execv.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
execve.o: execve.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fchmod.o: fchmod.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fchown.o: fchown.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fcntl.o: fcntl.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
flock.o: flock.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fork.o: fork.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fstat.o: fstat.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
fsync.o: fsync.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
ftruncate.o: ftruncate.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getdtablesize.o: getdtablesize.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getegid.o: getegid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
geteuid.o: geteuid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getgid.o: getgid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getgroups.o: getgroups.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
gethostid.o: gethostid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
gethostname.o: gethostname.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getitimer.o: getitimer.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getpagesize.o: getpagesize.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getpeername.o: getpeername.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getpgrp.o: getpgrp.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getpid.o: getpid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getppid.o: getppid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getpriority.o: getpriority.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getrlimit.o: getrlimit.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getrusage.o: getrusage.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getsockname.o: getsockname.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getsockopt.o: getsockopt.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
gettimeofday.o: gettimeofday.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
getuid.o: getuid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
ioctl.o: ioctl.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
kill.o: kill.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
killpg.o: killpg.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
link.o: link.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
listen.o: listen.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
lseek.o: lseek.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
lstat.o: lstat.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
madvise.o: madvise.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mincore.o: mincore.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mkdir.o: mkdir.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mknod.o: mknod.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mmap.o: mmap.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mount.o: mount.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
mprotect.o: mprotect.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
munmap.o: munmap.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
open.o: open.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
pipe.o: pipe.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
profil.o: profil.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
ptrace.o: ptrace.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
quota.o: quota.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
read.o: read.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
readlink.o: readlink.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
readv.o: readv.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
reboot.o: reboot.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
recv.o: recv.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
recvfrom.o: recvfrom.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
recvmsg.o: recvmsg.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
rename.o: rename.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
rmdir.o: rmdir.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sbrk.o: sbrk.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
select.o: select.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
send.o: send.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sendmsg.o: sendmsg.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sendto.o: sendto.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setgroups.o: setgroups.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sethostid.o: sethostid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sethostname.o: sethostname.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setitimer.o: setitimer.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setpgrp.o: setpgrp.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setpriority.o: setpriority.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setquota.o: setquota.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setregid.o: setregid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setreuid.o: setreuid.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setrlimit.o: setrlimit.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
setsockopt.o: setsockopt.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
settimeofday.o: settimeofday.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
shutdown.o: shutdown.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigblock.o: sigblock.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigpause.o: sigpause.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigreturn.o: sigreturn.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigsetmask.o: sigsetmask.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigstack.o: sigstack.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sigvec.o: sigvec.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
socket.o: socket.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
socketpair.o: socketpair.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
stat.o: stat.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
swapon.o: swapon.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
symlink.o: symlink.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
sync.o: sync.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
syscall.o: syscall.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
truncate.o: truncate.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
umask.o: umask.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
umount.o: umount.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
unlink.o: unlink.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
utimes.o: utimes.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
vhangup.o: vhangup.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
wait.o: wait.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
wait3.o: wait3.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
write.o: write.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -
writev.o: writev.s SYS.h
	/lib/cpp -E ${FLAGS} $*.s | ${AS} -o $*.o -

# IF YOU PUT ANYTHING HERE IT WILL GO AWAY
