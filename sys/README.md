# sys -- the 4.3BSD kernel, ported to the i386

This is where the kernel lives. Not in `vax386/kernel/`: that tree is a
probe harness -- a place to try things under a modern host compiler when
the question is about the machine rather than about the port. The kernel
itself is written to be built by *this tree's* compiler.

## The rules

**K&R C only.** The compiler here is a K&R-era PCC. That is not a
limitation to work around; it is the thing being ported. So:

- declarations at the top of a block, before any statement
- no declarations in `for` initialisers
- no `//` comments
- no adjacent string literals: `"a" "b"` is a syntax error, not a
  convenience. `tools/check_objects.py` checks for this on the host,
  because the compiler only says so after a six-minute round trip.
- no `static inline`, no `__attribute__`, no GCC builtins
- no `stdint.h` types: use `char`, `short`, `long`, `unsigned`
- no inline assembly -- this compiler has none, and privileged
  instructions belong in `locore.s` anyway

**Cross-compiled on the VAX.** `runner.sh` stage 7 runs every `.c` through
`cpp | ccom`, every `.s` through `as`, and links with `ld -n -e start -T
100000`. `postcommit.sh` then boots the result on the machine. A kernel
that only builds under `gcc` is not a port of anything.

**The build is described, not hand-written.** `conf/KX386` is a config(8)
machine description in 4.3BSD's form and `conf/files` is its file list;
4.3BSD's own config(8) (`usr/src/etc/config`, with the i386 machine clause
and `mki386.c`) turns them into `conf/Makefile.i386`'s output: the
`Makefile`, `ioconf.c`, `devnames.h`, the device counts (`NWD`, `NFD`,
`NCOM`, ...) and `param.generated.h`. Commenting out a device line removes
the driver from the build. Adding a source file means adding a line to
`conf/files`.

## The tree

```
sys/
  machine -> i386      the include path 4.3BSD's MI code expects
  h/                   headers, machine-independent
  i386/                this machine
    locore.s           entry, trap stubs, spl, cli/sti, inb/outb, ring 3
    trap.c             the IDT, PIC remap and masking
    machdep.c          cpu_startup(), the self-test, clocktest()
    clock.c            8254 at hz
    cons.c             COM1, and the tty the console runs on
    com.c  lpt.c  lpa.c  additional serial, and the parallel port
    wd.c   fd.c        ATA and floppy
    we.c               NE2000 (QEMU's ISA NIC)
    el.c               3Com 3C501 EtherLink (VirtualBox's ISA NIC)
    autoconf.c ioconf.c pc.c conf.c   configuration and the device switches
  sys/                 machine-independent
    init_main.c        main()
    kern_synch.c       sleep/wakeup, the run queues, the scheduler
    kern_clock.c       hardclock, softclock, the callout queue
    kern_exit.c        exit and wait
    bio.c              the buffer cache
    subr_prf.c         printf, panic, tablefull
    subr_rmap.c        the resource maps
    subr_xxx.c         bcopy/bzero/bcmp, and the odds and ends 4.3BSD
                       keeps in this file
    user.c             the syscall table, exit and write
    ufs_mount.c        getfs()
    ufs_inode.c        iget()/iput(), the in-core inode table
    ufs_bmap.c         bmap(), the block mapper
    ufs_namei.c        namei() and lookup1()
    ufs_readwrite.c    readi()/rdwri() and the block loop
```

## What it does today

Boots from the firmware, initialises the console, the descriptor tables,
the PIC and the clock, autoconfigures the devices the description names,
and runs **664 checks** in ring 0, in named sections so that a
failure reports its area as well as its message:

```
  -- namei: the root: 1 checks, 0 failed
  -- bmap: the indirect blocks: 3 checks, 0 failed
  -- table sizing and the clock rate: 8 checks, 0 failed
  ...
  -- reading a file: 13 checks, 0 failed
  -- stat and copyout: 4 checks, 0 failed
```

Then it enters ring 3 and runs a user program that exercises most of the
system call layer in one pass: `chdir`, `open`, read, `write`, `lseek`,
read, `write`, `close`, `vfork` (with a `write` and an `exit` in the
child), `fork`, `wait`, `write`, and finally `execv` -- which replaces the
image with `/etc/init`, so the last `exit()` that prints the verdict belongs to
a *different program* than the one that started. That a program can be
replaced mid-flight and still report through the same frame is the point
of the last step, not decoration.

The verdicts are separate and named for what they cover:

```
kernel checks: 674 run, 0 failed
KERNEL CHECKS PASS            everything up to the ring 3 transition
entering ring 3
ring 3: user program exited 0
674 checks, 0 failed
KERNEL PASS                   the whole boot
```

