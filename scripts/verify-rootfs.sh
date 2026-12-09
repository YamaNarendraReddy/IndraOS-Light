#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Sanity-check the built arm64 rootfs directory without executing arm64 code.
#
# NOTE: this checks the *foreign first stage* image. Most non-essential
# packages (busybox-static, dropbear, dhcpcd, wpa_supplicant, dbus, avahi-daemon,
# ttyd, gpiod, alsa-utils, ...) are only unpacked/configured by
# /debootstrap/debootstrap --second-stage on the Pi's first boot. Before that
# point their .debs must be present in the apt cache.
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

R="$ROOTFSDIR"
[ -d "$R/etc" ] || { echo "missing $R/etc (run build-rootfs.sh)"; exit 1; }

fail=0
check_file() {
    if [ -e "$R/$1" ]; then
        printf '  ok   %-46s %s\n' "$1" "$(stat -c '%A' "$R/$1" 2>/dev/null)"
    else
        printf '  FAIL %-46s missing\n' "$1"; fail=1
    fi
}
check_deb() {
    if compgen -G "$R/var/cache/apt/archives/$1_*.deb" >/dev/null; then
        printf '  ok   %-46s cached\n' "$1"
    else
        printf '  FAIL %-46s .deb missing from cache\n' "$1"; fail=1
    fi
}

echo "===== first-stage executables (needed before second stage) ====="
check_file bin/sh
check_file bin/bash
check_file bin/busybox           # pre-extracted: first-boot PID 1
check_file sbin/init
check_file sbin/getty
check_file usr/bin/dpkg
check_file usr/sbin/chpasswd
check_file usr/bin/passwd
check_file etc/pam.d/chpasswd
check_file usr/lib/aarch64-linux-gnu/security/pam_unix.so

echo "===== IndraOS-Light overlay & binaries ====="
for f in etc/inittab etc/fstab etc/motd etc/mdev.conf etc/indra.conf.default \
         etc/init.d/rcS etc/init.d/indra-config etc/init.d/network \
         etc/init.d/sshd etc/init.d/time etc/init.d/mdns etc/init.d/indrad \
         etc/init.d/extras etc/profile.d/indra.sh usr/sbin/policy-rc.d \
         usr/local/sbin/indra-console usr/local/sbin/indra-vt \
         usr/local/sbin/indra-led usr/local/sbin/indra-usbnet \
         usr/local/sbin/indra-wifi-watch \
         usr/local/sbin/indrad usr/local/bin/indra-install-ros2; do
    check_file "$f"
done

if grep -q '^LABEL=BOOT[[:space:]]' "$R/etc/fstab"; then
    printf '  ok   %-46s LABEL=BOOT\n' "etc/fstab (/boot)"
else
    printf '  FAIL %-46s missing LABEL=BOOT\n' "etc/fstab (/boot)"; fail=1
fi

if [ "$(cat "$R/etc/hostname" 2>/dev/null || true)" = "indra" ]; then
    printf '  ok   %-46s indra\n' "etc/hostname"
else
    printf '  FAIL %-46s expected indra\n' "etc/hostname"; fail=1
fi

echo "===== kernel modules ====="
if compgen -G "$R/usr/lib/modules/*/modules.dep.bin" >/dev/null; then
    kdir=$(dirname "$(compgen -G "$R/usr/lib/modules/*/modules.dep.bin" | head -1)")
    printf '  ok   %-46s %s\n' "usr/lib/modules/$(basename "$kdir")" \
        "$(find "$kdir" -name '*.ko*' | wc -l) modules"
else
    printf '  FAIL %-46s modules.dep.bin missing (run build-kernel.sh)\n' "usr/lib/modules"; fail=1
fi

echo "===== debootstrap second stage ====="
check_file debootstrap/debootstrap
check_file debootstrap/debpaths
if [ -f "$R/debootstrap/debpaths" ]; then
    echo "  debs pre-downloaded: $(wc -l < "$R/debootstrap/debpaths")"
fi

echo "===== packages installed by second stage (must be cached) ====="
for p in busybox-static apt dropbear dropbear-bin openssh-sftp-server iproute2 \
         dhcpcd-base wpasupplicant iw rfkill wireless-regdb kmod \
         ca-certificates curl gpgv ubuntu-keyring sudo nano less file \
         psmisc usbutils i2c-tools iputils-ping htop \
         libpam-modules libpam-runtime \
         dbus dbus-daemon avahi-daemon ttyd gpiod libgpiod2t64 alsa-utils; do
    check_deb "$p"
done

echo "===== Pi Wi-Fi firmware (3/Zero2W/4/5) ====="
for f in brcmfmac43430-sdio.bin brcmfmac43430-sdio.txt \
         brcmfmac43430-sdio.clm_blob \
         brcmfmac43430-sdio.raspberrypi,3-model-b.txt \
         brcmfmac43439-sdio.bin brcmfmac43439-sdio.txt \
         brcmfmac43455-sdio.bin brcmfmac43455-sdio.txt \
         brcmfmac43455-sdio.raspberrypi,4-model-b.txt \
         brcmfmac43456-sdio.bin brcmfmac43456-sdio.txt; do
    check_file "lib/firmware/brcm/$f"
    if [ -f "$R/lib/firmware/brcm/$f" ] && [ "$(wc -c < "$R/lib/firmware/brcm/$f")" -lt 256 ]; then
        printf '  FAIL %-46s git-symlink placeholder (%s bytes)\n' "lib/firmware/brcm/$f" "$(wc -c < "$R/lib/firmware/brcm/$f")"
        fail=1
    fi
done

echo "===== dpkg state (empty is expected before second stage) ====="
if [ -f "$R/var/lib/dpkg/status" ]; then
    echo "  packages registered: $(grep -c '^Package: ' "$R/var/lib/dpkg/status" || true)"
else
    echo "  FAIL /var/lib/dpkg/status missing"; fail=1
fi
# base-passwd's postinst creates these during the second stage. Their absence
# now is normal and is why nothing may log in until first-boot setup finishes.
for f in etc/passwd etc/group etc/shadow; do
    [ -e "$R/$f" ] && echo "  note $f already present" || \
        echo "  note $f is created by the second stage"
done

echo "===== architecture (should be aarch64) ====="
if [ -e "$R/bin/bash" ]; then
    file "$R/bin/bash" | sed 's/^/  /'
    file "$R/bin/bash" | grep -q 'aarch64' || { echo "  FAIL not aarch64"; fail=1; }
fi
if [ -e "$R/usr/local/sbin/indrad" ]; then
    file "$R/usr/local/sbin/indrad" | sed 's/^/  /'
    file "$R/usr/local/sbin/indrad" | grep -q 'aarch64' || { echo "  FAIL Indrad not aarch64"; fail=1; }
fi
if [ -e "$R/bin/busybox" ]; then
    file "$R/bin/busybox" | grep -q 'statically linked' || {
        echo "  FAIL bin/busybox is not static"; fail=1; }
fi
if [ -e "$R/sbin/init" ] && [ ! -L "$R/sbin/init" ]; then
    echo "  FAIL sbin/init is not a symlink to busybox"; fail=1
fi

echo
if [ "$fail" = 0 ]; then
    echo "ROOTFS CHECK: PASS (first stage; second stage runs on the Pi)"
else
    echo "ROOTFS CHECK: FAIL (see above)"
    exit 1
fi
