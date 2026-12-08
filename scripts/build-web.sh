#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Cross-compile the C++17 korad backend (with embedded KoraOS Web-Native Desktop UI).
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

if ! podman image exists "$CROSS_IMAGE" 2>/dev/null || \
   ! podman run --rm "$CROSS_IMAGE" sh -c 'command -v aarch64-linux-gnu-g++ >/dev/null 2>&1'; then
    echo "[*] Building cross toolchain image ($CROSS_IMAGE) ..."
    podman build --platform linux/amd64 -t "$CROSS_IMAGE" -f "$PROJECT/Dockerfile.cross" "$PROJECT"
fi

echo "[*] Cross-compiling korad (C++17 aarch64) ..."
podman run --rm \
    -v "$PROJECT":/project:ro \
    -v "$WORK":/work \
    "$CROSS_IMAGE" bash -c '
set -euo pipefail
mkdir -p /work/build-korad /work/out
rm -rf /work/build-korad/*
cp -a /project/src/korad/. /work/build-korad/
make -C /work/build-korad CXX=aarch64-linux-gnu-g++ clean all
cp /work/build-korad/korad /work/out/korad
file /work/out/korad
ls -lh /work/out/korad
'
echo "[*] korad binary ready: $OUT/korad"