`KERNEL PASS` is printed only by `exit()`, which is the only code that
knows all three facts: the check counts, that the user program ran, and
what it exited with. If ring 3 does not reach `exit()`, `main()` says
`KERNEL FAIL: ring 3 did not reach exit()` -- which the earlier arrangement
reported as a success.

### What the checks actually cover

Not a list of features; a list of things that have been shown to work on
this machine, in the order the kernel reaches them. The checks are grouped
into named sections (`section()` in `i386/machdep.c`), each of which prints
its own count when it closes, so a line like

```
  FAIL  [compiler: shifts and masks] a mask AND against a variable
```

names the area in the bracket instead of leaving it to be searched for.

- **The compiler and the ABI.** Structure layouts and offsets the
  processor imposes (`struct buf` is 56 bytes with `b_un` at 32), unions
  whose members must alias, the u area, the process table.
- **Interrupt state.** `splhigh()`/`spl0()` report what they found and
  `splx()` restores it, in both directions and through a nest. This was
  wrong for a long time: `splhigh()` returned a constant, so every
  `splx(splhigh())` left interrupts off for the rest of the boot.
- **Traps.** A deliberate `int3` reaches the handler and reports the right
  vector; the IDT entries have the right shape and gate type.
- **The clock.** Vector 32 points at the stub, the rate is `hz`, a tick
  arrives, and a `timeout()` queued before the wait fires from the
  interrupt rather than from a direct `softclock()` call.
- **The scheduler.** Three processes each run to three, every sleep is
  woken by the clock, they interleave rather than run in turn, `wait`
  reaps each child and returns its status, and `ECHILD` when there are
  none.
- **The device table.** Every device the description names attached, and
  its interrupt line was recorded.
- **The disk.** A sector reads through the buffer cache, a second read is
  served from the cache, the disklabel magic is there, and a device number
  that differs only in its unit is *not* the same disk.
- **The file system.** The superblock's magic, and `getfs()`'s view of it;
  the root inode is a directory with the right link count; `bmap()` maps
  its first block; the root directory walks cleanly and its first two
  entries are `.` and `..`; and `lookup1()` finds `/vmunix` -- inode 32,
  mode 0100755, 65536 bytes.
- **Reading a file.** `/etc/passwd` resolves, reads its whole size, starts
  with the root line and ends with a newline; a read at offset 39 lands on
  the daemon line; a read past the end returns no data and `readi()` calls
  that EIO while `rdwri()` reports the residual, which is the difference
  between "give me exactly this" and "give me what you have".
- **Ring 3.** The user and kernel selectors are DPL 3, the task register
  holds the TSS, the syscall gate is DPL 3 and the timer gate DPL 0, and
  the user program writes through the kernel and exits 0.

### Hardware structures are packed by hand

The IDT is `unsigned long idt[NIDT*2]` with the fields packed by hand, not
a structure. That is not fussiness: this compiler, given a structure with
two adjacent `unsigned char` members, was measured putting the selector at
offset 4 instead of 2 and losing the gate type entirely -- which turns
every trap into a triple fault and a silent reset. A byte layout the
processor imposes is not something a compiler under test should be trusted
to derive.

The self-test is not ceremony: every construct it uses is also a test of
the compiler, and a code generator bug shows up there as a wrong answer
rather than as a machine that halts. It has earned its keep repeatedly --
see `MISCTODO.md` for the faults it found, and `tools/check_objects.py`
for the ones that were then turned into host-side gates.

## What is deliberately not here

Named so that their absence reads as a decision rather than an omission:

- **Paging is on, and demand-driven.** Each process gets a *window* at
  `USER_VA` (`0x02000000`) that `pmap_uload()` points the page directory at
  when that process is scheduled. The window is 8MB across **two** page
  tables -- one 4MB chunk each, allocated as one contiguous block so
  `UPTX(va)` indexes the whole window as one array. A page is made when it
  is touched: BSS and stack by `pmap_demand()`, initialised data from the
  file by `pmap_datafault()` (`PM_DFOD`), text from the shared text table,
  and a swapped page read back from its slot. `fork` is copy-on-write
  (`pmap_cowalloc`), and a device can be mapped into the window by `mmap`
  (`PM_DEV`). `sbrk` grows the data segment as far as `RLIMIT_DATA`, and a
  stack fault below `USRSTACK - RLIMIT_STACK` is refused rather than
  filled.
- **What paging does not do.** A process still has exactly one region:
  there is no P0/P1 split and no `mmap` of a *file* (4.3BSD's `mmap` maps a
  character device, and so does this one). Text is never swapped out -- it
  is cheaper to re-read from the inode. There is no kernel fault recovery
  (`sureg`): `copyin`/`copyout` pre-check the range and the byte/word
  primitives ask the pmap, so a kernel routine that computes a user address
  itself is still one slip from a panic.
