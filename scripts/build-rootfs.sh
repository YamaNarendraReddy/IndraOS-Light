#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Build a NATIVE arm64 Ubuntu noble rootfs on an x86_64 host.
#
# We cannot execute arm64 binaries here (no binfmt/qemu on this host), so we use
# `debootstrap --foreign`: it downloads and unpacks arm64 packages (correct
# architecture, dpkg database, apt sources) but defers package configuration.
# The deferred "second stage" runs natively on the Pi at first boot
# (see overlay/etc/init.d/rcS -> /debootstrap/debootstrap --second-stage).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$HERE/env.sh"

DEBOOTSTRAP_IMAGE="${DEBOOTSTRAP_IMAGE:-$BOOTSTRAP_IMAGE}"
MIRROR="${MIRROR:-http://ports.ubuntu.com/ubuntu-ports}"
PACKAGES="bash,busybox-static,apt,dropbear,openssh-sftp-server,openssh-client,iproute2,dhcpcd-base,wpasupplicant,iw,rfkill,wireless-regdb,kmod,ca-certificates,curl,gpgv,hostname,passwd,sudo,nano,less,file,psmisc,usbutils,i2c-tools,iputils-ping,htop,libpam-runtime,libpam-modules,dbus,avahi-daemon,ttyd,gpiod,alsa-utils"

if ! podman image exists "$DEBOOTSTRAP_IMAGE" 2>/dev/null; then
    echo "[*] Building bootstrap image ($DEBOOTSTRAP_IMAGE) ..."
    podman build --platform linux/amd64 -t "$DEBOOTSTRAP_IMAGE" -f "$PROJECT/Dockerfile.bootstrap" "$PROJECT"
fi

if [ -x "$ROOTFSDIR/debootstrap/debootstrap" ] && \
   [ "$(cat "$OUT/.rootfs.packages" 2>/dev/null || true)" = "$PACKAGES" ]; then
    echo "[*] arm64 first stage already present; skipping debootstrap."
else
echo "[*] Bootstrapping arm64 Ubuntu noble rootfs (first stage) ..."
for attempt in 1 2 3; do
    if podman run --rm \
        -v "$WORK":/work \
        -e PACKAGES="$PACKAGES" \
        -e MIRROR="$MIRROR" \
        "$DEBOOTSTRAP_IMAGE" bash -c '
set -euo pipefail
# Force IPv4 for wget: ports.ubuntu.com advertises IPv6 first and this build
# host has a broken/slow IPv6 route, which makes downloads crawl.
printf "inet4_only = on\nprefer-family = IPv4\ntries = 20\nwaitretry = 3\nread_timeout = 60\ndns_timeout = 30\nconnect_timeout = 30\nretry_connrefused = on\n" > /etc/wgetrc.indra
export WGETRC=/etc/wgetrc.indra
rm -rf /work/out/rootfs
mkdir -p /work/out/rootfs
# fakeroot lets the mknod calls debootstrap makes for /dev/null etc. succeed
# inside a rootless container (device nodes are not needed anyway: the kernel
# mounts devtmpfs on /dev at boot). dropbear/dhcpcd/ttyd/gpiod live in universe.
fakeroot debootstrap --arch=arm64 --foreign --variant=minbase \
    --components=main,universe \
    --include="$PACKAGES" \
    noble /work/out/rootfs "$MIRROR"
# busybox-static is installed during the second stage, but /sbin/init (a busybox
# symlink) must already work on the very first boot to run that second stage.
# Extract just the statically linked binary from the cached .deb.
bb=$(ls /work/out/rootfs/var/cache/apt/archives/busybox-static_*.deb | head -1)
dpkg-deb --fsys-tarfile "$bb" | tar -x -C /work/out/rootfs ./usr/bin/busybox
chmod 0755 /work/out/rootfs/usr/bin/busybox
echo "[*] debootstrap first stage complete"
' ; then
        printf '%s\n' "$PACKAGES" > "$OUT/.rootfs.packages"
        break
    fi
    echo "[!] debootstrap attempt $attempt failed; retrying ..."
    sleep 5
    [ "$attempt" -lt 3 ] || { echo "debootstrap failed"; exit 1; }
done
fi

