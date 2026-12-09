#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Build the aarch64 cross image (once) and the universal arm64 kernel Image,
# all arm64 DTBs, and stripped kernel modules.
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

if ! podman image exists "$CROSS_IMAGE" 2>/dev/null || \
   ! podman run --rm "$CROSS_IMAGE" sh -c 'command -v aarch64-linux-gnu-g++ >/dev/null 2>&1'; then
    echo "[*] Building cross toolchain image ($CROSS_IMAGE) ..."
    podman build --platform linux/amd64 -t "$CROSS_IMAGE" -f "$PROJECT/Dockerfile.cross" "$PROJECT"
fi

mkdir -p "$WORK/kernel"
cd "$WORK/kernel"
if [ ! -d "linux-$KERNEL_VER" ]; then
    if [ ! -f "linux-$KERNEL_VER.tar.xz" ]; then
        echo "[*] Downloading Linux $KERNEL_VER ..."
        curl -fL --retry 3 --retry-delay 5 -o "linux-$KERNEL_VER.tar.xz" "$KERNEL_URL"
    fi
    echo "[*] Extracting Linux $KERNEL_VER ..."
    tar -xf "linux-$KERNEL_VER.tar.xz"
fi

echo "[*] Configuring and building universal arm64 kernel, DTBs, and modules ..."
podman run --rm \
    -v "$WORK":/work \
    -v "$PROJECT":/project:ro \
    -w "/work/kernel/linux-$KERNEL_VER" \
    "$CROSS_IMAGE" bash -c '
set -euo pipefail
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- defconfig
cat /project/kernel/indra.config >> .config
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig
echo "[*] Verifying critical kernel options ..."
missing=0
for sym in \
    CONFIG_EFI=y CONFIG_EFI_STUB=y CONFIG_EFIVAR_FS=y \
    CONFIG_MMC=y CONFIG_MMC_BLOCK=y CONFIG_MMC_SDHCI_IPROC=y \
    CONFIG_PCI=y CONFIG_PCIE_BRCMSTB=y CONFIG_BLK_DEV_NVME=y \
    CONFIG_USB=y CONFIG_USB_DWC2=y CONFIG_USB_DWC3=y CONFIG_USB_STORAGE=y \
    CONFIG_USB_XHCI_HCD=y CONFIG_USB_XHCI_PCI=y CONFIG_USB_XHCI_PCI_RENESAS=y \
    CONFIG_USB_USBNET=y CONFIG_USB_NET_AX8817X=y CONFIG_USB_NET_AX88179_178A=y \
    CONFIG_USB_NET_CDCETHER=y CONFIG_USB_NET_CDC_NCM=y CONFIG_USB_NET_RNDIS_HOST=y \
    CONFIG_USB_NET_SMSC95XX=y CONFIG_USB_RTL8152=y CONFIG_RTL8XXXU=y \
    CONFIG_RASPBERRYPI_FIRMWARE=y CONFIG_GPIO_RASPBERRYPI_EXP=y \
    CONFIG_GPIOLIB=y CONFIG_GPIO_CDEV=y CONFIG_NEW_LEDS=y CONFIG_LEDS_CLASS=y \
    CONFIG_LEDS_GPIO=y CONFIG_LEDS_TRIGGERS=y CONFIG_LEDS_TRIGGER_HEARTBEAT=y \
    CONFIG_LEDS_TRIGGER_TIMER=y \
    CONFIG_IP_MULTICAST=y CONFIG_UNIX98_PTYS=y \
    CONFIG_EXT4_FS=y CONFIG_VFAT_FS=y CONFIG_DEVTMPFS=y CONFIG_DEVTMPFS_MOUNT=y \
    CONFIG_SERIAL_AMBA_PL011=y CONFIG_SERIAL_AMBA_PL011_CONSOLE=y \
    CONFIG_SERIAL_8250=y CONFIG_SERIAL_8250_CONSOLE=y \
    CONFIG_CFG80211=y CONFIG_MAC80211=y CONFIG_BRCMFMAC=y CONFIG_BRCMFMAC_SDIO=y \
    CONFIG_BRCMUTIL=y CONFIG_VIRTIO_BLK=y CONFIG_VIRTIO_NET=y; do
    if ! grep -qx "$sym" .config; then
        echo "ERROR: missing $sym"; missing=1
    fi
done
[ "$missing" -eq 0 ] || { echo "Kernel config incomplete"; exit 1; }

make -j"$(nproc)" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- Image dtbs modules

rm -rf /work/out/dtbs /work/out/modules
mkdir -p /work/out/boot /work/out/dtbs /work/out/modules

cp arch/arm64/boot/Image /work/out/boot/kernel8.img
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- INSTALL_DTBS_PATH=/work/out/dtbs dtbs_install
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- INSTALL_MOD_PATH=/work/out/modules INSTALL_MOD_STRIP=1 modules_install

# Remove host build/source symlinks from modules tree.
rm -f /work/out/modules/lib/modules/*/build /work/out/modules/lib/modules/*/source

# If rootfs already exists, keep /usr/lib/modules in sync (preserving /lib -> usr/lib).
if [ -d /work/out/rootfs/usr ]; then
    rm -rf /work/out/rootfs/usr/lib/modules
    mkdir -p /work/out/rootfs/usr/lib/modules
    cp -a /work/out/modules/lib/modules/. /work/out/rootfs/usr/lib/modules/
fi

echo "[*] Kernel image + DTB/module counts:"
ls -lh /work/out/boot/kernel8.img
echo "DTBs installed: $(find /work/out/dtbs -name "*.dtb" | wc -l)"
du -sh /work/out/dtbs /work/out/modules
'
echo "[*] Kernel build done."
