# Raspberry Pi 3 and 4 board pack

What a Ludbox Linux card for the Raspberry Pi carries beyond the shared root filesystem: one card for the Pi 3 and the Pi 4 family (the 4 Model B, the 400 and the CM4), board group `rpi4`. `rootfs/make-card-image.sh --board rpi4` reads all of it; `lib/arca-board.sh` decides the board from `/proc/device-tree/compatible`.

| Path | What it is |
|---|---|
| `boot/config.txt` | The firmware's boot configuration, copied to p1: 32-bit kernel (`arm_64bit=0`; `kernel=kernel7.img` under `[pi3]`, `kernel=kernel7l.img` under `[pi4]`), the vc4 KMS overlay of the Pi 4 family (`dtoverlay=vc4-kms-v3d` under `[pi4]`), the 800x480 firmware framebuffer of the Pi 3, audio, the watchdog and the mini UART (`enable_uart=1`, no console on it). |
| `boot/cmdline.txt` | The kernel command line, copied to p1. One line; `root=` names the root role of `ARCA_PART_ROLES` in `lib/arca-identify.sh`, the serial console is the one the inittab's getty runs on, and `video=HDMI-A-1:e` keeps the first HDMI connector of the KMS display on. |
| `boot/cmdline-pi3.txt` | The Pi 3's command line (`cmdline.txt` without `video=` plus `quiet loglevel=3`), selected by `cmdline=` under `[pi3]` in `config.txt`; same `root=` rule. |
| `overlay/` | Files that replace the shared root filesystem's on a Pi. Each one has an `rpi4` install record in `device-files/provision-rules.conf`, so the card builder and `provision.sh` install the same set. |
| `firmware.list` | The firmware both Pis need and the repository does not carry: destination, sha256 and a URL pinned to a commit. |
| `fetch-firmware.sh` | Downloads `firmware.list` into a cache directory, each file named by its sha256. |
| `build-gpu.sh` | Builds the GPU payload, `gpu-rpi4.tar` (below). |

The kernels, the DTBs, the overlays and the modules come from `kernel/rpi4/build-image.sh`, run once per model (`--board rpi4`, release `-v7l`; `--board rpi3`, release `-v7`); the card builder takes the two out directories with `--kernel-out` and `--kernel-out-rpi3`.

## Building a card

```bash
kernel/rpi4/build-image.sh                 # Pi 4 family, out: ~/rpi4-kbuild/out
kernel/rpi4/build-image.sh --board rpi3    # Pi 3, out: ~/rpi3-kbuild/out
rootfs/board/rpi4/fetch-firmware.sh        # cache: ~/arca-rpi4-dl/firmware
rootfs/make-card-image.sh --board rpi4 --kernel-out ~/rpi4-kbuild/out --kernel-out-rpi3 ~/rpi3-kbuild/out <rootfs.tar> <out.img>
```

`fetch-firmware.sh` checks every download against its pin before it moves the file into place and keeps a file that is already there with the right hash. The card builder checks each hash again, refuses a list entry it cannot place, and installs each file with mode 0644. `--firmware <dir>` points it at another cache.

p1 holds the firmware of both Pis (`bootcode.bin`, `start.elf`, `fixup.dat` for the Pi 3, which has no EEPROM; `start4.elf`, `fixup4.dat` for the Pi 4 family), `LICENCE.broadcom`, `config.txt`, `cmdline.txt`, `cmdline-pi3.txt`, one kernel per model (`kernel7.img`, the Pi 3's `-v7` zImage; `kernel7l.img`, the Pi 4 family's `-v7l` zImage; `config.txt` names each under `[pi3]` and `[pi4]`), the DTBs of both families and `overlays/` (from the Pi 4 build). There is no U-Boot and no per-boot slot file: a Pi's kernel update is a firmware `tryboot` trial ([`kernel/rpi4/CLAUDE.md`](../../../kernel/rpi4/CLAUDE.md)). p3 carries the modules of both releases. The card builder refuses a list that lacks either model's boot files and a `--kernel-out` or `--kernel-out-rpi3` whose release is not `-v7l` or `-v7`. A Pi 3 Model B booted a card of the earlier, separate Pi 3 recipe on 2026-12-02 (operator, at the panel: launcher, Bluetooth scan and connect, audio); the shared card itself has not been booted [unverified].

## GPU payload

The Pi 4's 3D core (V3D) is the render node `/dev/dri/renderD128`, which the display overlay `dtoverlay=vc4-kms-v3d` in `boot/config.txt` brings up beside the vc4 KMS display; with `dtoverlay=v3d-only` in its place (`kernel/rpi4/overlays/v3d-only-overlay.dts`, built with `v3d.ko` by `kernel/rpi4/build-image.sh`) the render node appears and the display stays on the firmware framebuffer. The card builder refuses a `--kernel-out` (the Pi 4 build) without the `.dtbo` of every overlay `config.txt` loads (`overlays/vc4-kms-v3d.dtbo` and `overlays/ramoops.dtbo`); one built before an overlay existed is rebuilt with `kernel/rpi4/build-image.sh`.

```bash
rootfs/board/rpi4/build-gpu.sh             # after rootfs/build-rootfs.sh; out: ~/rpi4-gpu/gpu-rpi4.tar
rootfs/make-card-image.sh --board rpi4 --kernel-out ~/rpi4-kbuild/out --kernel-out-rpi3 ~/rpi3-kbuild/out --gpu ~/rpi4-gpu/gpu-rpi4.tar <rootfs.tar> <out.img>
```

