# kernel/rpi4/ — the Raspberry Pi 4 kernel

The Pi 4 (and 400, CM4) kernel is the Raspberry Pi fork (`rpi-6.12.y`), 32-bit (`ARCH=arm`), not our mainline 7.3.4 image in the parent directory;
the parent's patches, DT changes and `dropped-symbols.txt` rules do not apply here. Board overview: [boards/rpi4/README.md](../../boards/rpi4/README.md).

- `build-image.sh` builds `zImage`, the BCM2711 device trees, the firmware overlays and the module tree from the commit pinned in `linux.hash`, with the config in `arca.config`; its out directory is what `rootfs/make-card-image.sh --board rpi4|rpi3 --kernel-out <dir>` reads.
- Its out directory also holds `modules-extra/hid-xpadneo.ko` (built against the tree before the script deletes it); `make-card-image.sh` installs it under `extra/` and dies without it.
- The Pi's firmware is not in `kernel/3rdparty/`: it is fetched by sha256 pin from `rootfs/board/rpi4/firmware.list` (Pi 3: `rootfs/board/rpi3/firmware.list`; `rootfs/board/rpi4/fetch-firmware.sh --board`), and `provision.sh` installs none.
- `build-image.sh --board rpi4|rpi3` (default rpi4) builds one source tree two ways: rpi4 is `bcm2711_defconfig`, release `*-v7l`, the three BCM2711 DTBs; rpi3 is `bcm2709_defconfig`, release `*-v7`, the three BCM2710/2837 DTBs, with its own work directory. A Pi 3 build has not been booted [unverified]. The card builder refuses a `--kernel-out` of the other board by release suffix; `tests/arca_board_test.sh` group D keeps each board's DTB list here equal to `rootfs/make-card-image.sh`'s.