echo "[*] Applying IndraOS-Light overlay ..."
cp -a "$PROJECT/overlay/." "$ROOTFSDIR/"
chmod 0755 "$ROOTFSDIR"/etc/init.d/* 2>/dev/null || true
chmod 0644 "$ROOTFSDIR"/etc/inittab "$ROOTFSDIR"/etc/motd "$ROOTFSDIR"/etc/mdev.conf \
           "$ROOTFSDIR"/etc/indra.conf.default "$ROOTFSDIR"/etc/profile.d/* 2>/dev/null || true
chmod 0700 "$ROOTFSDIR"/root 2>/dev/null || true
chmod 0755 "$ROOTFSDIR"/usr/sbin/policy-rc.d "$ROOTFSDIR"/usr/local/sbin/* 2>/dev/null || true

# Tools expect /etc/mtab; on modern kernels it is just /proc/self/mounts.
ln -sf /proc/self/mounts "$ROOTFSDIR/etc/mtab"
mkdir -p "$ROOTFSDIR"/{proc,sys,dev,run,tmp,boot,root/.ssh,var/log,usr/local/bin,usr/local/sbin}
chmod 1777 "$ROOTFSDIR/tmp"

# BusyBox init/getty applet links.
ln -sf /bin/busybox "$ROOTFSDIR/sbin/init"
ln -sf /bin/busybox "$ROOTFSDIR/sbin/getty"
ln -sf /bin/busybox "$ROOTFSDIR/sbin/poweroff"
ln -sf /bin/busybox "$ROOTFSDIR/sbin/reboot"
ln -sf /bin/busybox "$ROOTFSDIR/sbin/halt"

# Fix the container bind-mounted resolv.conf problem: use a normal file.
rm -f "$ROOTFSDIR/etc/resolv.conf"
printf 'nameserver 1.1.1.1\n' > "$ROOTFSDIR/etc/resolv.conf"
chmod 0644 "$ROOTFSDIR/etc/resolv.conf"

# Base files.
cat > "$ROOTFSDIR/etc/fstab" <<'EOF'
proc           /proc  proc   defaults           0 0
sysfs          /sys   sysfs  defaults           0 0
tmpfs          /tmp   tmpfs  defaults,size=64m  0 0
LABEL=BOOT     /boot  vfat   defaults,ro        0 0
EOF
printf 'indra\n' > "$ROOTFSDIR/etc/hostname"

# Make bash the root login shell and a valid shell.
if [ -f "$ROOTFSDIR/etc/passwd" ]; then
    sed -i 's|^\(root:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:\).*$|\1/bin/bash|' "$ROOTFSDIR/etc/passwd"
fi
grep -qx '/bin/bash' "$ROOTFSDIR/etc/shells" 2>/dev/null || echo '/bin/bash' >> "$ROOTFSDIR/etc/shells"

# Sync kernel modules if build-kernel.sh has already populated $OUT/modules.
if [ -d "$OUT/modules/lib/modules" ]; then
    echo "[*] Installing kernel modules into rootfs ..."
    rm -rf "$ROOTFSDIR/usr/lib/modules"
    mkdir -p "$ROOTFSDIR/usr/lib/modules"
    cp -a "$OUT/modules/lib/modules/." "$ROOTFSDIR/usr/lib/modules/"
fi

# Add updates/security sources (debootstrap only writes the release suite).
if [ -f "$ROOTFSDIR/etc/apt/sources.list" ]; then
    grep -q 'noble-updates' "$ROOTFSDIR/etc/apt/sources.list" || cat >> "$ROOTFSDIR/etc/apt/sources.list" <<EOF
deb $MIRROR noble-updates main universe multiverse restricted
deb $MIRROR noble-security main universe multiverse restricted
EOF
fi

# ---------------------------------------------------------------------------
# Raspberry Pi Wi-Fi firmware (Pi 3/Zero 2 W: 43430/43439, Pi 3+/4/CM4/5: 43455/43456).
# Newer linux-firmware dropped these blobs; Raspberry Pi keeps them here.
# ---------------------------------------------------------------------------
FW="$ROOTFSDIR/usr/lib/firmware/brcm"
BASE="https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/bookworm/debian/config/brcm80211"
mkdir -p "$FW"
echo "[*] Fetching Raspberry Pi Wi-Fi firmware (43430/43439/43455/43456) ..."
fetch_fw() {
    dst="$FW/$1"
    url="$2"
    # Remove truncated/Git-symlink placeholders from earlier builds.
    if [ -f "$dst" ] && [ "$(wc -c < "$dst")" -ge 256 ]; then
        return 0
    fi
    rm -f "$dst"
    tmp="$FW/.tmp.$1"
    if ! curl -4fsSL --retry 3 -o "$tmp" "$url"; then
        rm -f "$tmp"
        return 0
    fi
    sz=$(wc -c < "$tmp")
    if [ "$sz" -lt 256 ]; then
        target=$(tr -d '\r\n' < "$tmp")
        rm -f "$tmp"
        # Git raw URLs return symlink target paths (e.g. "brcmfmac43430-sdio.txt" or "../cypress/...").
        if [ -n "$target" ] && [ "${target#* }" = "$target" ]; then
            case "$target" in
                ../*) resolved="$(dirname "$(dirname "$url")")/${target#../}" ;;
                *)    resolved="$(dirname "$url")/$target" ;;
            esac
            if curl -4fsSL --retry 3 -o "$tmp" "$resolved" && [ "$(wc -c < "$tmp")" -ge 256 ]; then
                mv "$tmp" "$dst"
                return 0
            fi
            rm -f "$tmp"
        fi
        return 0
    fi
    mv "$tmp" "$dst"
}
# 43430 (Pi 3B, Zero 2 W)
fetch_fw "brcmfmac43430-sdio.bin"      "$BASE/cypress/cyfmac43430-sdio.bin"
fetch_fw "brcmfmac43430-sdio.clm_blob" "$BASE/cypress/cyfmac43430-sdio.clm_blob"
fetch_fw "brcmfmac43430-sdio.txt"      "$BASE/brcm/brcmfmac43430-sdio.txt"
for board in raspberrypi,3-model-b raspberrypi,model-zero-2-w; do
    fetch_fw "brcmfmac43430-sdio.$board.txt" "$BASE/brcm/brcmfmac43430-sdio.$board.txt"
    for ext in bin txt clm_blob; do
        [ -f "$FW/brcmfmac43430-sdio.$ext" ] && [ ! -f "$FW/brcmfmac43430-sdio.$board.$ext" ] && \
            cp "$FW/brcmfmac43430-sdio.$ext" "$FW/brcmfmac43430-sdio.$board.$ext" || true
    done
done
# 43439 (newer Zero 2 W revisions)
fetch_fw "brcmfmac43439-sdio.bin"      "$BASE/cypress/cyfmac43439-sdio.bin"
fetch_fw "brcmfmac43439-sdio.clm_blob" "$BASE/cypress/cyfmac43439-sdio.clm_blob"
fetch_fw "brcmfmac43439-sdio.txt"      "$BASE/brcm/brcmfmac43439-sdio.txt"
# 43455 (Pi 3B+, 3A+, 4B, CM4, 5, 500)
fetch_fw "brcmfmac43455-sdio.bin"      "$BASE/cypress/cyfmac43455-sdio-standard.bin"
fetch_fw "brcmfmac43455-sdio.clm_blob" "$BASE/cypress/cyfmac43455-sdio.clm_blob"
fetch_fw "brcmfmac43455-sdio.txt"      "$BASE/brcm/brcmfmac43455-sdio.txt"
for board in raspberrypi,3-model-b-plus raspberrypi,3-model-a-plus \
             raspberrypi,4-model-b raspberrypi,4-compute-module \
             raspberrypi,5-model-b raspberrypi,5-compute-module raspberrypi,500; do
    fetch_fw "brcmfmac43455-sdio.$board.txt" "$BASE/brcm/brcmfmac43455-sdio.$board.txt"
    for ext in bin clm_blob txt; do
        [ -f "$FW/brcmfmac43455-sdio.$ext" ] && [ ! -f "$FW/brcmfmac43455-sdio.$board.$ext" ] && \
            cp "$FW/brcmfmac43455-sdio.$ext" "$FW/brcmfmac43455-sdio.$board.$ext" || true
    done
done
# 43456 (Pi 400 / some CM4)
fetch_fw "brcmfmac43456-sdio.bin"      "$BASE/brcm/brcmfmac43456-sdio.bin"
fetch_fw "brcmfmac43456-sdio.clm_blob" "$BASE/brcm/brcmfmac43456-sdio.clm_blob"
fetch_fw "brcmfmac43456-sdio.txt"      "$BASE/brcm/brcmfmac43456-sdio.txt"
for board in raspberrypi,400 raspberrypi,4-compute-module; do
    for ext in bin clm_blob txt; do
        fetch_fw "brcmfmac43456-sdio.$board.$ext" "$BASE/brcm/brcmfmac43456-sdio.$board.$ext"
    done
done

# Install Indrad Web Desktop daemon (build first if missing).
[ -x "$OUT/indrad" ] || "$HERE/build-web.sh"
install -m 0755 "$OUT/indrad" "$ROOTFSDIR/usr/local/sbin/indrad"

# Install the ROS 2 helper on the target.
install -m 0755 "$PROJECT/scripts/indra-install-ros2" "$ROOTFSDIR/usr/local/bin/indra-install-ros2"

echo "[*] Rootfs size (first stage):"
du -sh "$ROOTFSDIR"
tar -C "$ROOTFSDIR" -czf "$OUT/rootfs.tar.gz" .
ls -lh "$OUT/rootfs.tar.gz"
echo "[*] Rootfs first stage done (package configuration runs on first Pi boot)."
