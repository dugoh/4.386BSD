#!/bin/sh
#
# install -- put this system onto a hard disk.
#
# The shape is 4.3BSD's own: sys/vaxdist/buildmini formats a disk, mounts it,
# runs sys/vaxdist/get with its working directory at the new root, and then
# syncs and unmounts.  This is the same two pieces -- this script drives, and
# /etc/get populates -- with the disk named on the command line instead of
# being compiled in.
#
# Usage:
#	sh /install.sh [disk]
#
#	disk defaults to wd1.  The partition installed into is always `a`;
#	`c` is the whole disk, and the label comes from /etc/disktab, so
#
#		sh /install.sh wd1
#
#	labels /dev/rwd1c from /etc/disktab (by default as xt2190root),
#	formats /dev/wd1a, and fills it.
#
# 4.3BSD's buildmini runs fsck after newfs and again after the unmount.  This
# system has no fsck yet, so those two steps are absent rather than skipped
# quietly -- there is nothing to run.  Until there is, an unrepaired file
# system is a risk this installer takes on every installation, and the first
# thing to add when fsck builds.
#
# Nothing here is recursive and nothing requires cp -r: the file lists in
# /etc/get are explicit, which is also how 4.3BSD's get does it.
#

#
#	4.3BSD's rc PATH, because this installer runs the same programs that
#	rc and the release's own tooling do.  `install' -- which the setgid
#	copies in /etc/get need -- lives in /usr/bin on a 4.3BSD system, and
#	without that directory here the copy silently falls back to cp and
#	df and ps arrive without their group.
#
PATH=/etc:/bin:/usr/ucb:/usr/bin
export PATH

disk=${1-wd1}
#
#	THE DISKTAB ENTRY IS THE CALLER'S CHOICE.
#
#	The default is xt2190root: the Maxtor XT-2190's geometry (1224 x 15
#	x 17 = 312,120 sectors, which the 312,375-sector target image holds)
#	with one large root -- 135 MB, because this installer puts the whole
#	toolchain and the source tree on /.  DEC's rd54 gives a 7.7 MB root,
#	right for a system that mounts /usr from its own partition and wrong
#	for this one; the old single-root entry rd54root is still there if
#	something asks for it by name.
#
dtab=${2-xt2190root}
mnt=/mnt

echo "install: target /dev/${disk}a"

#
#	IS THERE A DRIVE THERE?
#
#	The /dev/rwd1c node exists on the medium whether or not a drive is
#	on the cable (the kernel only knows the whole wd channel is present),
#	so opening it proves nothing, and `dd` exits 0 even when its read
#	failed.  Read one sector to a file and look at whether anything
#	arrived: a drive that answered leaves 512 bytes, a read error (or a
#	missing node) leaves none.
#
probe=/tmp/inst.dd
rm -f $probe
dd if=/dev/r${disk}c of=$probe bs=512 count=1 >/dev/null 2>&1
if [ -s $probe ]
then
	rm -f $probe
else
	rm -f $probe
	#
	#	No usable drive.  This is 386BSD 0.1's installer joke
	#	(install.reconstructed.c), kept for the same moment it was
	#	written for -- the system name is the only word changed.
	#
	echo "No disk drive to install 4.3BSD on."
	echo -n "Would you care to have it installed on your TV instead? (y/n) "
	read ans
	case "$ans" in
	y*|Y*)
		echo 'Sorry, installation on TV sets not allowed per CCIR, "Green Book"'
		echo '15th Plenary Assembly, Geneva 1982 Vol. 9, Part I,'
		echo 'International Telecommunications Union.'
		echo ', pg 192 pp 4.'
		exit 0
		;;
	esac
	exit 1
fi

#
# A label first.  wdstrategy() translates block numbers through the
# partition table, and with no label d_npartitions is 0 and every read
# fails -- newfs would be writing to a disk nothing can mount.
#
# The whole disk is partition `c`; there is no /dev/r${disk} node to label.
#
echo "install: labelling /dev/r${disk}c from /etc/disktab as ${dtab}"
if disklabel -w -r /dev/r${disk}c ${dtab}
then
	:
else
	echo "install: disklabel failed"
	exit 1
fi

echo "install: making a file system on /dev/${disk}a"
if newfs /dev/${disk}a ${dtab}
then
	:
else
	echo "install: newfs failed"
	exit 1
fi

echo "install: mounting it on ${mnt}"
if mount /dev/${disk}a ${mnt}
then
	:
else
	echo "install: mount failed"
	exit 1
fi

#
# The population step, with the working directory at the new root.  That is
# the contract 4.3BSD's buildmini establishes with get, and it is why get can
# say "mkdir bin dev etc" and mean the new file system.
#
echo "install: populating ${mnt}"
cd ${mnt}
if sh /etc/get ${disk}
then
	:
else
	echo "install: get failed"
	cd /
	umount /dev/${disk}a
	exit 1
fi
cd /

echo "install: syncing"
sync
if umount /dev/${disk}a
then
	:
else
	echo "install: umount failed"
	exit 1
fi
sync

echo "install: done -- /dev/${disk}a is a bootable root"
exit 0
