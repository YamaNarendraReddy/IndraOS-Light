#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Verify the produced hybrid arm64 image: partition table, Pi/UEFI/U-Boot boot FAT, ext4 root.
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

[ -f "$OUT/$IMAGE_NAME" ] || { echo "missing $OUT/$IMAGE_NAME"; exit 1; }

podman run --rm -v "$WORK":/work -e IMAGE_NAME="$IMAGE_NAME" -e DISK_ID="$DISK_ID" "$CROSS_IMAGE" bash -c '
set -euo pipefail
IMG=/work/out/$IMAGE_NAME
echo "===== partition table ====="
sfdisk -l "$IMG"
sfdisk -l "$IMG" | grep -q "0x${DISK_ID}" || { echo "FAIL: missing disk identifier 0x${DISK_ID}"; exit 1; }
echo
echo "===== boot FAT root (offset 1 MiB) ====="
mdir -i "$IMG@@1048576" ::/ || true
mdir -i "$IMG@@1048576" -b ::/indra.conf >/dev/null || { echo "FAIL: missing ::/indra.conf"; exit 1; }
for fw in bootcode.bin start.elf fixup.dat start_cd.elf fixup_cd.dat start4.elf fixup4.dat start4cd.elf fixup4cd.dat; do
    mdir -i "$IMG@@1048576" -b "::/$fw" >/dev/null || { echo "FAIL: missing ::/$fw"; exit 1; }
done
echo
echo "===== UEFI + U-Boot boot entries ====="
mdir -i "$IMG@@1048576" ::/EFI/BOOT ::/loader/entries ::/extlinux || true
mdir -i "$IMG@@1048576" -b ::/loader/entries/indra.conf >/dev/null || { echo "FAIL: missing ::/loader/entries/indra.conf"; exit 1; }
echo
echo "===== root ext4 top level ====="
debugfs -R "ls -l /" /work/out/root.ext4 2>/dev/null | head -40 || true
echo
echo "===== fstab / hostname / Indrad / modules in image ====="
debugfs -R "cat /etc/fstab" /work/out/root.ext4 2>/dev/null || true
debugfs -R "cat /etc/hostname" /work/out/root.ext4 2>/dev/null || true
debugfs -R "ls -l /usr/local/sbin" /work/out/root.ext4 2>/dev/null || true
debugfs -R "ls -l /usr/lib/modules" /work/out/root.ext4 2>/dev/null || true
'
