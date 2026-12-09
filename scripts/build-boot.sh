#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Assemble the hybrid FAT32 boot partition:
#   1. Raspberry Pi 3/4/5/Zero 2 W firmware + DTBs + config.txt/cmdline.txt
#   2. UEFI arm64: /EFI/BOOT/BOOTAA64.EFI (systemd-boot) + /loader/*
#   3. U-Boot SBCs: /extlinux/extlinux.conf + /dtbs/<vendor>/*.dtb
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

mkdir -p "$BOOTDIR" "$BOOTDIR/EFI/BOOT" "$BOOTDIR/loader/entries" "$BOOTDIR/extlinux" "$BOOTDIR/dtbs"

echo "[*] Fetching Raspberry Pi boot firmware (Pi 3/4/Zero 2 W) ..."
for f in bootcode.bin start.elf fixup.dat start_cd.elf fixup_cd.dat \
         start4.elf fixup4.dat start4cd.elf fixup4cd.dat; do
    if [ ! -s "$BOOTDIR/$f" ]; then
        curl -4fL --retry 3 --retry-delay 5 -o "$BOOTDIR/$f" "$FIRMWARE_REPO/$f"
    fi
done

echo "[*] Installing UEFI bootloader (systemd-bootaa64.efi -> EFI/BOOT/BOOTAA64.EFI) ..."
mkdir -p "$CACHEDIR"
if [ ! -s "$CACHEDIR/systemd-bootaa64.efi" ]; then
    # Do not parse the full universe Packages.gz (~19 MB, slow on
    # ports.ubuntu.com). The small pool directory listing gives the exact
    # filename; the package page is a fallback.
    deb_name=$(curl -4fsSL --connect-timeout 10 --max-time 90 --retry 3 --retry-delay 2 \
            "$MIRROR/pool/universe/s/systemd/" 2>/dev/null \
        | grep -o 'systemd-boot-efi_255\.[^"<>]*_arm64\.deb' | sort -uV | tail -1 || true)
    if [ -z "$deb_name" ]; then
        deb_name=$(curl -4fsSL --connect-timeout 10 --max-time 30 --retry 3 --retry-delay 2 \
                "https://packages.ubuntu.com/noble/arm64/systemd-boot-efi/download" 2>/dev/null \
            | grep -o 'systemd-boot-efi_[^"<>]*_arm64\.deb' | head -1 || true)
    fi
    [ -n "$deb_name" ] || { echo "error: could not locate systemd-boot-efi"; exit 1; }
    echo "    fetching $deb_name"
    curl -4fsSL --connect-timeout 10 --max-time 180 --retry 3 --retry-delay 2 \
        -o "$CACHEDIR/systemd-boot-efi.deb" \
        "$MIRROR/pool/universe/s/systemd/$deb_name"
    dpkg-deb --fsys-tarfile "$CACHEDIR/systemd-boot-efi.deb" \
        | tar -xO ./usr/lib/systemd/boot/efi/systemd-bootaa64.efi > "$CACHEDIR/systemd-bootaa64.efi"
    [ -s "$CACHEDIR/systemd-bootaa64.efi" ] || { echo "error: failed to extract systemd-bootaa64.efi"; exit 1; }
fi
cp "$CACHEDIR/systemd-bootaa64.efi" "$BOOTDIR/EFI/BOOT/BOOTAA64.EFI"

echo "[*] Installing all arm64 DTBs + Pi firmware DTB aliases ..."
if [ -d "$OUT/dtbs" ]; then
    rm -rf "$BOOTDIR/dtbs"
    mkdir -p "$BOOTDIR/dtbs"
    cp -a "$OUT/dtbs/." "$BOOTDIR/dtbs/"
    if [ -d "$OUT/dtbs/broadcom" ]; then
        cp -f "$OUT/dtbs/broadcom/"*.dtb "$BOOTDIR/" 2>/dev/null || true
    fi
fi

# Raspberry Pi GPU firmware looks for bcm2710-* names on Pi 3 / Zero 2 W / CM3
# and bcm2711-rpi-cm4.dtb on CM4, whereas mainline Linux names them bcm2837-* / cm4-io.
alias_dtb() {
    if [ -f "$BOOTDIR/$1" ] && [ ! -f "$BOOTDIR/$2" ]; then
        cp "$BOOTDIR/$1" "$BOOTDIR/$2"
    fi
}
alias_dtb bcm2837-rpi-3-b.dtb      bcm2710-rpi-3-b.dtb
alias_dtb bcm2837-rpi-3-b-plus.dtb bcm2710-rpi-3-b-plus.dtb
alias_dtb bcm2837-rpi-3-a-plus.dtb bcm2710-rpi-3-a-plus.dtb
alias_dtb bcm2837-rpi-zero-2-w.dtb bcm2710-rpi-zero-2-w.dtb
alias_dtb bcm2837-rpi-cm3-io3.dtb  bcm2710-rpi-cm3.dtb
alias_dtb bcm2711-rpi-cm4-io.dtb   bcm2711-rpi-cm4.dtb
alias_dtb bcm2710-rpi-3-b.dtb      bcm2837-rpi-3-b.dtb

# Raspberry Pi configs (always sync config.txt; preserve user's edited indra.conf if present).
cp "$PROJECT/config/boot/config.txt" "$BOOTDIR/config.txt"
[ -f "$BOOTDIR/indra.conf" ]  || cp "$PROJECT/config/boot/indra.conf"  "$BOOTDIR/indra.conf"
sed "s/PARTUUID=[^ ]*/PARTUUID=$ROOT_PARTUUID/" \
    "$PROJECT/config/boot/cmdline.txt" > "$BOOTDIR/cmdline.txt"

# UEFI systemd-boot configuration (acpi/dt provided by UEFI firmware).
cat > "$BOOTDIR/loader/loader.conf" <<'EOF'
default indra.conf
timeout 1
console-mode keep
EOF

cat > "$BOOTDIR/loader/entries/indra.conf" <<EOF
title   IndraOS-Light (aarch64)
linux   /kernel8.img
options root=PARTUUID=${ROOT_PARTUUID} rootfstype=ext4 rootwait rw fsck.repair=yes
EOF

# U-Boot extlinux configuration (resolves /dtbs/${fdtfile} automatically).
cat > "$BOOTDIR/extlinux/extlinux.conf" <<EOF
DEFAULT indra
TIMEOUT 10
MENU TITLE IndraOS-Light (aarch64)

LABEL indra
    MENU LABEL IndraOS-Light (aarch64)
    KERNEL /kernel8.img
    FDTDIR /dtbs
    APPEND root=PARTUUID=${ROOT_PARTUUID} rootfstype=ext4 rootwait rw fsck.repair=yes
EOF

echo "[*] Boot partition contents:"
ls -lh "$BOOTDIR"
echo "DTBs in /boot/dtbs: $(find "$BOOTDIR/dtbs" -name '*.dtb' | wc -l)"
