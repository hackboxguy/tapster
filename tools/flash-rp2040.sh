#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Flash a UF2 onto an RP2040 in BOOTSEL mode (RPI-RP2 drive) without a
# desktop automounter. Needs root for mount.
#
#   sudo tools/flash-rp2040.sh [file.uf2]
#
# Put the board in BOOTSEL first: hold BOOT while plugging in, or run
# `tapsterctl bootloader` on a running tapster.

set -eu

UF2=${1:-$(dirname "$0")/../build/rp2040-zero/tapster-rp2040-zero.uf2}
[ -f "$UF2" ] || { echo "no such file: $UF2" >&2; exit 1; }

# Reload udev rules (harmless if unchanged; picks up 70-tapster.rules).
udevadm control --reload 2>/dev/null || true

DEV=""
for i in $(seq 1 50); do
    DEV=$(blkid -L RPI-RP2 2>/dev/null || true)
    [ -n "$DEV" ] && break
    sleep 0.2
done
[ -n "$DEV" ] || { echo "no RPI-RP2 drive found (board not in BOOTSEL?)" >&2; exit 1; }

MNT=$(mktemp -d)
trap 'umount "$MNT" 2>/dev/null || true; rmdir "$MNT"' EXIT
mount "$DEV" "$MNT"
echo "flashing $UF2 -> $DEV"
cp "$UF2" "$MNT/"
sync
echo "done; the board reboots into the new firmware"
