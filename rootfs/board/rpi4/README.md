# Raspberry Pi 4 board pack

What a Ludbox Linux card for the Raspberry Pi 4 (board `rpi4`: the 4 Model B, the 400 and the CM4) carries beyond the shared root filesystem. `rootfs/make-card-image.sh --board rpi4` reads all of it; `lib/arca-board.sh` decides the board from `/proc/device-tree/compatible`.

| Path | What it is |
|---|---|
| `boot/config.txt` | The firmware's boot configuration, copied to p1: 32-bit kernel (`arm_64bit=0`, `kernel=zImage`), the 800x480 framebuffer, audio, the watchdog and the mini UART (`enable_uart=1`). |
| `boot/cmdline.txt` | The kernel command line, copied to p1. One line; `root=` names the root role of `ARCA_PART_ROLES` in `lib/arca-identify.sh`, and the serial console is the one the inittab's getty runs on. |
| `overlay/` | Files that replace the shared root filesystem's on a Pi. Each one has an `rpi4` install record in `device-files/provision-rules.conf`, so the card builder and `provision.sh` install the same set. |
| `firmware.list` | The firmware the card needs and the repository does not carry: destination, sha256 and a URL pinned to a commit. |
| `fetch-firmware.sh` | Downloads `firmware.list` into a cache directory, each file named by its sha256. |

The kernel, the DTBs, the overlays and the modules come from `kernel/rpi4/build-image.sh`; the card builder takes its out directory with `--kernel-out`.

## Building a card

```bash
kernel/rpi4/build-image.sh                 # out: ~/rpi4-kbuild/out
rootfs/board/rpi4/fetch-firmware.sh        # cache: ~/arca-rpi4-dl/firmware
rootfs/make-card-image.sh --board rpi4 --kernel-out ~/rpi4-kbuild/out <rootfs.tar> <out.img>
```

`fetch-firmware.sh` checks every download against its pin before it moves the file into place and keeps a file that is already there with the right hash. The card builder checks each hash again, refuses a list entry it cannot place, and installs each file with mode 0644. `--firmware <dir>` points it at another cache.

p1 holds `start4.elf`, `fixup4.dat`, `LICENCE.broadcom`, `config.txt`, `cmdline.txt`, `zImage`, the DTBs of the three boards above and `overlays/`. A Pi 3 card is a separate recipe, `--board rpi3`, with its own pack in [`../rpi3/`](../rpi3/) (`firmware.list`, `boot/config.txt`, `boot/cmdline.txt`): its p1 holds `bootcode.bin`, `start.elf` and `fixup.dat` instead of the two Pi 4 files (the Pi 3 has no EEPROM), and the DTBs `bcm2710-rpi-3-b`, `-3-b-plus` and `-3-a-plus`. The card builder refuses a list that carries the other board's boot files and a `--kernel-out` whose release is not `-v7l` (Pi 4) or `-v7` (Pi 3). A Pi 3 Model B booted the card on 2026-12-02 (operator, at the panel: launcher, Bluetooth scan and connect, audio); it shares the overlay and everything else here, except that its `cmdline.txt` also lowers the console log level for the Bluetooth UART ([why](../../../boards/rpi4/README.md#networking-and-bluetooth)).

## Firmware and its licences

The licence of each file is the one its source repository records: `LICENCE.broadcom` for the GPU firmware, the Debian `copyright` file of `RPi-Distro/bluez-firmware` and of `RPi-Distro/firmware-nonfree` for the rest. The card carries these three documents in `/usr/share/doc/arca-licenses/firmware/`. None of the firmware is free software, and none of it is in this repository.

| Destination | Source | Licence as recorded |
|---|---|---|
| p1 `start4.elf`, `fixup4.dat`, `bootcode.bin`, `start.elf`, `fixup.dat` | `raspberrypi/firmware`, `boot/` | `LICENCE.broadcom`: binary redistribution without modification, use limited to Raspberry Pi devices |
| p1 `LICENCE.broadcom`, `/usr/share/doc/arca-licenses/firmware/LICENCE.broadcom` | `raspberrypi/firmware`, `boot/` | the licence text itself |
| `/lib/firmware/brcm/BCM4345C0.hcd`, `/lib/firmware/brcm/BCM4345C5.hcd`, `/lib/firmware/brcm/BCM43430A1.hcd` | `RPi-Distro/bluez-firmware`, `debian/firmware/broadcom/` | Cypress Wireless Connectivity Devices Driver End User License Agreement |
| `/usr/share/doc/arca-licenses/firmware/bluez-firmware.copyright` | `RPi-Distro/bluez-firmware`, `debian/copyright` | the licence record itself |
| `/lib/firmware/brcm/brcmfmac43455-sdio.bin`, `/lib/firmware/brcm/brcmfmac43455-sdio.clm_blob`, `/lib/firmware/brcm/brcmfmac43430-sdio.bin`, `/lib/firmware/brcm/brcmfmac43430-sdio.clm_blob` | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/` | `binary-redist-Cypress` (the stanzas `debian/added-firmware/*/*43455*` and `*43430*`) |
| `/lib/firmware/brcm/brcmfmac43455-sdio.txt`, `/lib/firmware/brcm/brcmfmac43430-sdio.txt` | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/brcm/` | open question: the glob above gives it to `binary-redist-Cypress`, but the same `debian/copyright` lists upstream `brcm/brcmfmac43455-sdio.*.txt` NVRAM files under GPL-2 |
| `/lib/firmware/brcm/brcmfmac43456-sdio.bin`, `/lib/firmware/brcm/brcmfmac43456-sdio.clm_blob`, `/lib/firmware/brcm/brcmfmac43456-sdio.txt` | `RPi-Distro/firmware-nonfree`, `debian/added-firmware/` | `Synaptics` end user licence agreement (the stanza `debian/added-firmware/*/*43456*`) |
| `/usr/share/doc/arca-licenses/firmware/firmware-nonfree.copyright` | `RPi-Distro/firmware-nonfree`, `debian/copyright` | the licence record itself |

The commits are in `firmware.list` (Pi 4 family) and `../rpi3/firmware.list` (Pi 3); the licence rows above cover both, and the Pi 3 files are listed again in `LICENSE.md`. The Bluetooth patch files are the ones `btbcm` loads: C0 on the 4 Model B, C5 on the 400 and the CM4, 43430A1 on the 3 Model B (Pi 3 list only). The Wi-Fi files go under the generic names `brcmfmac` falls back to; 43455 is the 4 Model B, 43456 the 400, 43430 the 3 Model B (Pi 3 list only).

## Console and touch

The serial console is the mini UART on GPIO 14/15 at 115200 baud: `console=ttyS0,115200` in `cmdline.txt` and the getty on `ttyS0` in `overlay/etc/inittab`, which is otherwise the shared inittab.

The official 7-inch DSI display's touch is `rpi-ft5406`, an overlay the firmware applies itself when it finds that display; `config.txt` does not name it. That this happens on our card is unverified.

`tests/arca_board_test.sh` checks this pack against the shared inittab, `ARCA_PART_ROLES` and the provision records.
