# IndraOS-Light — ARM64ボード向け最小構成ヘッドレス `aarch64` Linux

[English](README.md) | 日本語

**ライセンス:** `GPL-2.0-only`（Linuxカーネルに準拠 — [LICENSE](LICENSE) 参照）  
**Webサイト / イメージ配布:** [yamanarendrareddy.github.io/IndraOS-Light](https://yamanarendrareddy.github.io/IndraOS-Light)

**aarch64 / ARM64ボード**向けにゼロから再現可能にビルドする、軽量ヘッドレス64ビットOSです：
- **Raspberry Pi（3B / 3B+ / 3A+ / Zero 2 W / CM3 / 4B / 400 / CM4 / 5）**: Broadcom GPUファームウェア経由
- **UEFI / SystemReady / 仮想マシン（EDK2 / QEMU AAVMF / U-Boot EFI）**: `/EFI/BOOT/BOOTAA64.EFI`（`systemd-boot`）経由
- **U-Boot SBC（Rockchip / Allwinner / Amlogic / NXP i.MX 等）**: `/extlinux/extlinux.conf` ＋ `/dtbs/<vendor>/*.dtb` 経由

> [!TIP]
> **モニターもキーボードも不要です。** IndraOS-Light は完全ヘッドレスで起動します。電源とネットワークを接続し、**ノートPCやスマートフォン**のブラウザで **`http://indra.local`**（または Raspberry Pi の IP アドレス）を開くだけで、**Maya** デスクトップをそのまま操作できます。ボード側に HDMI ディスプレイ、USB キーボード、マウスを接続する必要はありません。

![Raspberry Pi 3 Model B Rev 1.2 上で動作する Maya デスクトップ](docs/images/maya_desktop.jpg)
*実機 Raspberry Pi 3 Model B Rev 1.2 上のライブ **Maya** デスクトップ（Linux 6.18.67-indra・RAM 121 / 945 MB）。ノートPCのブラウザから `http://indra.local` を開いて操作している画面で、`ttyd` ターミナルと `libgpiod` GPIO ダッシュボードを搭載。*

必要最小限のソフトウェアのみを収録しています：

| コンポーネント | 構成・役割 |
|---|---|
| Linuxカーネル | Mainline **6.18 LTS** マルチプラットフォーム `arm64`（`defconfig` + `kernel/indra.config`）。ストレージ・PCIe・NVMe・MMC・USB・EFI・LED・GPIO・RNDISをビルトインし、ALSA/Bluetooth等を含むストリップ済み `/lib/modules` を同梱 |
| ブート構成 | ハイブリッド FAT32 boot/ESP：Piファームウェア + `BOOTAA64.EFI`（`systemd-boot`）+ U-Boot `extlinux.conf` + 全 `arm64` DTB |
| Cライブラリ | **Ubuntu 24.04 (noble) arm64** 由来 glibc（ROS 2 Jazzy と同世代） |
| Init / ユーザーランド | **BusyBox init** + `mdev -d` USBホットプラグ（`usb0` テザリング + `$MODALIAS`）+ bash + 動的アクティブシリアルコンソール（`indra-console`）+ ACT LED状態表示（`heartbeat` 点滅 → `solid ON` 点灯） |
| Webデスクトップ | **Maya** — **Indrad** デーモン（`indrad`、ポート80で動作する C++17 HTTP/SSE/WebSocket）が配信する Liquid Glassmorphism デスクトップ。**Aurora / Dawn / Lab** テーマ、2ペインファイルブラウザ、**`ttyd`** Webターミナル、安全指向の **`gpiod`** 40ピンGPIO制御、**`alsa-utils`** オーディオ制御 |
| 名前解決・バス | **`dbus`** + **`avahi-daemon`** により **`indra.local`** を広告（`_http._tcp`, `_ssh._tcp`） |
| SSH | **dropbear**（高速・省メモリ）+ モダン `scp`/`sftp` 向け `sftp-server` |
| ネットワーク | **iproute2**, **dhcpcd**, **wpa_supplicant**（WPA2/WPA3・オープン接続対応）, Android USBテザリング（`usb0`） |
| Wi-Fiファームウェア | Pi Broadcom ファームウェア（`43430`/`43439`/`43455`/`43456`）+ カーネルWi-Fiモジュール |
| CLI・パッケージ | **`apt`**, **`sudo`**, **`nano`**, **`curl`**, **`less`**, **`file`**, **`psmisc`**, **`usbutils`**, **`i2c-tools`**, **`iputils-ping`**, **`htop`**、さらにオンボード導入用 `indra-install-ros2`（ROS 2 Jazzy） |

X11 / Wayland、systemd、ドキュメント/ロケールの肥大化を排除しています。

---

## 1. ビルド方法（x86_64 Linuxホスト・`sudo`不要）

必要環境：`podman`（rootless可）、`curl`、約10 GBの空きディスク容量。  
`aarch64` クロスツールチェインはすべてコンテナ内で実行されます。

```bash
cd IndraOS-Light
./scripts/build-all.sh
```

出力ファイル：

| パス | 用途 |
|---|---|
| `work/out/indra-arm64.img` | microSD/eMMCへ書き込み可能なハイブリッドディスクイメージ（約2.8 GB、スパース） |
| `work/out/indrad` | クロスコンパイル済み C++17 Indrad（`indrad`）Webデスクトップデーモン |
| `work/out/boot/` | FAT32 boot/ESPファイル一式（Piファームウェア、`EFI/BOOT/BOOTAA64.EFI`、`extlinux/`、`dtbs/`、`kernel8.img`、設定ファイル） |
| `work/out/rootfs.tar.gz` | ルートファイルシステム tarball |
| `work/out/qemu.log` | 任意のQEMUスモークテストログ |

SPI/eMMCにU-Bootを持たない非UEFI U-Boot SBC向けには、パーティション構成を変更せず先頭1 MiBギャップへ機種固有のU-Bootバイナリを埋め込めます：

```bash
UBOOT_BIN=/path/to/u-boot-rockchip.bin UBOOT_SEEK_KB=32 ./scripts/build-image.sh
```

任意のカーネル/ユーザーランド単体スモークテスト（`kernel8.img` + `root.ext4` を直接起動）：

```bash
./scripts/test-qemu.sh
```

フルイメージ UEFI テスト（AAVMF経由で実 `.img` を `systemd-boot` → `kernel8.img` → `PARTUUID` ルートへ起動）：

```bash
./scripts/test-qemu.sh --uefi   # または ./scripts/test-qemu-uefi.sh
```

> UEFIテストは一時的な qcow2 オーバーレイを使用するため、`work/out/indra-arm64.img` 自体は変更されません。QEMU上の arm64 ソフトウェアエミュレーションにより、初回起動時のパッケージ構成完了には数分かかります。

---

## 2. 書き込み・初回起動

圧縮済みリリースイメージ（`indra-arm64.img.xz`、114 MiB）を **[yamanarendrareddy.github.io/IndraOS-Light](https://yamanarendrareddy.github.io/IndraOS-Light)** からダウンロードするか、ビルド済み `work/out/indra-arm64.img` をmicroSDまたはeMMCへ書き込みます：

```bash
# 方法A: ダウンロード済みリリースアーカイブ (.img.xz) から書き込み
xzcat indra-arm64.img.xz | sudo dd of=/dev/sdX bs=4M status=progress iflag=fullblock conv=fsync

# 方法B: ローカルビルド成果物から書き込み
sudo dd if=work/out/indra-arm64.img of=/dev/sdX bs=4M status=progress conv=fsync
```

または **Raspberry Pi Imager → 「Use custom（カスタムイメージを使う）」** から `indra-arm64.img.xz`（自動解凍）もしくは `indra-arm64.img` を選択してください。

**初回起動時は2回目以降より長くかかります（実機SBCで通常2〜5分）。** x86_64 PC上で `debootstrap --foreign` により生成した純粋な Ubuntu 24.04 arm64 rootfs のため、初回起動時に実機上で第2段階パッケージ設定（`/debootstrap/debootstrap --second-stage`）を実行します。進行状況は `/var/log/indra-firstboot.log` に記録され、起動中は ACT LED が **heartbeat（心拍点滅）** し、全サービス（`network`, `dbus`, `avahi-daemon`, `dropbear`, `ttyd`, `indrad`）準備完了後に **常時点灯（solid ON）** へ切り替わります。2回目以降の起動では初回設定はスキップされます。

初回起動前または任意タイミングで、PCから小さなFATパーティション（`LABEL=BOOT`）をマウントして **`indra.conf`** を編集するだけで設定を変更できます。

### Wi-Fi・ボード設定（`/boot/indra.conf`）

PCへmicroSDカードを挿入し、`BOOT` パーティション内の `indra.conf`（実機上では読み取り専用で **`/boot/indra.conf`** にマウント）を編集します。起動ごとに `/etc/init.d/indra-config` が `KEY=value` 形式を解析してネットワーク・認証情報・SSH・Webデスクトップ設定を反映するため、イメージ再書き込みは不要です。

1. **WPA2 / WPA3 Wi-Fi（パスワード認証ネットワーク）：**

   ```ini
   WIFI_SSID=YourNetworkName
   WIFI_AUTH=wpa
   WIFI_PASSWORD=YourSecretPassword
   WIFI_COUNTRY=JP
   WIFI_MODE=dhcp
   ```

2. **オープン Wi-Fi（パスワードなし）：**

   ```ini
   WIFI_SSID=YourOpenNetwork
   WIFI_AUTH=open
   WIFI_PASSWORD=
   WIFI_COUNTRY=JP
   WIFI_MODE=dhcp
   ```

3. **任意の Wi-Fi 固定IP設定：**

   ```ini
   WIFI_MODE=static
   WIFI_IP=192.168.1.50/24
   WIFI_GATEWAY=192.168.1.1
   ```

> **補足（`WIFI_COUNTRY`）：** `cfg80211`/`wpa_supplicant` が適切な規制チャネルを有効化できるよう、必ず2文字ISO国コード（`JP`, `IN`, `US`, `GB` 等）を設定してください。`=` 以降の文字列はスペースや記号を含めそのまま読み取られます。
>
> **起動済みボード上で直接編集する場合：** FAT保護のため `/boot` は標準で読み取り専用マウントされています。SSH経由で `/boot/indra.conf` を編集するには以下を実行してください：
> ```bash
> sudo mount -o remount,rw /boot && sudo nano /boot/indra.conf && sudo mount -o remount,ro /boot && sudo reboot
> ```

全設定例 — Wi-Fi + SSH公開鍵 + WebデスクトップPIN：

```ini
HOSTNAME=indra
# ROOT_PASSWORDが空の場合は現在のパスワードを維持（初回は強固なパスワードを設定）
ROOT_PASSWORD=indra
WIFI_SSID=MyNetwork
# WIFI_AUTH はオープンネットワーク時 "open"、通常は "wpa"
WIFI_AUTH=wpa
WIFI_PASSWORD=supersecret
WIFI_COUNTRY=JP
WIFI_MODE=dhcp
SSH_ENABLED=1
SSH_PORT=22
SSH_AUTHORIZED_KEY=ssh-ed25519 AAAAC3Nza... you@laptop
WEB_ENABLED=1
WEB_PORT=80
WEB_PIN=indra
```

有線 / USBイーサネット固定IP設定例：

```ini
WIRED_MODE=static
WIRED_IP=192.168.1.50/24
WIRED_GATEWAY=192.168.1.1
WIRED_DNS=1.1.1.1
```

---

## 3. Maya Webデスクトップ（Indrad）・mDNS（`indra.local`）・SSH

- **Maya Webデスクトップ:** ノートPCやスマートフォンのブラウザで **`http://indra.local`**（または `http://<ip>`）を開きます — ボード側にモニターやキーボードは不要です（既定アンロックPIN：`WEB_PIN=indra`）。トップバーテレメトリ、Quick Settings、Dashドック、埋め込み `ttyd` ターミナル、2ペインGNOME Files風ファイルマネージャ、ネットワーク/USB/Bluetooth表示、非破壊 `gpiod` 40ピンヘッダ制御、`alsa-utils` オーディオ制御を提供します。
- **Android USBテザリング（`usb0`）：** スマートフォンをUSB接続してUSBテザリングを有効化すると、`mdev -d` + `indra-usbnet` が `dhcpcd` 経由で自動的に `usb0` を立ち上げ、`avahi-daemon` がUSB越しに `indra.local` を広告します。
- **SSH（dropbear）：** Linux / macOS / Windows OpenSSH / PuTTY から `ssh root@indra.local`（または `ssh root@<ip>`）で接続できます。`openssh-sftp-server` を同梱しているためモダンな `scp`/`sftp` がそのまま動作します（旧式クライアントでは `scp -O` を使用）。

Wi-Fi越しの安定接続にはクライアント側でkeep-aliveを付与してください（Android **Termux** 環境ではBionic DNSが `.local` mDNSを名前解決しないため、`ssh root@<ip>` のようにIPアドレス指定で接続します）：

```bash
ssh -o ServerAliveInterval=30 -o ServerAliveCountMax=3 root@indra.local
```

| Maya ファイルマネージャ | Maya GPIOライブダッシュボード (`libgpiod`) |
|---|---|
| ![Maya ファイルマネージャ](docs/images/maya_files.jpg) | ![Maya 40ピン GPIOライブダッシュボード](docs/images/maya_gpio.jpg) |

| Maya ターミナル (`ttyd`) | SSHログイン (`root@indra.local`) |
|---|---|
| ![Maya ターミナル](docs/images/maya_terminal.jpg) | ![IndraOS-Light SSHログイン画面](docs/images/maya_ssh.jpg) |

> セキュリティ注意：`indra.conf` テンプレートの初期値は `ROOT_PASSWORD=indra` および `WEB_PIN=indra` です。外部ネットワークへ接続する前に**必ず変更**してください。

---

## 4. シリアルコンソール

3.3V USB-TTL変換アダプタ（**115200 8N1**）を接続します：
- **Raspberry Pi 3 / 4:** GPIO14 (TX) / GPIO15 (RX)（DTB `stdout-path` 経由の `ttyS0`）
- **Raspberry Pi 5:** 3ピンデバッグUART（DTB `stdout-path` 経由の `ttyAMA10`）
- **その他SBC / UEFI:** Device Tree `stdout-path` または ACPI `SPCR` によるアクティブUART（`ttyAMA0`, `ttyS2`, `ttyAML0`, `ttymxc0` 等）

`cmdline.txt`、`/loader/entries/indra.conf`、`/extlinux/extlinux.conf` からは `console=` 指定を意図的に外しており、各ボードのDTB/UEFIがUARTを自動選択します。起動時に `/usr/local/sbin/indra-console` が `/sys/class/tty/console/active` を参照してアクティブ端末へ `getty` を起動します。

---

## 5. ROS 2 Jazzy の追加導入

rootfsが Ubuntu 24.04 (noble) glibc のため、公式 ROS 2 Jazzy **arm64 バイナリパッケージ**をそのままオンボードへ導入できます：

```bash
ssh root@indra.local
indra-install-ros2          # または: bash /usr/local/bin/indra-install-ros2
source /opt/ros/jazzy/setup.bash
ros2 run demo_nodes_cpp talker
```

あるいは ROS apt リポジトリ追加後に `indra.conf` へ `EXTRA_PACKAGES=ros-jazzy-ros-base` を指定して自動導入することも可能です（詳細は [docs/ROS2.md](docs/ROS2.md) 参照）。

---

## 6. 動作仕組み・プロジェクト構成

```
IndraOS-Light/
├── Dockerfile.cross             # aarch64 gcc/g++ + イメージ生成ツール (podman)
├── Dockerfile.bootstrap         # debootstrap + fakeroot (arm64 rootfs)
├── src/indrad/                   # C++17 Webデスクトップデーモン (Indrad)
├── overlay/                     # rootfs へコピーするシステム設定・スクリプト
│   ├── etc/inittab              # BusyBox init ターゲット
│   ├── etc/mdev.conf            # netlink ホットプラグ規則 (usb0 + $MODALIAS)
│   ├── etc/init.d/rcS           # mount, ACT LED, 設定読込, net, mdev, mdns, ssh, indrad
│   ├── etc/init.d/indra-config   # /boot/indra.conf 反映
│   ├── etc/init.d/network       # 有線 + usb* + Wi-Fi 設定適用
│   ├── etc/init.d/mdns          # dbus + avahi-daemon (indra.local)
│   ├── etc/init.d/indrad         # ttyd (127.0.0.1:7681) + indrad (:80)
│   ├── etc/init.d/sshd          # dropbear 鍵生成/設定/起動
│   ├── etc/indra.conf.default
│   └── usr/local/sbin/          # indra-console, indra-vt, indra-led, indra-usbnet, indrad
├── config/boot/                 # config.txt, cmdline.txt, indra.conf テンプレート
├── kernel/indra.config           # ユニバーサル ヘッドレス aarch64 カーネルフラグメント
├── scripts/                     # build-kernel/web/rootfs/boot/image + verify + QEMUテスト
└── work/                        # ビルド作業・出力ディレクトリ (.gitignore対象)
```

起動フロー：
- **Raspberry Pi:** GPUファームウェア（`bootcode.bin`/`start.elf`/`start4.elf`/EEPROM、`arm_64bit=1`）が `kernel8.img` + ボード別 `bcm*.dtb` をロード
- **UEFI / SystemReady:** ファームウェアが `/EFI/BOOT/BOOTAA64.EFI`（`systemd-boot`）→ `kernel8.img` をロード
- **U-Boot SBC:** U-Boot が `/extlinux/extlinux.conf` → `kernel8.img` + `/dtbs/${fdtfile}` をロード

続いてカーネルが `PARTUUID=494e4452-02` の ext4 ルートをマウント → BusyBox `init` が `/etc/init.d/rcS` を実行 → `indra-led heartbeat` → コールドプラグ `modprobe` → `/boot/indra.conf` 適用 → ネットワーク → `mdev -d` → `dbus` + `avahi-daemon`（`indra.local`）→ `dropbear` → `ttyd` + `indrad` → `indra-led solid` → アクティブUART上で `indra-console` getty 起動、という流れで立ち上がります。

`kernel/indra.config` 編集後は `./scripts/build-kernel.sh`、`indrad` 編集後は `./scripts/build-web.sh` を実行し、その後 `build-rootfs.sh` / `build-boot.sh` / `build-image.sh`（または一括 `./scripts/build-all.sh`）でイメージを再構築します。

---

## 7. トラブルシューティング

| 症状 | 確認ポイント |
|---|---|
| Raspberry Pi で起動しない | FATパーティションに `bootcode.bin`/`start.elf`/`fixup.dat`（Pi 3）または `start4.elf`/`fixup4.dat`（Pi 4）、`kernel8.img`、対応する `bcm*.dtb` が揃っているか確認。`config.txt` に `arm_64bit=1` があり不整合な `device_tree=` がないか確認 |
| U-Boot SBC で起動しない | SPI/eMMC上にU-Bootが存在するか確認。未搭載の場合は `UBOOT_BIN=... UBOOT_SEEK_KB=... ./scripts/build-image.sh` でU-Bootを埋め込み、`/extlinux/extlinux.conf` と `/dtbs/` を確認 |
| 起動するがネットワークに繋がらない | `ip a` と `lsmod` を確認し、`WIRED_MODE`/`WIFI_SSID`、`/var/log/indra-hotplug.log`（`usb0` 時）、またはドライバ/ファームウェア不足について `dmesg` を確認 |
| `indra.local` に到達できない | `ps` で `dbus-daemon` と `avahi-daemon` が動作しているか、`/var/log/avahi.log` を確認 |
| Web UI にアクセスできない | `ps` で `indrad` と `ttyd` が起動しているか、`/var/log/indrad.log`、`/var/log/ttyd.log`、および `/boot/indra.conf` の `WEB_ENABLED=1` を確認 |
| 「no root」カーネルパニック | 第2パーティションが ext4 であり `PARTUUID=494e4452-02` が設定されているか確認 |
| ビルド時のダウンロードが遅い/止まる | `ports.ubuntu.com` が IPv6 を優先してハングする場合があるためビルドスクリプト側で wget/curl を IPv4 強制しています。それでも遅い場合は環境変数 `MIRROR=` に近隣の Ubuntu-ports ミラーを指定して再ビルドしてください |

---

## 8. ライセンス

IndraOS-Light のビルドスクリプト、設定ファイル、カーネルフラグメント、および Indrad ソースコードは、Linuxカーネルと整合する **GNU General Public License v2.0 only（`GPL-2.0-only`）** で提供されます。全文は [LICENSE](LICENSE) を参照してください。

イメージビルド時に外部から取得されるサードパーティ製コンポーネント（Ubuntu 24.04 ユーザーランドパッケージ、Raspberry Pi GPU/Wi-Fiファームウェアバイナリ、`systemd-boot` EFIバイナリ）は、各アップストリームのライセンスに従います。
