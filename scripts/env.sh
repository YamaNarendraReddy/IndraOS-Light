#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Shared build environment for IndraOS-Light (universal aarch64).
# All heavy work runs inside rootless podman containers, so no sudo is needed.

PROJECT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${WORK:-$PROJECT/work}"

KERNEL_VER="${KERNEL_VER:-6.18.67}"
KERNEL_SERIES="${KERNEL_SERIES:-v6.x}"
KERNEL_URL="${KERNEL_URL:-https://cdn.kernel.org/pub/linux/kernel/${KERNEL_SERIES}/linux-${KERNEL_VER}.tar.xz}"

CROSS_IMAGE="${CROSS_IMAGE:-localhost/indra-cross:latest}"
BOOTSTRAP_IMAGE="${BOOTSTRAP_IMAGE:-localhost/indra-bootstrap:latest}"
ROOTFS_IMAGE="${ROOTFS_IMAGE:-localhost/indra-rootfs:latest}"

MIRROR="${MIRROR:-http://ports.ubuntu.com/ubuntu-ports}"
FIRMWARE_REPO="${FIRMWARE_REPO:-https://raw.githubusercontent.com/raspberrypi/firmware/master/boot}"

# SD/disk image geometry (MiB) and deterministic MBR disk ID ("INDR").
BOOT_MB="${BOOT_MB:-256}"
ROOT_MB="${ROOT_MB:-2560}"
DISK_ID="${DISK_ID:-494e4452}"
BOOT_PARTUUID="${DISK_ID}-01"
ROOT_PARTUUID="${DISK_ID}-02"
IMAGE_NAME="${IMAGE_NAME:-indra-arm64.img}"

# Optional raw U-Boot binary to embed into the 1 MiB pre-partition gap.
UBOOT_BIN="${UBOOT_BIN:-}"
UBOOT_SEEK_KB="${UBOOT_SEEK_KB:-32}"

OUT="$WORK/out"
BOOTDIR="$OUT/boot"
ROOTFSDIR="$OUT/rootfs"
CACHEDIR="$WORK/cache"

export PROJECT WORK KERNEL_VER KERNEL_SERIES KERNEL_URL CROSS_IMAGE BOOTSTRAP_IMAGE \
       ROOTFS_IMAGE MIRROR FIRMWARE_REPO BOOT_MB ROOT_MB DISK_ID BOOT_PARTUUID \
       ROOT_PARTUUID IMAGE_NAME UBOOT_BIN UBOOT_SEEK_KB OUT BOOTDIR ROOTFSDIR CACHEDIR

mkdir -p "$WORK" "$OUT" "$BOOTDIR" "$ROOTFSDIR" "$CACHEDIR"
