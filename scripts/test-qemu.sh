#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Boot the built kernel + rootfs under QEMU (aarch64 virt) as a smoke test.
# This does NOT emulate the Pi hardware; it verifies kernel + userland boot.
set -euo pipefail
if [ "${1:-}" = "--uefi" ]; then
    exec "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/test-qemu-uefi.sh"
fi
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

if ! command -v qemu-system-aarch64 >/dev/null 2>&1; then
    echo "qemu-system-aarch64 not installed; skipping smoke test."
    exit 0
fi
[ -f "$BOOTDIR/kernel8.img" ] || { echo "missing kernel8.img"; exit 1; }
[ -f "$OUT/root.ext4" ]      || { echo "missing root.ext4 (run build-image.sh)"; exit 1; }

echo "[*] Booting under QEMU (up to 1800s; the first boot configures packages) ..."
rm -f "$OUT/qemu.log"
qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -m 1024 -smp 4 -nographic -no-reboot \
    -accel tcg,thread=multi \
    -kernel "$BOOTDIR/kernel8.img" \
    -drive file="$OUT/root.ext4",format=raw,if=none,id=hd0 \
    -device virtio-blk-device,drive=hd0 \
    -append "console=ttyAMA0 root=/dev/vda rw rootwait init=/sbin/init" \
    -netdev user,id=n0 -device virtio-net-device,netdev=n0 \
    > "$OUT/qemu.log" 2>&1 &
QPID=$!

# Stop as soon as we have a login prompt (or QEMU/panic died), not after the
# full timeout: the first boot's package configuration is slow under emulation.
for _ in $(seq 1 1800); do
    if grep -q 'login:' "$OUT/qemu.log" 2>/dev/null; then break; fi
    if grep -qE 'Kernel panic|not syncing|No working init' "$OUT/qemu.log" 2>/dev/null; then break; fi
    if ! kill -0 "$QPID" 2>/dev/null; then break; fi
    sleep 1
done
kill "$QPID" 2>/dev/null || true
wait "$QPID" 2>/dev/null || true

tail -n 40 "$OUT/qemu.log" | tr -d '\r'

if grep -q 'login:' "$OUT/qemu.log"; then
    echo "QEMU SMOKE TEST: PASS (login prompt reached)"
elif grep -q "Package configuration complete" "$OUT/qemu.log"; then
    echo "QEMU SMOKE TEST: PARTIAL (userland up, login prompt not seen)"
else
    echo "QEMU SMOKE TEST: FAIL (see $OUT/qemu.log)"
    exit 1
fi
