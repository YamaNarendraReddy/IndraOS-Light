#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# One-shot build: kernel (+ dtbs & modules) -> Indrad -> rootfs -> hybrid boot -> disk image.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$HERE/env.sh"

"$HERE/build-kernel.sh"
"$HERE/build-web.sh"
"$HERE/build-rootfs.sh"
"$HERE/build-boot.sh"
"$HERE/build-image.sh"

echo
echo "=================================================================="
echo " IndraOS-Light build complete (universal aarch64)"
echo "   disk image : $OUT/$IMAGE_NAME"
echo "   Indrad      : $OUT/indrad"
echo "   rootfs     : $OUT/rootfs.tar.gz"
echo "   boot dir   : $BOOTDIR"
echo
echo " Flash:  sudo dd if=$OUT/$IMAGE_NAME of=/dev/sdX bs=4M status=progress conv=fsync"
echo " Or use Raspberry Pi Imager -> 'Use custom' with the .img"
echo " Edit network/ssh/web settings: mount the FAT partition (LABEL=BOOT) and edit indra.conf"
echo "=================================================================="
