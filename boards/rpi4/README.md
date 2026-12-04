# Raspberry Pi 4 / 400 (board `rpi4`)

What differs on a Raspberry Pi from the shared system. Upstream Raspberry Pi documentation covers the hardware, the firmware and `config.txt`; only our deltas are here. Cross-board rules: [SYSTEM_ANALYSIS.md](../../SYSTEM_ANALYSIS.md). The board pack on the card (`config.txt`, `cmdline.txt`, overlay, firmware list and licences, serial console): [rootfs/board/rpi4/README.md](../../rootfs/board/rpi4/README.md).

## Hardware measured

Pi 400 (Cortex-A72, 4 cores, hardware integer divide) on an HP E242 monitor, 1920x1200 [measured]. Reference unit `.234`. Pi 4 Model B and CM4 share the board id and the kernel; neither has been run [unmeasured]. The launcher runs at 32 bpp and `/etc/touch_calibration.conf` is read as on the RW20 [measured]. The code assumes no light sensor, no LED node and no PoE on a Pi.

## Display

- **Path [config]:** the legacy firmware framebuffer (`FB_BCM2708`), not vc4 KMS. `kernel/rpi4/arca.config` leaves `DRM_VC4` off because KMS would take `fb0` away; `config.txt` sets `framebuffer_width/height/depth` 800x480x32 and no `hdmi_mode`, and the firmware scales that surface to the monitor. No DRM/KMS on this board.
- **Boot size 800x480x32, stride 3200** [measured]: the RW20's size, so apps default to the shared 800x480 layout.
- **Native mode:** an app that asks (`fb_request_native_mode()`, `native_apps/common/fb_native.c`) gets the monitor's own size: the preferred timing of its EDID, read through `/dev/vcio` (needs root), divided by an integer above 1920x1200. The Pi 400 on the HP E242 gives 1920x1200 [measured]. The change at run time is `fbset -g W H W H 32` (BusyBox `fbset`, no `-vxres`); at 1920x1080 the stride is 7680 [measured on `.234`]. On any other board the request is a no-op (no ioctl, no sysfs read).
- **Which apps ask:** Pictures, the VNC client, the Ludfin visualiser and Ludkino. Every other native app stays at 800x480.
- **UI scale:** `fb_ui_scale_pct()` is 100 at the boot size, else min(w/800, h/480)*100: 150 at 1280x720, 240 at 1920x1200. Widgets scale through `fb_ui_pc()` and `fb_ui_text()` (`native_apps/common/framebuffer.h`; widget rules: `native_apps/CLAUDE.md`).
- **Heal on a crash, three layers:** `fb_init`/`fb_set_bpp` put the boot size back unless native mode was requested; `fb_close` restores it; `device-files/arca-app` runs `fbset` after a child exits on a Pi. Measured on the Pi 400: `kill -9` of an app at 1920x1200 respawned at 800x480, stride 3200. Tests: `arca_app_test`, `fb_native_test`.
- **Pending: a fixed pixel format under DRM/KMS.** This project switches bpp at runtime (ScummVM and VNC at 16, the rest at 32). The RW20 reasoning that the DRM fbdev emulation has a fixed format is [inferred] and recorded in [boards/rw20/SYSTEM.md](../rw20/SYSTEM.md#kernel-history). It has not been tested on the Pi; the Pi avoids the question by not using KMS.

## Video (Ludkino)

`jv_stream_limits()` (`native_apps/jfvideo/jv_url.h`): the RW20 asks exactly 400x240 at 800 kbit/s; the Pi asks up to 1280x720 at 4 Mbit/s. `pl_mpeg` decodes 1280x720 at about 120 fps on the Pi 400, 74 fps with the YUV to RGBA step [measured]. `vid_plan()` (`native_apps/jfvideo/vid_plan.c`): a picture larger than 400x240 is drawn 1:1 on a surface of its own size through `fb_set_size()` and the firmware scales to the monitor (no per-frame software scaling); smaller pictures are doubled on 800x480. The RW20 figures: [boards/rw20/SYSTEM.md](../rw20/SYSTEM.md#display).

## Ludfin visualiser

Setting VISU DETAIL (AUTO, HIGH, MEDIUM, LOW). The engine renders at screen/n; AUTO picks n from the width, then adapts: a mean step plus present over a 30-frame window above 22 ms raises n. A bilinear upscale was rejected: 36 ms per frame on the Pi [measured]. On leaving it logs `ludfin: visualiser detail <S> final n <n> internal WxH mean frame X ms` to `/home/root/log/arca/app_stdout.log`. Verified at the panel on `.234` (Pi 400) and on an RW20 by the operator.

## Boot and init

BusyBox init, as on the RW20. `rcS.d/S06watchdog` feeds `/dev/watchdog`; the measured timeout, state and feeder: [SYSTEM_ANALYSIS.md#313-watchdogs](../../SYSTEM_ANALYSIS.md#313-watchdogs). Raspberry Pi OS leaves it off; `config.txt` here turns it on. There is no U-Boot: the firmware loads `zImage` from p1 and `cmdline.txt` gives `root=/dev/mmcblk0p3`.

## Kernel

`kernel/rpi4/`: the `raspberrypi/linux` fork pinned by commit and sha256 (`linux.hash`), 32-bit, release `6.12.61-v7l`, `bcm2711_defconfig` plus `arca.config`. Policy table: [SYSTEM_ANALYSIS.md#7-kernel-policy](../../SYSTEM_ANALYSIS.md#7-kernel-policy). Scripts and notes: `kernel/CLAUDE.md`.

## Card layout

p1 is FAT and holds the firmware, `config.txt`, `cmdline.txt`, `zImage`, the DTBs and `overlays/`. The builder writes the same `ARCA_LAYOUT` as for the RW20 (`lib/arca-identify.sh`, `rootfs/make-card-image.sh`) and `cmdline.txt` names p3 as root, so p2 is the log and p3 the root by construction [read from the scripts, not from a card]. A real Pi card's partition table has not been read back [unmeasured].

## Networking and Bluetooth

- **Wi-Fi (measured on a Pi 400; trap 4 on a Pi 3 Model B).** Four traps. (1) **Without `/lib/firmware/regulatory.db` cfg80211 stays in the world domain `00`**: a scan saw 13 networks, 23 with `US`; the rootfs ships it (`BR2_PACKAGE_WIRELESS_REGDB=y`) and `device-files/wifi` writes `country=` from the timezone. (2) **DHCP discovers sent in the first seconds after association are lost**: BusyBox `udhcpc` defaults gave a lease after 13-30 s; started once `operstate` is up with `-t 5 -T 1 -A 3` it is a steady 9 s. (3) **The Wi-Fi default route is re-added at metric 600** (`device-files/wifi-dhcp.script`), so the wired interface keeps the default route. (4) **The brcmfmac firmware supplicant (FWSUP) breaks the 4-way handshake with our `wpa_supplicant` 2.12**: on a Pi 3 Model B (BCM43430/1, firmware 7.45.96.s1) the link associates, no EAPOL frame reaches `wpa_supplicant`, and the Control Panel times out with NO RESPONSE; with `brcmfmac feature_disable=0x82000` (FWSUP and SAE masked) it completes. Raspberry Pi OS on the same model runs 2.10 and needs nothing. The card sets it in `rootfs/board/rpi4/overlay/etc/modprobe.d/brcmfmac.conf`, for every Pi; a Pi 400 connects either way. The client is `wpa_supplicant` with the `nl80211` driver; the Control Panel page and component are described in `README.md` and `DEVELOPING.md`.
- **Bluetooth:** the on-board chip sits on the PL011 and the kernel attaches it (`hci_bcm` through serdev); the mini UART is the serial console. **Its setup must not overlap the Wi-Fi firmware download on the same chip:** measured on two Pi 3 Model B units (BCM43430), when udev loaded `hci_uart` and `brcmfmac` together and hci0 read the chip id before the Wi-Fi firmware ran, the next command (0x0c14, Read Local Name) timed out and Bluetooth stayed dead until a reboot. So the card blacklists `hci_uart`'s autoload (`rootfs/board/rpi4/overlay/etc/modprobe.d/hci_uart.conf`) and `device-files/bluetooth` (`load_uart_bt`) loads it once a wireless interface exists; every boot since completed setup, hci0 ready about 25 s after power-on. Applied to every Pi: a Pi 400 (BCM4345C5) completed setup with the two overlapping before the change, and with it hci0 is ready about 18 s after power-on. **On a Pi 3 Model B the PL011 has no flow control, so console output overruns it:** upstream routes CTS/RTS (`uart0_ctsrts_gpio30`) only in the 3 B+ device tree, and on a 3 B GPIO 30/31 read as plain inputs (GPFSEL3 `0x3FFFFFC0`, measured 2026-12-03). With kernel messages on the consoles, setup failed at the same 0x0c14 reply with an overrun (`oe:` in `/proc/tty/driver/ttyAMA`), and a pad's connect failed the same way on its KERN_ERR HID probe lines [n=1, one Pi 3 B]. So `rootfs/board/rpi3/boot/cmdline.txt` ends `quiet loglevel=3`: errors stay in `dmesg`, off the consoles, and `tests/arca_board_test.sh` asserts the effective level. `dmesg -n 7` restores console output for a debugging session, at the price of that overrun. Patch files are `BCM4345C0.hcd` (4 Model B) and `BCM4345C5.hcd` (400, CM4). Pairing and audio behaviour on a Pi: unmeasured here. The shared BlueZ rules: [SYSTEM_ANALYSIS.md](../../SYSTEM_ANALYSIS.md#36b-peripherals-bluetooth-hubs-and-input).
- **Bluetooth pads:** the Xbox One S pad (045E:02FD) fails the in-tree `hid-microsoft` (truncated HID descriptor over Bluetooth), so the image carries `hid-xpadneo.ko` (`kernel/3rdparty/xpadneo`) and `60-xpadneo.rules` rebinds the pad to it. [unverified: the rule and the pad bind have not been run against a pad.]

## Delivering a Pi card

The same three-partition card and shared userland, a different boot pack. A Pi 400 boots and runs a card built this way [measured]; unmeasured: every other Pi model, and the audio, Bluetooth and DSI-touch paths.

- **`kernel/rpi4/build-image.sh`** (WSL; `--work`, `--out`, `--dl` move the trees and are refused under `/mnt`) downloads the pinned tarball, builds `bcm2711_defconfig` plus `kernel/rpi4/arca.config` in `~/rpi4-kbuild`, asserts release `6.12.61-v7l` and the modules the device scripts load, and leaves `zImage`, `dtbs/` (4 Model B, 400, CM4; `--board rpi3` builds `bcm2709_defconfig`, release `6.12.61-v7`, and the Pi 3 DTBs instead), `overlays/`, `modules/lib/modules/<release>`, `kernel.release` and `config` in the out directory.
- **`rootfs/board/rpi4/fetch-firmware.sh [--dir <dir>]`** downloads every `firmware.list` URL to `<dir>/<sha256>` (default `~/arca-rpi4-dl/firmware`, refused under `/mnt`), checks the hash before moving the file into place, keeps a file that already has the right hash, and stops on a malformed line, a failed download or a mismatch.
- **`rootfs/make-card-image.sh --board rw20|rpi4`** (default `rw20`): `--board rpi4` needs `--kernel-out <dir>` and takes `--firmware <dir>`, and refuses the rw20 inputs (`--mlo`, `--uboot`, `--kernel`, `--uenv`, `--modules`, `--modules-tree`, `--no-modules`); `--board rw20` refuses the two Pi ones. Before an image is written it checks the out directory, every `firmware.list` entry and hash, and that `cmdline.txt` is one line naming the root partition. p1 gets `start4.elf`, `fixup4.dat` (`--board rpi3`: `bootcode.bin`, `start.elf`, `fixup.dat` from `rootfs/board/rpi3/`, which has not been booted [unverified]) `LICENCE.broadcom`, `config.txt`, `cmdline.txt`, `zImage`, the three DTBs and `overlays/`, and the listing must match exactly; p3 gets the rootfs, the Pi module tree (`depmod` run on it) and the p3 firmware files, then the `rpi4` provision group, through `commission-offline.sh --board rpi4` with a bundle or `arca_provision_apply_offline` with `--no-bundle`. `board_overlay_check` then compares each `rootfs/board/rpi4/overlay` file with p3 and deletes the image on a mismatch.
- **`rootfs/commission-offline.sh --board <board>`** adds that board's provision group to the plan it installs. **`provision.sh`** reads `/proc/device-tree/compatible` over SSH, refuses an unknown or empty board before any write, and prints `Board:`.
- **What the card shares and what it adds:** the rootfs is the same soft-float tree as the RW20's, with the same rc links; `S20hwclock.sh` exits 0 on a Pi (no RTC). The board overlay goes in through the provision plan's `rpi4` group (one source for the card and `provision.sh`). `lib/arca-board.sh` reaches the image as `/usr/lib/arca/arca-board.sh` through `post-build.sh`, and `check-rootfs.sh` requires it. Pi firmware blobs come from `rootfs/board/rpi4/firmware.list`, never from `kernel/3rdparty/`, and `provision.sh` installs none.

```bash
kernel/rpi4/build-image.sh
rootfs/board/rpi4/fetch-firmware.sh
rootfs/make-card-image.sh --board rpi4 --kernel-out ~/rpi4-kbuild/out <rootfs.tar> <out.img>
```
