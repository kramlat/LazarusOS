#!/bin/bash
# Write the disk image to a USB drive for a bare-metal boot test.
#   sudo scripts/write_usb.sh /dev/sdX [image]      (image defaults to build/default/disk.img)
# Refuses anything that is not a whole, unmounted, USB-attached disk, and asks you to type the device name back.
# The drive's entire contents are replaced.
set -eu
dev=${1:-}; img=${2:-build/default/disk.img}
[ -n "$dev" ] || { echo "usage: sudo $0 /dev/sdX [image]"; exit 2; }
[ -b "$dev" ] || { echo "$dev is not a block device"; exit 1; }
[ -f "$img" ] || { echo "no image at $img (build first)"; exit 1; }
[ "$(id -u)" -eq 0 ] || { echo "needs root: sudo $0 $*"; exit 1; }
name=$(basename "$dev")
[ "$(lsblk -dno TYPE "$dev")" = disk ] || { echo "$dev is a partition, give the whole disk"; exit 1; }
[ "$(lsblk -dno TRAN "$dev")" = usb ] || { echo "$dev is not USB-attached, refusing"; exit 1; }
if lsblk -no MOUNTPOINTS "$dev" | grep -q .; then echo "$dev has mounted partitions; unmount them first:"; lsblk -no NAME,MOUNTPOINTS "$dev"; exit 1; fi
isz=$(stat -c %s "$img"); dsz=$(lsblk -bdno SIZE "$dev")
[ "$dsz" -gt "$isz" ] || { echo "drive is smaller than the image"; exit 1; }
lsblk -o NAME,SIZE,MODEL,FSTYPE,LABEL "$dev"
echo "About to ERASE $dev and write $img ($((isz/1048576)) MiB)."
read -r -p "Type the device name ($name) to continue: " ans
[ "$ans" = "$name" ] || { echo "aborted"; exit 1; }
dd if="$img" of="$dev" bs=4M conv=fsync status=progress
sync
partprobe "$dev" 2>/dev/null || true
echo "done: $dev"
