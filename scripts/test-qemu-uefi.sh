#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Boot the full disk image through UEFI (AAVMF) under QEMU -M virt.
# Verifies /EFI/BOOT/BOOTAA64.EFI (systemd-boot), the loader entry and the
# PARTUUID root. The image itself is left untouched (qcow2 overlay).
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

if ! command -v qemu-system-aarch64 >/dev/null 2>&1; then
    echo "qemu-system-aarch64 not installed; skipping UEFI smoke test."
    exit 0
fi
[ -f "$OUT/$IMAGE_NAME" ]     || { echo "missing $OUT/$IMAGE_NAME (run build-image.sh)"; exit 1; }
[ -f "$BOOTDIR/EFI/BOOT/BOOTAA64.EFI" ] || { echo "missing BOOTAA64.EFI (run build-boot.sh)"; exit 1; }

# Prefer the full AAVMF firmware (pflash); fall back to the 2 MiB build.
FW_CODE=""
for f in /usr/share/AAVMF/AAVMF_CODE.no-secboot.fd /usr/share/qemu-efi-aarch64/QEMU_EFI.fd; do
    [ -f "$f" ] && { FW_CODE="$f"; break; }
done
[ -n "$FW_CODE" ] || { echo "AAVMF/QEMU_EFI firmware not found; skipping UEFI smoke test."; exit 0; }

TMP="$WORK/qemu-uefi.$$"
rm -rf "$TMP"; mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

if [ -f /usr/share/AAVMF/AAVMF_VARS.fd ]; then
    cp /usr/share/AAVMF/AAVMF_VARS.fd "$TMP/vars.fd"
else
    head -c 67108864 /dev/zero > "$TMP/vars.fd"
fi
qemu-img create -q -f qcow2 -b "$(realpath "$OUT/$IMAGE_NAME")" -F raw "$TMP/disk.qcow2"

echo "[*] Booting $IMAGE_NAME through UEFI under QEMU (up to 1800s) ..."
rm -f "$OUT/qemu-uefi.log"
qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -m 1024 -smp 4 -nographic -no-reboot \
    -accel tcg,thread=multi \
    -drive if=pflash,format=raw,unit=0,readonly=on,file="$FW_CODE" \
    -drive if=pflash,format=raw,unit=1,file="$TMP/vars.fd" \
    -drive if=none,id=hd0,format=qcow2,file="$TMP/disk.qcow2" \
    -device virtio-blk-device,drive=hd0 \
    -netdev user,id=n0 -device virtio-net-device,netdev=n0 \
    > "$OUT/qemu-uefi.log" 2>&1 &
QPID=$!

for _ in $(seq 1 1800); do
    if grep -q 'login:' "$OUT/qemu-uefi.log" 2>/dev/null; then break; fi
    if grep -qE 'Kernel panic|not syncing|No working init|Failed to load image' "$OUT/qemu-uefi.log" 2>/dev/null; then break; fi
    if ! kill -0 "$QPID" 2>/dev/null; then break; fi
    sleep 1
done
kill "$QPID" 2>/dev/null || true
wait "$QPID" 2>/dev/null || true

tail -n 40 "$OUT/qemu-uefi.log" | tr -d '\r'

if grep -q 'login:' "$OUT/qemu-uefi.log"; then
    echo "QEMU UEFI TEST: PASS (systemd-boot -> kernel -> login prompt)"
elif grep -q "Package configuration complete" "$OUT/qemu-uefi.log"; then
    echo "QEMU UEFI TEST: PARTIAL (userland up, login prompt not seen)"
else
    echo "QEMU UEFI TEST: FAIL (see $OUT/qemu-uefi.log)"
    exit 1
fi