- **Writing a file needs no paging.** Files are created, written, read back
  after a real cache invalidation, and unlinked; `bmap()` allocates
  fragments, blocks and indirect blocks through 4.3BSD's own
  `alloc()`/`realloc()` path. Disc quotas are enforced (`chkdq()` in
  `alloc()`), so a write past a user's limit fails with `EDQUOT`.
- **Both indirect levels are tested, not just the first.** `nc_bigfile()`
  writes past `NDADDR` and reads every block back through `i_ib[0]`;
  `bigfile` writes one byte at the first block *`i_ib[1]`* can name (block
  2060 on this geometry) and reads it back through a fresh descriptor, then
  checks that the block before that boundary is still a hole -- which is what
  shows the two indirect blocks are independent.  It is sparse, so the file
  costs three blocks rather than 2048, and it proves the allocation and the
  lookup rather than the throughput.
- **The tty layer is 4.3BSD's, and both serial ports use it.** `tty.c`,
  `tty_subr.c` (clists) and `tty_conf.c` are upstream's; `cons.c` and
  `com.c` each own a `struct tty` and go through `linesw[]` for read and
  write. What is thin is the *driver* side: `com.c` still polls rather than
  interrupting, so a line has no input flow control and no break handling.
- **Networking is INET, and only INET.** `netinet/` is built and reachable
  through the socket layer; `we.c` attaches a NE2000 (`we0`, 0x300, irq 9)
  and `el.c` a 3Com 3C501 EtherLink (`el0`, 0x280, irq 5); each probe says
  which card is on the machine, and a machine has one of them at most. There is no routing
  daemon and no NS (Xerox) domain -- that option is off and would need the
  same treatment INET got.
- **No symbolic links or mounts in `namei()`.** The component loop is
  there -- absolute paths, `.`, `..`, trailing slashes -- but a symlink is
  returned as itself rather than followed, there is no mount traversal, and
  there is no permission check. `namei()` returns a *locked* inode, so a
  caller must `iput()` before resolving a path underneath it.

## Kernel options

4.3BSD has no `options(4)` manual page and no options README. An option is
documented in exactly three places, and this port keeps to that:

1. **`conf/KX386`** -- one `options NAME` line, in the config file, where a
   person editing a kernel will see it. `GENERIC` upstream carries bare names
   with almost no comment; this port's configs are more heavily annotated, so
   the reason goes beside the line rather than in a separate document.
2. **`conf/files`** -- `optional name` binds source files to the option, so
   turning it on is what pulls those files into the build. An option with no
   `optional` line and no `#ifdef` does nothing at all.
3. **The `#ifdef NAME` at the point of use** -- the authoritative statement of
   what the option changes. Everything else points at it.

config(8) turns `options` lines into `-D` flags on the compiler command
line (in the Makefile's IDENT) *and* into the generated header, because a
file may test an option before it includes `param.h`.

**Options this port has:**

- **`KX386`** -- the machine description itself.
- **`INET`** -- the Internet protocol family; `netinet/*.c` are `optional inet`
  in `conf/files`.
- **`QUOTA`** -- the disc-quota code; upstream's UFS sources already call
  `chkdq()` inside `#ifdef QUOTA`, so this word is the whole of it.
- **`X87_IRQ13`** -- the legacy x87 exception path, for a 386 with a 387.

`X87_IRQ13` deserves its own note because it is a property of the CPU, not a
preference: 486 and later raise `#MF` through `CR0.NE`, which a 386 does not
have (bit 5 is reserved, and writing it may take `#GP`). With the option the
kernel never touches `CR0.NE` and takes x87 errors from IRQ13 instead; without
it the kernel sets NE, checks that it stuck, and falls back to IRQ13 if not.
The ABI consequences are in `X86ABI.md`.

**Known gap, and the next thing this area needs:** `options` lines are not
validated against a known list. A misspelled option -- `options X87IRQ13` --
compiles to a `-D` that nothing tests and silently does nothing. The
4.3BSD answer to a related problem is `conf/LINT`: a config that enables every
option so that each one is at least proven to compile. Neither the validation
nor the `LINT` config exists here yet.

## Adding to it

Order that matches 4.3BSD's own:

1. A driver: a line in `conf/files`, a device line in `conf/KX386`, and
   the probe. Adding either line without the other is a config error the
   build reports.
2. Machine-independent code: move it in from 4.3BSD's `sys/sys/` and
   `sys/h/`, editing only its `#include`s.
3. Anything needing a new privileged instruction: a routine in `locore.s`
   and a declaration in `i386.h`. The assembler may need the mnemonic
   added to `as.i386/instrs` -- `pushfl` was missing until `getflags()`
   needed it.

Check `vax386/docs/kernel-porting.md` for what the console guarantees on
entry -- it is the contract this code is written against.
