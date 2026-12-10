# IndraOS-Light — Minimal Headless aarch64 Linux for ARM64 Boards

English | [日本語](README.ja.md)

**License:** `GPL-2.0-only` (matching the Linux kernel — see [LICENSE](LICENSE))  
**Website:** [yamanarendrareddy.github.io/IndraOS-Light](https://yamanarendrareddy.github.io/IndraOS-Light)

A from-scratch, reproducible build of a **lean, headless 64-bit OS** for
**aarch64 / ARM64 boards**:
- **Raspberry Pi (3B, 3B+, 3A+, Zero 2 W, CM3, 4B, 400, CM4, 5)** via Broadcom GPU firmware
- **UEFI / SystemReady / VMs** (EDK2, QEMU AAVMF, U-Boot EFI) via `/EFI/BOOT/BOOTAA64.EFI` (`systemd-boot`)
- **U-Boot SBCs** (Rockchip, Allwinner, Amlogic, NXP i.MX, etc.) via `/extlinux/extlinux.conf` + `/dtbs/<vendor>/*.dtb`

> [!TIP]
> **No monitor or keyboard required.** IndraOS-Light boots fully headless: connect power and network, then open **`http://indra.local`** (or the Pi's IP address) from your **laptop or phone** and use the complete **Maya** desktop in your browser. No HDMI display, USB keyboard, or mouse is needed on the board.

![Maya desktop on IndraOS-Light running on a Raspberry Pi 3 Model B Rev 1.2](docs/images/maya_desktop.jpg)
*Live **Maya** desktop (served by the **Indrad** daemon) on a Raspberry Pi 3 Model B Rev 1.2 (Linux 6.18.67-indra, 121 / 945 MB RAM) — opened from a laptop browser at `http://indra.local`, with the `ttyd` terminal and `libgpiod` GPIO dashboard.*

Only essential software ships in the image:

| Component        | What / why |
|------------------|------------|
| Linux kernel     | Mainline **6.18 LTS** multi-platform `arm64` (`defconfig` + `kernel/indra.config`), built-in storage/PCIe/NVMe/MMC/USB/EFI/LEDs/GPIO/RNDIS + stripped `/lib/modules` (including ALSA/BT modules) |
| Boot             | Hybrid FAT32 boot/ESP: Pi firmware + `BOOTAA64.EFI` (`systemd-boot`) + U-Boot `extlinux.conf` + all `arm64` DTBs |
| C library        | glibc from **Ubuntu 24.04 (noble) arm64** — same generation as ROS 2 Jazzy |
| Init/userland    | **BusyBox init** + `mdev -d` USB hotplug (`usb0` tethering + `$MODALIAS`) + bash + dynamic active serial console (`indra-console`) + ACT LED signaling (`heartbeat` → `solid ON`) |
| Web Desktop      | **Maya** — the Liquid Glassmorphism desktop served by **Indrad** (`indrad`, C++17 HTTP/SSE/WebSocket daemon on port 80): Aurora/Dawn/Lab themes, GNOME Files-style browser, **`ttyd`** web terminal, safe **`gpiod`** 40-pin GPIO control, **`alsa-utils`** audio controls |
| Discovery & Bus  | **`dbus`** + **`avahi-daemon`** advertising **`indra.local`** (`_http._tcp`, `_ssh._tcp`) |
| SSH              | **dropbear** (fast, tiny) + `sftp-server` for modern `scp`/`sftp` |
| Networking       | **iproute2**, **dhcpcd**, **wpa_supplicant** (WPA2/WPA3 + open), Android USB tethering (`usb0`) |
| Wi-Fi firmware   | Pi Broadcom blobs (`43430`/`43439`/`43455`/`43456`) + kernel Wi-Fi modules |
| CLI & Packages   | **`apt`**, **`sudo`**, **`nano`**, **`curl`**, **`less`**, **`file`**, **`psmisc`**, **`usbutils`**, **`i2c-tools`**, **`iputils-ping`**, **`htop`**, plus `indra-install-ros2` for on-board ROS 2 Jazzy |

No desktop X11/Wayland bloat, no systemd, no docs/locale bloat.

---

## 1. Build (on an x86_64 Linux host, no sudo required)

Requirements: `podman` (rootless is fine), `curl`, ~10 GB free disk.
The build runs the aarch64 toolchain inside containers.

```bash
cd IndraOS-Light
./scripts/build-all.sh
```

Outputs:

| Path | Purpose |
|------|---------|
| `work/out/indra-arm64.img` | Flashable hybrid disk image (~2.8 GB, sparse) |
| `work/out/indrad`          | Cross-compiled C++17 Indrad (`indrad`) web desktop daemon |
| `work/out/boot/`          | FAT32 boot/ESP files (Pi firmware, `EFI/BOOT/BOOTAA64.EFI`, `extlinux/`, `dtbs/`, `kernel8.img`, configs) |
| `work/out/rootfs.tar.gz`  | Root filesystem tarball |
| `work/out/qemu.log`       | Optional QEMU smoke-test log |

For non-UEFI U-Boot SBCs that do not already have U-Boot in SPI/eMMC, you can embed a board-specific U-Boot binary into the 1 MiB pre-partition gap without changing partitions:

```bash
UBOOT_BIN=/path/to/u-boot-rockchip.bin UBOOT_SEEK_KB=32 ./scripts/build-image.sh
```

Optional kernel/userland smoke test (boots `kernel8.img` + `root.ext4` directly):

```bash
./scripts/test-qemu.sh
```

Full-image UEFI test (boots the real `.img` through AAVMF: `systemd-boot` ->
`kernel8.img` -> `PARTUUID` root):

```bash
./scripts/test-qemu.sh --uefi   # or ./scripts/test-qemu-uefi.sh
```

> The UEFI test uses a temporary qcow2 overlay, so `work/out/indra-arm64.img`
> stays clean. QEMU emulates arm64 in software, so first-boot package
> configuration takes a few minutes.

---

## 2. Flash and first boot

Download the compressed pre-built image (`indra-arm64.img.xz`, 114 MiB) from **[yamanarendrareddy.github.io/IndraOS-Light](https://yamanarendrareddy.github.io/IndraOS-Light)** (or build `work/out/indra-arm64.img` yourself), then write it directly to your microSD/eMMC:

```bash
# Option A: From a downloaded release archive (.img.xz)
xzcat indra-arm64.img.xz | sudo dd of=/dev/sdX bs=4M status=progress iflag=fullblock conv=fsync

# Option B: From a local build
sudo dd if=work/out/indra-arm64.img of=/dev/sdX bs=4M status=progress conv=fsync
```

or use **Raspberry Pi Imager → “Use custom”** and pick `indra-arm64.img.xz` (Pi Imager decompresses `.xz` automatically) or `indra-arm64.img`.

**First boot takes a few minutes longer than later boots (typically 2–5 min on
an SBC).** The rootfs is a real
arm64 Ubuntu 24.04 userland built on your x86_64 PC with
`debootstrap --foreign`; package configuration is deferred and completed
natively on the target board on first boot (`/debootstrap/debootstrap --second-stage`).
Progress is logged to `/var/log/indra-firstboot.log`; the ACT LED blinks a
**heartbeat** pattern during boot and switches to **solid ON** once all services
(`network`, `dbus`, `avahi-daemon`, `dropbear`, `ttyd`, `indrad`) are ready.
Subsequent boots skip first-boot configuration.

Before the first boot (or any time later), **configure everything on your
PC** by mounting the small FAT partition (`LABEL=BOOT`) and editing **`indra.conf`**.

### Configuring Wi-Fi & Board Settings (`/boot/indra.conf`)

When the SD card is plugged into a PC, open the `BOOT` partition (`indra.conf`, mapped on-board read-only at **`/boot/indra.conf`**). On every boot, `/etc/init.d/indra-config` parses `KEY=value` lines and applies networking, credentials, SSH, and Web Desktop options with no need to reflash.

1. **WPA2 / WPA3 Wi-Fi (standard password-protected network):**

   ```ini
   WIFI_SSID=YourNetworkName
   WIFI_AUTH=wpa
   WIFI_PASSWORD=YourSecretPassword
   WIFI_COUNTRY=IN
   WIFI_MODE=dhcp
   ```

2. **Open Wi-Fi (no password):**

   ```ini
   WIFI_SSID=YourOpenNetwork
   WIFI_AUTH=open
   WIFI_PASSWORD=
   WIFI_COUNTRY=IN
   WIFI_MODE=dhcp
   ```

3. **Optional static IP over Wi-Fi:**

   ```ini
   WIFI_MODE=static
   WIFI_IP=192.168.1.50/24
   WIFI_GATEWAY=192.168.1.1
   ```

> **Tip (`WIFI_COUNTRY`):** Always set your two-letter ISO country code (`IN`, `US`, `JP`, `GB`, etc.) so `cfg80211`/`wpa_supplicant` enables the right regulatory channels. Values are read verbatim after `=` (special characters and spaces work safely).
>
> **Editing directly on a booted board:** `/boot` is mounted read-only by default for FAT safety. To edit `/boot/indra.conf` over SSH, run:
> ```bash
> sudo mount -o remount,rw /boot && sudo nano /boot/indra.conf && sudo mount -o remount,ro /boot && sudo reboot
> ```

Full example — wireless + SSH key + Web Desktop PIN:

```ini
HOSTNAME=indra
# empty ROOT_PASSWORD = keep the current password; set a strong one initially
ROOT_PASSWORD=indra
WIFI_SSID=MyNetwork
# WIFI_AUTH is "open" for a passwordless network, otherwise "wpa"
WIFI_AUTH=wpa
WIFI_PASSWORD=supersecret
WIFI_COUNTRY=US
WIFI_MODE=dhcp
SSH_ENABLED=1
SSH_PORT=22
SSH_AUTHORIZED_KEY=ssh-ed25519 AAAAC3Nza... you@laptop
WEB_ENABLED=1
WEB_PORT=80
WEB_PIN=indra
```

Example — wired USB Ethernet with a static address:

```ini
WIRED_MODE=static
WIRED_IP=192.168.1.50/24
WIRED_GATEWAY=192.168.1.1
WIRED_DNS=1.1.1.1
```

Settings are re-applied **on every boot**, so you can change network/SSH/Web
settings without reflashing — edit the file, reboot, done. (The boot partition
is mounted read-only at `/boot` on the board, so edit it from the host.)

---

## 3. Maya Web Desktop (served by Indrad), mDNS (`indra.local`), and SSH

* **Maya Web Desktop:** Open **`http://indra.local`** (or `http://<ip>`) in a browser
  on your laptop or phone — no monitor or keyboard is attached to the board
  (default unlock PIN `WEB_PIN=indra`). Maya wraps the hardware in a calm,
  GNOME-inspired Liquid Glassmorphism desktop with **Aurora**, **Dawn**, and **Lab**
  themes, top bar telemetry & Quick Settings, Dash dock, embedded `ttyd` terminal,
  two-pane file manager, network/USB/Bluetooth view, non-destructive `gpiod` 40-pin
  header control, and `alsa-utils` audio controls.
* **Android USB Tethering (`usb0`):** Plug in a phone via USB and enable USB
  Tethering; `mdev -d` + `indra-usbnet` brings up `usb0` via `dhcpcd` automatically
  and `avahi-daemon` advertises `indra.local` over USB.
* **SSH (dropbear):** `ssh root@indra.local` (or `ssh root@<ip>`) from Linux,
  macOS, Windows 10/11 OpenSSH, or PuTTY. `openssh-sftp-server` is installed so
  modern `scp`/`sftp` works out of the box (very old clients can use `scp -O`).

For reliability over Wi-Fi, add keep-alives on the client (on Android **Termux**, connect using the board's IP address such as `ssh root@<ip>` since Bionic DNS inside Termux does not query `.local` mDNS):

```bash
ssh -o ServerAliveInterval=30 -o ServerAliveCountMax=3 root@indra.local
```

| Maya Files Manager | Maya GPIO Live Dashboard (`libgpiod`) |
|---|---|
| ![Maya Files Manager](docs/images/maya_files.jpg) | ![Maya 40-pin GPIO Live Dashboard](docs/images/maya_gpio.jpg) |

| Maya Terminal (`ttyd`) | SSH login (`root@indra.local`) |
|---|---|
| ![Maya Terminal](docs/images/maya_terminal.jpg) | ![IndraOS-Light SSH login](docs/images/maya_ssh.jpg) |

> Security: the default `indra.conf` ships with `ROOT_PASSWORD=indra` and
> `WEB_PIN=indra`. **Change them** before exposing the board.

---

## 4. Serial console

Connect a 3.3 V USB-TTL adapter (**115200 8N1**):
- **Raspberry Pi 3 / 4:** GPIO14 (TX) / GPIO15 (RX) (`ttyS0` via DTB `stdout-path`)
- **Raspberry Pi 5:** 3-pin debug UART (`ttyAMA10` via DTB `stdout-path`)
- **Other SBCs / UEFI:** Active UART via Device Tree `stdout-path` or ACPI `SPCR` (`ttyAMA0`, `ttyS2`, `ttyAML0`, `ttymxc0`, ...)

`console=` is omitted from `cmdline.txt`, `/loader/entries/indra.conf`, and `/extlinux/extlinux.conf` so each board's DTB/UEFI chooses its own UART automatically, and `/usr/local/sbin/indra-console` starts `getty` on the active console in `/sys/class/tty/console/active`.

---

## 5. Adding ROS 2 Jazzy later

Because the rootfs is Ubuntu 24.04 (noble) glibc, the official Jazzy **arm64 binaries** install normally on the board:

```bash
ssh root@indra.local
indra-install-ros2          # or: bash /usr/local/bin/indra-install-ros2
source /opt/ros/jazzy/setup.bash
ros2 run demo_nodes_cpp talker
```

Or trigger it from `indra.conf` (`EXTRA_PACKAGES=ros-jazzy-ros-base` after adding the ROS apt repo; see `docs/ROS2.md`).

---

## 6. How it works / project layout

```
IndraOS-Light/
├── Dockerfile.cross             # aarch64 gcc/g++ + image tools (podman)
├── Dockerfile.bootstrap         # debootstrap + fakeroot (arm64 rootfs)
├── src/indrad/                   # C++17 Web Desktop daemon (Indrad)
├── overlay/                     # files copied into the rootfs
│   ├── etc/inittab              # busybox init targets
│   ├── etc/mdev.conf            # netlink hotplug rules (usb0 + $MODALIAS)
│   ├── etc/init.d/rcS           # mounts, ACT LED, config, net, mdev, mdns, ssh, indrad
│   ├── etc/init.d/indra-config   # applies /boot/indra.conf
│   ├── etc/init.d/network       # wired + usb* + wifi from config
│   ├── etc/init.d/mdns          # dbus + avahi-daemon (indra.local)
│   ├── etc/init.d/indrad         # ttyd (127.0.0.1:7681) + indrad (:80)
│   ├── etc/init.d/sshd          # dropbear keys/config/start
│   ├── etc/indra.conf.default
│   └── usr/local/sbin/          # indra-console, indra-vt, indra-led, indra-usbnet, indrad
├── config/boot/                 # config.txt, cmdline.txt, indra.conf template
├── kernel/indra.config           # universal headless aarch64 kernel fragment
├── scripts/                     # build-kernel/web/rootfs/boot/image + verify + QEMU tests
└── work/                        # build tree + output (git-ignored)
```

Boot flow:
- **Raspberry Pi:** GPU firmware (`bootcode.bin`/`start.elf`/`start4.elf`/EEPROM, `arm_64bit=1`) loads `kernel8.img` + board `bcm*.dtb`
- **UEFI / SystemReady:** Firmware loads `/EFI/BOOT/BOOTAA64.EFI` (`systemd-boot`) -> `kernel8.img`
- **U-Boot SBCs:** U-Boot reads `/extlinux/extlinux.conf` -> `kernel8.img` + `/dtbs/${fdtfile}`

Then the kernel mounts ext4 root by `PARTUUID=494e4452-02` -> BusyBox `init` runs `/etc/init.d/rcS` -> `indra-led heartbeat` -> coldplug `modprobe` -> applies `/boot/indra.conf` -> network -> `mdev -d` -> `dbus` + `avahi-daemon` (`indra.local`) -> `dropbear` -> `ttyd` + `indrad` -> `indra-led solid` -> `indra-console` getty on the active UART.

Rebuild the kernel after editing `kernel/indra.config` with `./scripts/build-kernel.sh`, rebuild `indrad` with `./scripts/build-web.sh`, and rerun `build-rootfs.sh` / `build-boot.sh` / `build-image.sh` (or `./scripts/build-all.sh`).

---

## 7. Troubleshooting

| Symptom | Checks |
|---|---|
| No boot on Raspberry Pi | FAT partition must contain `bootcode.bin`/`start.elf`/`fixup.dat` (Pi 3) or `start4.elf`/`fixup4.dat` (Pi 4), `kernel8.img`, matching `bcm*.dtb`; `config.txt` must have `arm_64bit=1` without a mismatched `device_tree=` |
| No boot on U-Boot SBC | Check if the board has U-Boot on SPI/eMMC, or embed the board's U-Boot with `UBOOT_BIN=... UBOOT_SEEK_KB=... ./scripts/build-image.sh`; verify `/extlinux/extlinux.conf` and `/dtbs/` |
| Boots, no network | Check `ip a` and `lsmod`; verify `WIRED_MODE`/`WIFI_SSID`, `/var/log/indra-hotplug.log` (for `usb0`), or `dmesg` for missing driver firmware |
| `indra.local` unreachable | Verify `ps` shows `dbus-daemon` and `avahi-daemon`, and check `/var/log/avahi.log` |
| Web UI unavailable | Verify `ps` shows `indrad` and `ttyd`; check `/var/log/indrad.log`, `/var/log/ttyd.log`, and `WEB_ENABLED=1` in `/boot/indra.conf` |
| Kernel panic “no root” | Root partition must be ext4 on partition 2 with `PARTUUID=494e4452-02` |
| Build downloads crawl | `ports.ubuntu.com` prefers IPv6; the build forces wget/curl over IPv4. If it still stalls, set `MIRROR=` to a nearby Ubuntu-ports mirror and rebuild |

---

## 8. License

IndraOS-Light scripts, configuration, kernel fragments, and Indrad source code are licensed under the **GNU General Public License v2.0 only (`GPL-2.0-only`)** — matching the Linux kernel. See [LICENSE](LICENSE) for the full text.

Third-party components fetched at image build time (Ubuntu 24.04 userland packages, Raspberry Pi GPU/Wi-Fi firmware blobs, and `systemd-boot` EFI binary) remain under their respective upstream licenses.
