# sys/i386dist -- what belongs here

The counterpart of `sys/vaxdist` for this machine.  The rule is narrow:

> **A file belongs here when its CONTENT is determined by the hardware, and
> would have to be different on any other machine.**

That is the whole test.  A file that would be the same on a VAX and a 386
belongs in `usr/src/etc.dist`, which is the 4.3BSD side of the tree.  A file
that 4.3BSD never had belongs here too, if what it says is a fact about an
i386.

`i386dist` mirrors the root it produces: `i386dist/etc/X` is installed as
`/etc/X`, `i386dist/dev/X` as `/dev/X`.  `mkmedia.py` applies it **after**
`etc.dist`, so a file that moves between the two directories cannot leave a
stale copy on the medium.

## What is here, and why

| file | why it is a fact about this machine |
|---|---|
| `etc/disktab` | 386 drives: IDE and ESDI, Seagate and Maxtor.  A VAX's table is RD54 and RA81. |
| `etc/disktab.floppy` | a variant: what a boot medium needs rather than what an installed system needs |
| `etc/motd` | names this system; the release's names a VAX |
| `etc/printcap` | one printer: the PC parallel port at `/dev/lp`; the release's example names a DecWriter and a Versatec |
| `etc/shells` | lists the shells this port actually has, not the release's assumption |
| `etc/rc.local` | the site hook, whose absence was the gap |
| `dev/MAKEDEV` | its majors are this kernel's `bdevsw[]`/`cdevsw[]` positions |

Everything else in `/etc` -- `passwd`, `group`, `hosts`, `rc`, `ttys`,
`gettytab`, `services`, `protocols` -- is in `etc.dist`, because those are
4.3BSD's files with this machine's values filled in, and the values are not
properties of the hardware.

## Variants

`<file>.<tag>` beside the default is how a variant is written, and that is
4.3BSD's own convention: `sys/vaxdist` ships `fstab.ra81`, `fstab.hp`,
`fstab.up160m`, `fstab.rm03` and eleven more, one per machine type, and a
distribution selects one.

The mechanism here is `--extra`, which `mkmedia.py` applies after the tree.
`mkfloppies.sh` already used it to replace `/etc/rc` on the boot medium; it
does the same for `/etc/disktab`:

```sh
extra_args="$extra_args --extra $DTV:/etc/disktab"
```

So **the variant is applied by the builder that needs it**, and the default
is what an installed system gets.  No selector, no manifest, no parameter to
thread through `mkmedia` -- a medium that wants a different file says so in
its own script, where a reader will find it.

Current variants:

- `disktab` -- the installed system: every drive a 386 had.
- `disktab.floppy` -- the boot medium: the four floppies and the emulated
  install target.  A boot floppy installs onto one disk and may newfs a
  floppy; listing ST3600A names hardware the medium cannot reach, and a
  reader holding the floppy has no way to tell that from an error.

## Adding another variant

Copy the entry or entries apart into `etc/<file>.<tag>`, add a note at the top
of the variant saying which builder installs it and why it differs, and have
that builder pass it with `--extra`.  If it is a disktab,
`tools/check_disktab.py` will pick it up automatically -- it checks every
`disktab*` under `etc/`, because a variant is the copy that ships on the
medium where a wrong number is hardest to notice.

## Not here

- **`syslog.conf`, `inetd.conf`, `crontab`, `rc.local`'s daemons.**  These are
  site policy, not hardware.  `rc.local` is here because its *absence* was a
  gap in the distribution; it deliberately starts nothing, and says so.
- **`networks`.**  No program in this port calls `getnetbyname()`.  The
  release's file is six hundred lines of 1988 ARPANET, and shipping it would
  be decoration.  When something needs it, it goes here.
- **`aliases`, `tp`, `ftpusers`, `hosts.equiv`.**  Each belongs to
  a program this port does not have: mail, the uucp dialer, ftpd's
  access check, rsh.  A configuration file for a program that is not
  installed is worse than a missing one, because it suggests the program is.
  (`printcap` left this list when the print-spooler family arrived in
  batch 9; it is above, because `/dev/lp` is this machine's.)
