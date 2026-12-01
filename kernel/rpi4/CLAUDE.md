# kernel/rpi4/ — the Raspberry Pi 4 kernel

The Pi 4 (and 400, CM4) kernel is the Raspberry Pi fork (`rpi-6.12.y`), 32-bit (`ARCH=arm`), not our mainline 7.3.4 image in the parent directory;
the parent's patches, DT changes and `dropped-symbols.txt` rules do not apply here. Board overview: [boards/rpi4/README.md](../../boards/rpi4/README.md).

- `build-image.sh` builds `zImage`, the BCM2711 device trees, the firmware overlays and the module tree from the commit pinned in `linux.hash`, with the config in `arca.config`; its out directory is what `rootfs/make-card-image.sh --board rpi4 --kernel-out <dir>` reads.
- The Pi's firmware is not in `kernel/3rdparty/`: it is fetched by sha256 pin from `rootfs/board/rpi4/firmware.list` (`rootfs/board/rpi4/fetch-firmware.sh`), and `provision.sh` installs none.
