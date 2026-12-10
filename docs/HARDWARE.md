# Hardware notes — Universal aarch64 Boards

> [!TIP]
> **Headless by design.** No HDMI monitor, USB keyboard, or mouse is needed. After first boot, open **`http://indra.local`** (or the board's IP address) from a **laptop or phone** and use the full **Maya** desktop in the browser.

## Supported boot paths

| Target family | Boot mechanism | Notes |
|---|---|---|
| Raspberry Pi 3B / 3B+ / 3A+ / Zero 2 W / CM3 | `bootcode.bin` → `start.elf` + `config.txt` | Auto-selects `bcm2710-*.dtb` / `bcm2837-*.dtb`; Pi 3B has no built-in Ethernet (USB NICs supported), Pi 3B+ uses `lan78xx` |
| Raspberry Pi 4B / 400 / CM4 | `start4.elf` + `config.txt` | Auto-selects `bcm2711-*.dtb`; `bcmgenet` Gigabit Ethernet + PCIe/VL805 USB 3.0 built in |
| Raspberry Pi 5 / 500 / CM5 | SPI EEPROM + `config.txt` (`kernel=kernel8.img`) | 4 KB page kernel (`kernel8.img`) + `bcm2712-*.dtb` + RP1 + NVMe built in |
| UEFI / SystemReady / ARM64 VMs | `/EFI/BOOT/BOOTAA64.EFI` (`systemd-boot`) | Uses UEFI ACPI or FDT automatically (`/loader/entries/indra.conf`) |
| U-Boot SBCs (Rockchip, Allwinner, Amlogic, i.MX, etc.) | `/extlinux/extlinux.conf` + `/dtbs/<vendor>/*.dtb` | Uses U-Boot on SPI/eMMC, or embed a board U-Boot in the 1 MiB pre-partition gap via `UBOOT_BIN=... UBOOT_SEEK_KB=... ./scripts/build-image.sh` |

## Power & ACT LED signaling (SBCs)

* Use a **5 V / 2.5 A+** supply (5 V / 3 A+ for Pi 4, 5 V / 5 A USB-C PD for Pi 5). Under-voltage causes random USB/Wi-Fi/SD dropouts.
* Brownouts look like “SSH disconnects under load”. Check `dmesg` or the Maya Web Desktop power status pill (`get_throttled`) for under-voltage alerts.
* **ACT LED signaling (`indra-led`):** blinks **`heartbeat`** during boot and first-boot package configuration, then switches to **solid ON** once networking, mDNS (`indra.local`), SSH, and Indrad are ready.

## Serial console (recommended for first boot)

* **Raspberry Pi 3/4:** GPIO14 (TXD, pin 8) / GPIO15 (RXD, pin 10), **115200 8N1** (`ttyS0` / `ttyAMA0`).
* **Raspberry Pi 5:** Dedicated 3-pin JST-SH debug UART (`ttyAMA10`) or GPIO14/15.
* **Other SBCs:** Typically `ttyS2` (Rockchip), `ttyS0` (Allwinner), `ttyAML0` (Amlogic), `ttymxc0` (NXP i.MX), or `ttyAMA0` (QEMU/SBSA).
* `indra-console` automatically attaches `getty` to the active kernel console reported in `/sys/class/tty/console/active`.
* Do NOT connect the 3.3 V / 5 V power pin from the USB-TTL adapter to the board.

## Storage & partitions

* Any reputable **8 GB+** microSD / eMMC / USB / NVMe drive.
* Partition 1 (`PARTUUID=494e4452-01`, `LABEL=BOOT`): **256 MiB FAT32** boot/ESP.
* Partition 2 (`PARTUUID=494e4452-02`, `LABEL=rootfs`): **2.5 GiB ext4** rootfs (grow on a larger card with `growpart <disk> 2 && resize2fs <part2>`).
* Root and `/boot` mount by `PARTUUID` / `LABEL`, so `mmcblk0`, `mmcblk1`, `nvme0n1`, `sda`, and `vda` all work without changing configs.

## Wi-Fi, Ethernet & Android USB Tethering (`usb0`)

* Built-in Pi Wi-Fi blobs (`43430`, `43439`, `43455`, `43456`) are installed in `/lib/firmware/brcm/`.
* Set `WIFI_COUNTRY` correctly — wrong regulatory settings can prevent association on some channels.
* Onboard SBC Ethernet (`bcmgenet`, `lan78xx`, `stmmac`/`dwmac`, `macb`, `r8169`, `igb`, `e1000e`) and USB Ethernet/Wi-Fi adapters work via built-in drivers or coldplug modules in `/lib/modules`.
* **Android USB Tethering (`usb0`):** Built-in `rndis_host`, `cdc_ether`, and `cdc_ncm` drivers plus BusyBox `mdev -d` + `/usr/local/sbin/indra-usbnet` hotplug bring up `usb0` and run `dhcpcd` automatically on plug-in (and clean up on unplug). Avahi mDNS advertises `indra.local` over `usb0` as well.

## Known-good boot checklist

1. FAT partition (`LABEL=BOOT`) contains `kernel8.img`, `EFI/BOOT/BOOTAA64.EFI`, `loader/entries/indra.conf`, `extlinux/extlinux.conf`, `dtbs/`, Pi firmware (`bootcode.bin`, `start*.elf`, `fixup*.dat`, `bcm*.dtb`), `config.txt`, `cmdline.txt`, and `indra.conf`.
2. `config.txt` has `arm_64bit=1` and `kernel=kernel8.img` (without a hardcoded `device_tree=`).
3. Serial console shows kernel boot and `login:` (1–3 min on first boot while `debootstrap --second-stage` finishes); SSH (`ssh root@indra.local`), Web Desktop (`http://indra.local`), and solid-ON ACT LED follow immediately after.