`build-gpu.sh` cross-builds libdrm and Mesa (Gallium V3D; EGL, OpenGL ES 2/3 and GBM, no window system) with the rootfs toolchain, gates them with `native_apps/check-arm-safe.sh`, builds the GPU cores of `retro/build-cores.sh` (mupen64plus-next) against that stack and packs the runtime files, the `requires=gles3` systems (`n64.sys`) and the licence texts (`/usr/share/doc/arca-licenses/gpu/`). The card builder takes `~/rpi4-gpu/gpu-rpi4.tar` by default on `--board rpi4`, so the one card carries it for Pi 3 units too (they hide the systems at runtime: `requires=gles3` is true only where the render node is the `v3d` driver; that capability check, `native_apps/common/gpu_cap.c`, has not yet run on hardware); `--no-gpu` builds the card without it, and both options are refused on `--board rw20`. It refuses a payload with a member outside its directories, a `.` or `..` component, or without the V3D driver, EGL, GLES, libdrm, the Mesa and libdrm licence texts or a system file. Versions and licences: `LICENSE.md`. Size: `gpu-rpi4.tar` measured at 15.5 MB, built on the dev host 2026-12-06.

## Firmware and its licences

The licence of each file is the one its source repository records: `LICENCE.broadcom` for the GPU firmware, the Debian `copyright` file of `RPi-Distro/bluez-firmware` and of `RPi-Distro/firmware-nonfree` for the rest. The card carries these three documents in `/usr/share/doc/arca-licenses/firmware/`. None of the firmware is free software, and none of it is in this repository.

| Destination | Source | Licence as recorded |
|---|---|---|
| p1 `start4.elf`, `fixup4.dat`, `bootcode.bin`, `start.elf`, `fixup.dat` | `raspberrypi/firmware`, `boot/` | `LICENCE.broadcom`: binary redistribution without modification, use limited to Raspberry Pi devices |
| p1 `LICENCE.broadcom`, `/usr/share/doc/arca-licenses/firmware/LICENCE.broadcom` | `raspberrypi/firmware`, `boot/` | the licence text itself |
| `/lib/firmware/brcm/BCM4345C0.hcd`, `/lib/firmware/brcm/BCM4345C5.hcd`, `/lib/firmware/brcm/BCM43430A1.hcd` | `RPi-Distro/bluez-firmware`, `debian/firmware/broadcom/` | Cypress Wireless Connectivity Devices Driver End User License Agreement |
| `/usr/share/doc/arca-licenses/firmware/bluez-firmware.copyright` | `RPi-Distro/bluez-firmware`, `debian/copyright` | the licence record itself |
| `/lib/firmware/brcm/brcmfmac43455-sdio.bin`, `/lib/firmware/brcm/brcmfmac43455-sdio.clm_blob`, `/lib/firmware/brcm/brcmfmac43430-sdio.bin`, `/lib/firmware/brcm/brcmfmac43430-sdio.clm_blob`, `/lib/firmware/brcm/brcmfmac43430-sdio.raspberrypi,3-model-b.bin` (the 43436s build, the board-specific name `brcmfmac` tries first on a 3 Model B) | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/` | `binary-redist-Cypress` (the stanzas `debian/added-firmware/*/*43455*` and `*43430*`) |
| `/lib/firmware/brcm/brcmfmac43455-sdio.txt`, `/lib/firmware/brcm/brcmfmac43430-sdio.txt` | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/brcm/` | open question: the glob above gives it to `binary-redist-Cypress`, but the same `debian/copyright` lists upstream `brcm/brcmfmac43455-sdio.*.txt` NVRAM files under GPL-2 |
| `/lib/firmware/brcm/brcmfmac43456-sdio.bin`, `/lib/firmware/brcm/brcmfmac43456-sdio.clm_blob`, `/lib/firmware/brcm/brcmfmac43456-sdio.txt` | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/` | `Synaptics` end user licence agreement (the stanza `debian/added-firmware/*/*43456*`) |
| `/usr/share/doc/arca-licenses/firmware/firmware-nonfree.copyright` | `RPi-Distro/firmware-nonfree`, `debian/copyright` | the licence record itself |

The commits are in `firmware.list`, one list for both Pis; the licence rows above cover all of it, and the Pi 3 files are listed again in `LICENSE.md`. The Bluetooth patch files are the ones `btbcm` loads: C0 on the 4 Model B, C5 on the 400 and the CM4, 43430A1 on the 3 Model B. The Wi-Fi files go under the generic names `brcmfmac` falls back to; 43455 is the 4 Model B, 43456 the 400, 43430 the 3 Model B.

## Console and touch

There is no serial console: the mini UART on GPIO 14/15 (ttyS0) never drains on our card (`/proc/tty/driver/serial` showed `tx:35` after an hour, measured on a Pi 400 and a Pi 3), so a `console=ttyS0` or a getty on it blocks the `rc 0` echo to `/dev/console` and `poweroff` hangs. `cmdline.txt` names only `console=tty0`, and `overlay/etc/inittab` is the shared one without its serial getty.

The official 7-inch DSI display's touch is `rpi-ft5406`, an overlay the firmware applies itself when it finds that display; `config.txt` does not name it. That this happens on our card is unverified.

`tests/arca_board_test.sh` checks this pack against the shared inittab, `ARCA_PART_ROLES` and the provision records.
