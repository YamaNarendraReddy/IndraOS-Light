#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Cross-compile the C++17 Indrad backend (with embedded IndraOS-Light Web-Native Desktop UI).
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

if ! podman image exists "$CROSS_IMAGE" 2>/dev/null || \
   ! podman run --rm "$CROSS_IMAGE" sh -c 'command -v aarch64-linux-gnu-g++ >/dev/null 2>&1'; then
    echo "[*] Building cross toolchain image ($CROSS_IMAGE) ..."
    podman build --platform linux/amd64 -t "$CROSS_IMAGE" -f "$PROJECT/Dockerfile.cross" "$PROJECT"
fi

echo "[*] Cross-compiling Indrad (C++17 aarch64) ..."
podman run --rm \
    -v "$PROJECT":/project:ro \
    -v "$WORK":/work \
    "$CROSS_IMAGE" bash -c '
set -euo pipefail
mkdir -p /work/build-indrad /work/out
rm -rf /work/build-indrad/*
cp -a /project/src/indrad/. /work/build-indrad/
make -C /work/build-indrad CXX=aarch64-linux-gnu-g++ clean all
cp /work/build-indrad/indrad /work/out/indrad
file /work/out/indrad
ls -lh /work/out/indrad
'
echo "[*] Indrad binary ready: $OUT/indrad"
