#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Create a flashable hybrid aarch64 disk image (MBR: FAT32 boot/ESP + ext4 root)
# without root, using mtools/mke2fs -d inside the cross container.
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

[ -f "$BOOTDIR/kernel8.img" ]               || { echo "error: run build-kernel.sh && build-boot.sh first"; exit 1; }
[ -f "$BOOTDIR/EFI/BOOT/BOOTAA64.EFI" ]     || { echo "error: run build-boot.sh first"; exit 1; }
[ -d "$ROOTFSDIR/etc" ]                     || { echo "error: run build-rootfs.sh first"; exit 1; }

# Keep rootfs modules synced if kernel was rebuilt after build-rootfs.sh.
if [ -d "$OUT/modules/lib/modules" ]; then
    rm -rf "$ROOTFSDIR/usr/lib/modules"
    mkdir -p "$ROOTFSDIR/usr/lib/modules"
    cp -a "$OUT/modules/lib/modules/." "$ROOTFSDIR/usr/lib/modules/"
fi

echo "[*] Creating hybrid arm64 image $IMAGE_NAME (boot=${BOOT_MB}MiB, root=${ROOT_MB}MiB, diskid=0x${DISK_ID}) ..."
podman run --rm \
    -v "$WORK":/work \
    -e BOOT_MB="$BOOT_MB" -e ROOT_MB="$ROOT_MB" \
    -e DISK_ID="$DISK_ID" -e IMAGE_NAME="$IMAGE_NAME" \
    "$CROSS_IMAGE" bash -c '
set -euo pipefail
OUT=/work/out
BOOT=$OUT/boot
ROOT=$OUT/rootfs
IMG=$OUT/$IMAGE_NAME

rm -f "$OUT/boot.fat" "$OUT/root.ext4" "$IMG"

# 1) FAT32 boot/EFI filesystem, populated recursively with mtools.
truncate -s "${BOOT_MB}M" "$OUT/boot.fat"
mkfs.vfat -F 32 -n BOOT "$OUT/boot.fat" >/dev/null
mcopy -s -i "$OUT/boot.fat" "$BOOT"/* ::/

# 2) ext4 root filesystem, populated from the rootfs directory.
truncate -s "${ROOT_MB}M" "$OUT/root.ext4"
mke2fs -q -t ext4 -L rootfs -d "$ROOT" "$OUT/root.ext4"

# 3) MBR partition table with deterministic PARTUUIDs:
#    p1 FAT32 boot/ESP (PARTUUID=${DISK_ID}-01)
#    p2 ext4 rootfs    (PARTUUID=${DISK_ID}-02)
START1=2048
SIZE1=$((BOOT_MB * 2048))
START2=$((START1 + SIZE1))
TOTAL=$((1 + BOOT_MB + ROOT_MB))
truncate -s "${TOTAL}M" "$IMG"
printf "label: dos\nlabel-id: 0x%s\nunit: sectors\n\nstart=%s, size=%s, type=c, bootable\nstart=%s, type=83\n" \
    "$DISK_ID" "$START1" "$SIZE1" "$START2" | sfdisk --quiet "$IMG"

# 4) Write filesystems at their offsets.
dd if="$OUT/boot.fat"  of="$IMG" bs=1M seek=1                 conv=notrunc status=none
dd if="$OUT/root.ext4" of="$IMG" bs=1M seek=$((1 + BOOT_MB))  conv=notrunc status=none

sync
ls -lh "$IMG" "$OUT/root.ext4"
'

# Optional: embed a board-specific U-Boot binary into the 1 MiB pre-partition gap.
if [ -n "${UBOOT_BIN:-}" ]; then
    [ -f "$UBOOT_BIN" ] || { echo "error: UBOOT_BIN not found: $UBOOT_BIN"; exit 1; }
    echo "[*] Embedding U-Boot ($UBOOT_BIN at ${UBOOT_SEEK_KB} KiB) ..."
    dd if="$UBOOT_BIN" of="$OUT/$IMAGE_NAME" bs=1K seek="$UBOOT_SEEK_KB" conv=notrunc status=none
    sync
fi

echo "[*] Image ready: $OUT/$IMAGE_NAME (root PARTUUID=$ROOT_PARTUUID)"
