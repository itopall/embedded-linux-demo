#!/bin/sh
# Wraps the root file system into an SD card image with one bootable partition.
set -eu

ROOTFS="$BINARIES_DIR/rootfs.ext4"
IMAGE="$BINARIES_DIR/sdcard.img"
START_MIB=4
SIZE_MIB=256 # QEMU accepts only powers of two

rm -f "$IMAGE"
truncate -s "${SIZE_MIB}M" "$IMAGE"
# The label-id is the first half of the PARTUUID in extlinux.conf.
sfdisk -q "$IMAGE" <<EOF
label: dos
label-id: 0x74686772
start=${START_MIB}MiB, type=83, bootable
EOF
dd if="$ROOTFS" of="$IMAGE" bs=1M seek="$START_MIB" conv=notrunc,sparse status=none
