# Steelcase RoomWizard RW20: system reference

What is true about the RW20 board as we run it: the TI OMAP3503 unit, its subsystems, its boot chain and how to
recover it. Cross-board rules (the frame model, the touch model, build rules, the kernel policy table) are in
[`SYSTEM_ANALYSIS.md`](../../SYSTEM_ANALYSIS.md); the parts on the board are [`HARDWARE.md`](HARDWARE.md); the vendor
software as it shipped is [`STOCK_SYSTEM.md`](STOCK_SYSTEM.md). Claims carry the markers explained in
[How to read a claim](../../SYSTEM_ANALYSIS.md#how-to-read-a-claim-in-this-document).

## What this device is

## What a boot-path write costs to undo

## Physical safety

## SoC, memory and storage

## Display

## Touch

## Audio

## Network and power

## USB

## LEDs, backlight and PWM

## GPIO and pinmux

## I2C

## RTC and hold-up

## ADC and temperature (TWL4030 MADC)

## Serial ports

## Watchdogs

## What is not present

## Boot chain, partitions and recovery

### The chain

**One ROM and one NAND shim start two possible boot chains; which one runs is decided by what is on p1 of the card.**
If you know the Raspberry Pi: the SoC's mask ROM (the Pi's GPU boot ROM) reads a small first-stage file from the FAT
partition (`MLO` here, `bootcode.bin` on the Pi 3 and earlier) whose only job is to wake SDRAM; a bigger loader follows (`u-boot.img`, where
the Pi has `start.elf`), then the kernel; and U-Boot reads an optional text file of settings (`uEnv.txt`, roughly the Pi's
`cmdline.txt` plus `config.txt`). Two things have no Pi counterpart: the OMAP ROM looks in NAND first **[inferred]**, so a
12 KB program there exists only to send it to the card, and the kernel is a U-Boot `uImage` (64-byte header) with the
device tree appended.

```
OMAP3 ROM (in the SoC, cannot be changed)
 └─> NAND /dev/mtd0 "boot" @0x0 (+ mirror @0x20000): "Nuvation NAND-Boot Redirector Ver 1.0"
       TI GP header, 12,548 B, load addr 0x40200800 (SRAM). Prints a banner on UART2 (115200).
       Writes a software boot configuration "MMC1" (0x480029C0, pointer at 0x48002910), then
       warm-resets via PRM_RSTCTRL. It loads nothing itself; the ROM loads MLO without any check by it.
 └─> OMAP3 ROM again: loads MLO from FAT p1 of the card (bootable, 70.6 MB) to 0x40200800
 └─> SPL (the MLO file): clocks, pinmux, SDRAM, then the next stage from FAT p1
 └─> U-Boot proper  ──>  kernel uImage-system (appended DTB)  ──>  Linux 7.3.4 (ours; the vendor's is 4.14.52), root=/dev/mmcblk0p3 (ours; the vendor's is p6)
```

The redirector was disassembled from a dump of `mtd0` (measured). The two chains differ from the SPL's file name on:

| Stage | Vendor chain | Our chain |
|---|---|---|
| SPL | `mlo`, U-Boot SPL 2015.07 | `MLO` (FAT is case-blind: the same directory entry), mainline SPL from `uboot/rw20-board.patch` |
| SPL loads | `u-boot.bin` (raw) | `u-boot.img` (legacy uImage, load/entry `0x80100000`) — the mainline SPL does **not** load `u-boot.bin` |
| U-Boot | 2015.07 Gumstix-Overo derivative, board `rw20`, prompt `rw20 # `; build date varies per unit | v2026.10, prompt `arca # `, no persistent environment; build notes `uboot/BUILD.md` |
| Before booting | `bootcmd`: `mmc dev 0; mmc rescan; cb_getinfo 0x82000000` — the custom command reads `ctrlblock.bin` ([control block](STOCK_SYSTEM.md#control-block-and-boot_tracker)) | `preboot` imports `uEnv.txt` if present (whitelist `bootargs`, `optargs`, `kernel`, `fallback`, `bootdelay`), then the `bootdelay` (1 s) |
| Chooses the kernel | `cb_boot_mode` `system`: `uImage-system`; `bootstrap`: `uImage-bootstrap` + `ramfilesys.gz` | `uImage-system`, else `uImage-fallback` (names overridable by `uEnv.txt`); no `cb_getinfo`, so `ctrlblock.bin` is never read |
| Boots it | `sysargs` then `bootm` ([environment](#the-u-boot-environment-cannot-be-persisted)) | `fatload` then `bootm`, ATAGs + the DTB appended in the image; `bootm` returning (bad image) falls through to the fallback |

**The two chains program the SoC identically** — measured with `uboot/tools/dump-boot-regs.sh`, 251 registers (padconf, SDRC, CM,
PRM, GPMC), the vendor's chain against ours. `.188` 2026-10-11 and `.115` on a warm reboot: byte-identical. `.115` 2026-10-12, booted
from a generated card, both dumps with the backlight at 0: 249 identical, 0 faults, **two differ** — `CM_FCLKEN1_CORE` (0x48004A00)
0x4000 against 0xC000 (bit 15, `EN_I2C1`) and `CM_IDLEST_CKGEN` (0x48004D20) 0xA0B against 0xA0F (bit 2, the 96 MHz clock, I2C's
functional clock); a repeat dump gave the same. **[inferred]** Kernel runtime state, not bootloader setup: measured on that card
`i2c1_fck` enable count 1, `48070000.i2c` `runtime_status` active, `twl4030-usb` (the only TWL child with runtime PM) active, musb mode
`a_host`; and the same U-Boot build gave 0xC000/0xA0F on `.188` and 0x4000/0xA0B on `.115`'s old card. **Take both dumps with the
backlight in the same state:** `CM_FCLKEN_PER` (0x48005000) bit 10 (`EN_GPT9`) follows it, and with it off GPT9's registers bus-fault
**[inferred]**: GPT9 is the backlight PWM; seen on both units. **Not covered by the comparison:** the PMIC (TWL4030), the GPIO banks,
McBSP, `CONTROL_DEVCONF*`, `CM_CLKOUT_CTRL`. A card reader undoes a bad `MLO` or `u-boot.img`, JTAG a bad `mtd0` ([boot-path write costs](#what-a-boot-path-write-costs-to-undo)).

**p1, file by file** — md5 and `grep -a 'U-Boot'` on the p1 of four units, 2026-10-09; the last three rows are ours:

| File | What it is | Read by | Notes |
|---|---|---|---|
| `mlo` | the SPL | the ROM, after the redirector's reset | **differs per unit**: three vendor builds, 2017-08-06 (53,260 B), 2021-04-06 and 2021-12-13 (50,336 B); any one boots on any unit (operator, cross-booted cards). Ours replaces it in place |
| `mlo.vendor` | a copy of the vendor's `mlo` kept beside ours on the test unit | nothing | the undo: copy it back over `mlo` |
| `u-boot.bin` | vendor U-Boot, with `cb_getinfo` | the vendor SPL | the same build as that unit's `mlo` |
| `u-boot-sd.bin` | **byte-identical to `u-boot.bin`** on all four (md5 `34550b9c…`) | neither chain | — |
| `ctrlblock.bin` | the 28-byte control block, [control block](STOCK_SYSTEM.md#control-block-and-boot_tracker) | vendor `cb_getinfo`; userspace `/opt/sbin/ctrlblk` | **identical** on all four (md5 `e9ec9adb…`) |
| `uImage-bootstrap`, `ramfilesys.gz` | the vendor's recovery/upgrade kernel and ramdisk | vendor U-Boot in `bootstrap` mode | deleted from our card |
| `uImage-system` | the kernel: 64 B header + zImage + appended DTB (`CONFIG_ARM_APPENDED_DTB=y`; no `.dtb` file exists). The vendor's original is 5,225,796 B (zImage 5,158,728 B, DTB 67,004 B @ `0x4eb788`) | both U-Boots | ours: `kernel/README.md` |
| `u-boot.img` | our U-Boot proper | our SPL | placed by hand |
| `uImage-fallback` | a kernel tried when `uImage-system` fails to load or boot | our U-Boot | placed by hand |
| `uEnv.txt` | optional settings, template `uboot/uEnv.txt` | our U-Boot (`preboot`) | missing or empty = the built-in defaults |

A card from `rootfs/make-card-image.sh` carries none of the vendor files: its p1 holds our `MLO`, `u-boot.img`, `uImage-system`,
`uImage-fallback` (a second copy of the same kernel) and `uEnv.txt` ([partitions](#partitions)). On a unit that still has the vendor's p1,
`mlo.vendor` and the last three rows are placed by hand.

**The kernel command line** has three sources: U-Boot's string (vendor: `sysargs` plus words U-Boot appends; ours: the built-in default, or
`bootargs` from `uEnv.txt`, with `optargs` appended), passed in the ATAGs (neither the vendor DTB, `usb_host/original.dts`, nor `kernel/dts/`
sets `bootargs`); then the words built into the kernel by `CMDLINE_EXTEND`, appended after it (`CONFIG_CMDLINE` in `kernel/config-7.3.4`). The line
on `.188` under our chain (`/proc/cmdline`, 2026-10-11) is U-Boot's words up to `rootwait`, then the kernel's own:

| Word | Comes from | Read by |
|---|---|---|
| `console=ttyO1,115200n8` | U-Boot (`${console}`) | the kernel console: UART2 gets every printk ([serial ports](#serial-ports)) |
| `vram=12M` | U-Boot | **nothing**: the parameter is `omap2fb.vram` (`module_param_named` in `omapfb-main.c`; module name `omap2fb` per `omap2fb-y` in the Makefile, read from source; built in), so this bare word ends in init's environment — measured, `/proc/1/environ` on `.188`. The value `12M` is `[inferred]` from the vendor's unexpanded `${vram}` |
| `initcall_blacklist=fb_logo_late_init` | U-Boot | `init/main.c`: skips `fb_logo_late_init` (`drivers/video/logo/logo.c`), which marks the boot logos freed; skipped, they stay usable `[inferred]` |
| `consoleblank=0` | U-Boot | `drivers/tty/vt/vt.c` (`core_param`): the text console never blanks |
| `mpurate=auto` | U-Boot | **nothing**: no occurrence in the 4.14.52 tree, and it is in init's environment (measured, as `vram`). Inherited from the Overo lineage `[inferred]` |
| `root=/dev/mmcblk0p3 rw rootfstype=ext4 rootwait` | U-Boot | `init/do_mounts.c`; by position, never by UUID. Built-in default of `uboot/rw20-board.patch`; the capture above was taken on the earlier layout (`p6`), and p3 is built, **not yet booted** |
| `vt.global_cursor_default=0` | kernel `CMDLINE_EXTEND` | `drivers/tty/vt/vt.c`: the console cursor is off by default |
| `usbcore.autosuspend=-1` | kernel `CMDLINE_EXTEND` | `drivers/usb/core/usb.c`: USB autosuspend off; set in `CONFIG_CMDLINE` of `kernel/config-7.3.4` |
| `console=tty0` | kernel `CMDLINE_EXTEND` | the kernel console: the panel; last, so it is `/dev/console` while `ttyO1` keeps every printk |


### Partitions

**Our card** (`rootfs/make-card-image.sh`; the layout is `ARCA_LAYOUT` in `lib/arca-identify.sh`): MBR, three primary partitions, measured on the built image
(`~/rw-card-out/f148.img`, 3293184 sectors = 1608 MiB, so it fits a nominal 2 GB card **[inferred]**). **Host-verified (`tests/card_layout_test.sh`) and booted
on one unit (`.188`, 2026-10-13/14, `[n=1]`): the ROM and SPL load from p1 with this table, `root=/dev/mmcblk0p3`, p2 is mounted on `/home/root/log` and receives logs, and the
SSH host key under `/home/root/data/ssh` kept its fingerprint over two reboots. Not looked at: the Control Panel log and monitor pages reading p2 `[unverified]`.**

| Partition | Type | Start, size | Mount | Contents |
|---|---|---|---|---|
| p1 | FAT32, label `ARCABOOT`, type `0c`, bootable | 63, 144522 sectors (70.6 MB), byte-identical to the vendor's | none | Boot files, listed in [the chain](#the-chain). **The DTB is inside `uImage-system`** — no separate `.dtb` file exists. |
| p2 | ext4, label `arca-log` | 147456, 2097152 sectors = 1 GiB, fixed | `/home/root/log` | System logs |
| p3 | ext4, label `arca-root` | 2244608, 1048576 sectors = 512 MiB, **last so it can grow** | `/` | Root filesystem; 193,880 KiB used with the full bundle. `/home/root/data` is a **plain directory on it**: settings, scores, calibration, the SSH host key and ScummVM saves live here, so a reflash wipes them (Control Panel → Backup, [§5.3](../../SYSTEM_ANALYSIS.md#53-app-launcher-and-manifests)) |

`resize2fs` offline from 512 MiB to 30 GiB ran clean (measured); an online grow of the mounted root ran clean on `.188` (`[n=1]`, 512 MiB to 6520 MiB in 17 s, no reboot; kernel log "resized filesystem to 1669120"). `rootfs/board/arca/overlay/etc/init.d/growroot` (`S07growroot`) does it at every boot when p3 has a tail: `resizepart` for the kernel, the four size bytes of the MBR entry, then `resize2fs`; a freshly flashed `f149.img` did it by itself at its first boot on `.188` (`[n=1]`, 8 GB card; syslog "resizing filesystem from 131072 to 1669120 blocks").
U-Boot's built-in root is `/dev/mmcblk0p3` (`uboot/rw20-board.patch`); `make-card-image.sh` refuses an older `u-boot.img` (`root=` p6) via `arca_uboot_root_ok`.
**The vendor's card** (measured on RW09 and a second unit):

| Partition | Type | Size | Mount | Contents |
|---|---|---|---|---|
| p1 | FAT32 | 70.6 MB | `/var/volatile/boot` | Boot files, listed in [the chain](#the-chain). |
| p2 | ext3 | 256 MB | `/home/root/data` | Application data |
| p3 | ext3 | 250 MB | `/home/root/log` | System logs |
| p5 | ext3 | 1500 MB | `/home/root/backup` | Firmware backup, incl. `factory/` upgrade images + `.md5` files |
| p6 | ext3 | ~981 MB | `/` | Root filesystem |

p1's files, their roles and readers: [the chain](#the-chain). The vendor's p1 is FAT32 made by `mkdosfs` with 1-sector clusters
(measured on two units), and sectors 1..62 between the MBR and p1 are zero on both. ⚠️ **The four vendor files cannot go into a
published image:** U-Boot is GPL-2.0, these builds are modified, and no source is published, so a redistributor cannot offer the
corresponding source. `rootfs/make-card-image.sh` writes
the partition table itself at the positions above, formats p1 the same way, and puts only our `MLO` (first), `u-boot.img`,
`uImage-system`, `uImage-fallback` and `uEnv.txt` on it.


Windows may add a `System Volume Information` directory to p1 when it writes a card. **It is ignored**: no boot stage reads it
and no script writes p1 today (costs: `lib/CLAUDE.md`, *p1: what writing it costs*).

> **Gotcha — the vendor's p6 is ext3, mounted by the ext4 driver.** U-Boot passes `rootfstype=ext4` and the ext4
> driver happily mounts the ext3 filesystem. **Do not reformat a vendor root as ext4 in place.** The converse also fails: `mke2fs -t ext3 -O none` makes a journal-less (ext2) filesystem that the kernel refuses as ext3 with `EINVAL`.

Live usage (vendor card): root 47 % used (474 MB free), data 40 %, log 4 %.

**The vendor layout is the identity there; the UUIDs are not.** Measured across two units of the same firmware
build (`/etc/version` `20180309123456`), the partition table is byte-identical — same start sector
and same size for p1, p2, p3, p5 and p6:

```text
p1 : start=      63, size= 144522, type=c, bootable
p2 : start=  144585, size= 514080, type=83
p3 : start=  658665, size= 498015, type=83
p4 : start= 1156680,               type=5    (extended container)
p5 : start= 1156743, size=2939832, type=83
p6 : start= 4096638, size=2008062, type=83
p7 : start= 6104763,               type=82   (swap)
```

p4 and p7 sizes differ between units — they absorb the difference in physical card size (two nominal
4 GB cards measured 3.71 and 3.86 GiB), so **do not pin them**.

⚠️ **Every filesystem UUID differs per unit — all four of them.** A UUID is assigned at mkfs time and
units are mkfs'd independently at the factory, so two RoomWizards on identical firmware share none:

| | p2 | p3 | p5 | p6 (`/`) |
|---|---|---|---|---|
| RW09 | `d5758df8` | `da4cda60` | `26a7a226` | `108a1490` |
| a second unit | `2932baf1` | `d4d5ddbd` | `0f17045a` | `8acefb02` |

**Nothing on the device consumes a UUID.** U-Boot passes `root=` by device name (compiled in: p6 on the vendor card, p3 on ours, and
there is no `saveenv`, see [the environment](#the-u-boot-environment-cannot-be-persisted)), and the vendor `/etc/fstab` names `/dev/mmcblk0p{2,3,5,7}`. Both are by position,
so the root partition *is* the rootfs and cannot be renumbered. Host tooling identifies a card by layout and a rootfs
by content — `lib/arca-identify.sh`, `lib/CLAUDE.md`.

### NAND is effectively unused

There **is** NAND (`U13`, Micron MT29F2G16ABBEAHC, 256 MiB SLC, 16-bit, BCH8), but only `mtd0`
holds anything. Everything else reads blank (`ff ff ff ff ...`):

| Partition | Size | Contents |
|---|---|---|
| `mtd0` boot | — | 12 KB Nuvation redirector (the u-boot slot @0x80000 is blank) |
| `mtd1` nandkernel | 11 M | **blank** |
| `mtd2` sdkernel | 11 M | **blank** |
| `mtd3` bootstrap | 92 M | **blank** |
| `mtd4` scratch | 11 M | **blank** — 11 MB of free space that survives an SD reflash |
| `mtd5` controlblock | 4 M | **blank** |

**This is a pure SD-boot device with a 12 KB NAND shim.** That shim is the only irreplaceable
non-SD component, and there is no reason ever to write to it. (Writing `/dev/mtd4` is safe;
`mtd0` is not.)

⚠️ **Bare `blkid` probes `mtdblock0` and the kernel prints `ecc unrecoverable error`,
`print_req_error: I/O error, dev mtdblock0, sector 0` and `Buffer I/O error` on the console, i.e. the
panel.** Measured on `.188` on our own root: read-only, and the unit boots through that redirector, so it is
intact. Why the kernel's ECC rejects it is `[inferred]` (a different ECC layout than the ROM's), not
measured. Probe block devices by name, never bare `blkid`.

### The U-Boot environment cannot be persisted

**This section is the vendor U-Boot's.** Ours has no persistent environment either; its variables and `uEnv.txt` are in [the chain](#the-chain).

`u-boot.bin` contains `setenv`, `printenv`, `editenv` and `showvar` but **no `saveenv`** — verified,
zero occurrences of the string. It is built `CONFIG_ENV_IS_NOWHERE`, consistent with the absence of
`fw_printenv`/`fw_setenv` on the device, no `/etc/fw_env.config`, and no `environ` MTD partition.

> **You cannot brick this device through the bootloader environment.** Every reset restores the
> compiled-in defaults verbatim. Anything typed at the `rw20 #` prompt is a one-shot experiment.

Recovered defaults:

```
bootdelay=1                      # 1 second to interrupt into the "rw20 # " prompt
console=ttyO1,115200n8
mmcdev=0
loadaddr=0x82000000
sysroot=/dev/mmcblk0p6 rw
sysrootfstype=ext4 rootwait
sysargs=setenv bootargs console=${console} vram=${vram} initcall_blacklist=fb_logo_late_init \
        consoleblank=0 mpurate=${mpurate} root=${sysroot} rootfstype=${sysrootfstype}
loadsysimage=fatload mmc ${mmcdev} ${loadaddr} uImage-system
sysboot=echo Booting from mmc ...; run sysargs; bootm ${loadaddr}
loadbootscript=fatload mmc ${mmcdev} ${loadaddr} boot.scr
bootscript=echo Running bootscript from mmc ...; source ${loadaddr}
```

Available commands include `ext4load`, `tftpboot`, `usb`, `i2c`, `mmc`, `nboot`, plus the custom
`cb_getinfo`.

> **Gotcha — `boot.scr` is a trap.** Support is compiled in but **`bootcmd` never calls it**.
> Dropping a `boot.scr` on p1 does *not* override the boot. Overrides require the serial prompt or
> replacing `uImage-system` itself.

### Integrity checking

**Nothing is cryptographically signed. There is no secure boot.**

- **No boot-time MD5 verification of the kernel.** The only integrity gate on `uImage-system` is
  its uImage header CRC + data CRC, which `mkimage` writes. ⚠️ The data CRC must be computed *before*
  the header CRC — the header carries the data CRC, so the other order signs a header that is already
  stale, and these two CRCs are the only thing standing between a bad write and a unit that does not
  come up with no serial console to say why.
- **No `.md5` files exist on p1.**

**Packaging an image we build** — the recipe, the `-C none` rule and the round-trip proof against the vendor header are in `kernel/README.md`; `kernel/build-image.sh` is the one implementation.

### Recovery

**Three independent layers. JTAG is not one of them.**

**Layer 1 — the untouched-kernel trick (zero-cost rollback).** The vendor `bootcmd` is hardcoded to
`fatload ... uImage-system`. Stage experiments under a *different filename* and leave
`uImage-system` alone; a failed experiment is undone by a power cycle.

⚠️ **One deliberate exception, and it costs Layer 1 on that unit: our own kernel image.** `uImage-system`
is the only file `bootcmd` will load and U-Boot has no `saveenv`, so a unit that boots our image by itself
requires replacing that name in place — a manual operator step today, always with a verified backup of the running
image first ([kernel/README.md](../../kernel/README.md)). Copying that backup back is the undo while SSH
answers; otherwise it is Layer 2.

**Layer 2 — pull the card.** The whole system is on removable microSD (`mmcblk0`, root
`mmcblk0p3` on our card, `p6` on the vendor's). `dd` a known-good backup back, roughly 10 minutes. **This is the working recovery
loop for this project:** pop the card, reimage, set up DHCP, SSH back in. ⚠️ It is also the *only*
recovery from a `uImage-system` that does not boot (short of copying the backup back in a card reader)
— nothing runs before the kernel loads, so there is no SSH and no serial console to fix it from.

**Layer 3 — the serial console**, if you ever wire it up. `bootdelay=1` gives a one-second window
to the U-Boot prompt (`arca #` ours, `rw20 #` the vendor's); a root shell is already running there. See
[Serial ports](#serial-ports). The loop it enables, with a card backup taken first: stage the
experiment under a **new** filename on p1, interrupt into the prompt, `fatload mmc 0 0x82000000 uImage-test;
run sysargs; bootm 0x82000000`. If it panics, power-cycle and do **not** interrupt — `bootcmd` loads the
untouched `uImage-system` and nothing has changed state. Promote only after several clean boots, keeping
the old image under another name.
### Reading a failed boot by the two side LEDs

With no SSH to ask, the LEDs and the serial console are the only witnesses; the states below are
**our** U-Boot's (the vendor chain lights them differently), and the line of the U-Boot build that drives each is in `uboot/BUILD.md`. A good cold boot, from
power-on (seconds off two videos, approximate): green at 0; yellow (both lit), then red, at 1; green at 2; off at 3 (`ledoff`: the card answered); `redx3` and
`greenx3` at 3 to 4, which the eye reads as **two** blinks each because the third pulse stays lit — red until `greenx3`, green until Linux takes the pads at
about 5; dark and a black screen to 8; at 8 the screen comes on, the LED turns yellow (Linux has taken the LEDs over **[inferred]**) and kernel messages start
(operator, 2026-10-15). **The last LED state shows where it stopped** (steady = working on that stage, or hung there; **blinking is a failure the code detected**):

| LED | Meaning |
|---|---|
| dark from the start | the SPL never reached its first stage: `MLO` missing or unreadable, or the redirector's reset did not happen **[inferred]** |
| red, then red + green (both lit) | the SPL got through SDRAM; stays red = the SDRAM test failed |
| red + green steady | the SPL is stuck before handing over: loading `u-boot.img` (missing, unreadable), or an SPL exception |
| red blinking, 2 Hz | a detected failure in the SPL or in U-Boot; the serial console has the reason |
| green, then red, then stuck | U-Boot started and is stuck early (relocation, timer, memory, serial) |
| red + green (U-Boot's) | U-Boot is stuck before MMC and environment init |
| green | U-Boot is waiting out its `bootdelay`, or has no `bootcmd`, or the card does not answer |
| dark | the card answered; loading the kernel (or the fallback) failed or hung (also dark for the seconds a 5 MB load takes) |
| three red flashes | the kernel file was loaded; the command line is being built |
| three green flashes | `bootm` was reached. Still green = `bootm` hung or the kernel died before touching the pads; dark = Linux took the pads **[inferred]**; dark then red flashes again = the first image was bad and the fallback ran |
| yellow blinking, 2 Hz | U-Boot ran to its end and nothing booted: neither `uImage-system` nor `uImage-fallback` loaded. Ctrl-C on the serial console stops the blinking at the prompt (steady yellow) |

A flash sequence that freezes part-way means U-Boot's timer is dead **[inferred]**. The red blink in `hang()` and the yellow blink at the end have not run on
hardware **[unverified]**. Make one change per boot and look at the panel before the next: a failed boot leaves no other diagnostic, so two changes at once
cannot be told apart; the post-mortem after that is mounting p2 offline and reading `messages`, which helps only if the boot got as far as syslog.

> **JTAG is required only if you damage the 12 KB NAND redirector (`mtd0`)** — a bad `mlo`/`u-boot.bin`
> on p1 is undone in a card reader ([boot-path write costs](#what-a-boot-path-write-costs-to-undo)). `P3` is a TI-14 JTAG header
> **[inferred]** if it ever does.

## Software stack as we run it

Our own Buildroot root starts only the services listed in `rootfs/CLAUDE.md` (our boot links); the Steelcase stack, cron and its software watchdog are absent from it ([watchdogs](#watchdogs) for what that watchdog does on a stock unit; the stack as shipped: [STOCK_SYSTEM.md](STOCK_SYSTEM.md#the-stock-software-stack-as-shipped)). `/var/log` is a symlink to `/home/root/log`, i.e. p2 on our card.

⚠️ **On our own Buildroot root, OpenSSH `sshd` does not listen until the kernel's crng is initialised, and with
no seed that takes ~2 min after boot.** Measured twice on `.188`: 09:20:34 to 09:22:42, and rc 5 at 09:43:44
to sshd listening at 09:45:50. BusyBox `seedrng` (`rootfs/board/arca/overlay/etc/init.d/seedrng`, link
`S01seedrng`) cut it to 1 s (rc 5 10:02:17, sshd 10:02:18). The first boot of a new card has no seed and stays slow.

⚠️ **A first boot with no seed prints a handful of "uninitialized urandom read" lines; the second boot prints none, bar one different line.** Measured on `.188`, 2026-10-12, card `arca-card-20261012b`: the first boot's dmesg held 7 lines (`seedrng` 256 B, `udevd` 16 B twice, `tr` 8192 B twice, `avahi-daemon` 4 B, plus "4 callbacks suppressed"), and `/var/lib/seedrng` held `seed.no-credit`. The second boot, read at 1 min uptime with `udevd` and `avahi-daemon` running, printed 0: `seed.credit`, "fast init done", "crng init done". One line remains on it: `random: get_random_u32 called from bucket_table_alloc+0xf8/0x24c with crng_init=0`. **[inferred]** The first-boot lines cannot be avoided: a fresh card has no seed, and a seed baked into the image would be shared by every card made from it. **Operator-observed:** none of these lines shows on the console or in the Control Panel log viewer.

⚠️ **`/var/log` is a symlink to `/home/root/log`, i.e. p2 on our card (p3 on the vendor's), and `syslogd` holds three files there
open.** Measured from `/proc/<pid>/fd` on a unit in service, 2026-08-05: `messages` (its target per

## Build facts

### Crash record: static hard-float ScummVM

**Measured (March 2026):** a static hard-float ScummVM build died with **SIGSEGV before `main()`**,
no output and no log; `dmesg` showed `PC is at 0x40` with `r0 : ffffffda` (capture:
`scummvm-arca/SCUMMVM_DEV.md`). Its link line was not recorded beyond `--whole-archive -lpthread`.
**Hypothesis, unproven:** glibc 2.31's pthread init calls `clock_gettime64` (syscall 403, kernel 5.1+),
gets `-ENOSYS` on 4.14.52, then dereferences a NULL VDSO pointer. Against it: glibc falls back to
syscall 263 on `-ENOSYS` (inferred), and `vnc_client` links `-static` with plain `-lpthread`, calls
`pthread_create` and ships. The script kept `--whole-archive` until 2026-09-01, so the "fix" was not
applied then. Nothing links with it now; the rule is to use plain `-lpthread`.

### Soft-float ABI and the rootfs libraries

⚠️ **RW20: the device's userspace is soft-float ABI, so a dynamic binary needs `arm-linux-gnueabi`.** Vendor
binaries read `soft-float ABI`, VFPv3, interpreter `/lib/ld-linux.so.3`; a `gnueabihf` binary asks for
`/lib/ld-linux-armhf.so.3`, which is absent, and could not call a softfp libc anyway. Measured 2026-09-27:
`arm-linux-gnueabi-gcc`/`g++` 9.4 (glibc 2.31, libstdc++ 6.0.28 — the device's own) with `-march=armv7-a
-mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp` built snake, ScummVM and an alsa-lib 1.2.1.2 client that run
on the device's libraries; without `-march` it targets armv5. On the rootfs: libz 1.2.11, libpng16 1.6.37,
libdbus-1 1.12, glib 2.62, `dbus-daemon`; absent: BlueZ, libsbc. Check with `readelf -hl <bin>`.

## Kernel history

⚠️ **Everything below up to the table is a measurement on a 4.14.52 image of ours (2026-09/10)** and is kept for what it says about the
vendor kernel and the hardware; the state of the 7.3.4 image, its patches and its open items are in [kernel/README.md](../../kernel/README.md).
Not yet done on 7.3.4 `[unverified]`: suspend and power management, the review of `dropped-symbols.txt`, the `ti-soc-thermal` sensor
(reads as unreliable), and the module recipes under `usb_host/` and `bluetooth/`, which still target the 4.14.52 tree.

**The ruling, so this is not re-litigated: an image of ours boots, and what is left is work rather than
unknowns — measured 2026-09-23 on `.188`.** Built from this tree plus the one source patch in the table
below and written over `uImage-system`, it takes DHCP and answers SSH ~50 s after power-on. It comes up
exactly as the table predicts: no `/dev/fb0` (omapfb `failed to setup` — no panel driver), no touch evdev,
and the out-of-tree `xpad`/`joydev`/`snd_usb_audio` load. USB host needs one config symbol the vendor
config lacks — why, and what DMA needs: [kernel/README.md](../../kernel/README.md).
**Each boot warning or error that is not fixed is benign** (`grep -E '\.(err|warn) ' /var/log/messages`, `.188` 2026-10-15; causes read from source, not traced on the unit): `omap2_set_init_voltage: unable to find boot up OPP` for `vdd_mpu_iva`/`vdd_core` because a DT boot registers no OPP table for those devices (`arch/arm/mach-omap2/pm.c:135`; `omap3_opp_init` has no caller), so the voltages stay as the boot loader and `twl4030-power` left them; `omapfb … failed to setup` and `omap-twl4030 sound … -517` are first-probe deferrals that bind later in the same log (measured); `mcbsp2/3_sidetone using broken dt data` is the second `ti,hwmods` entry of the mainline `omap3.dtsi` node (`omap_hwmod.c:2462`); `sr_init: No PMIC hook` because 4.14 has no TWL4030 SmartReflex PMIC driver (`drivers/power/avs/smartreflex.c:1049`); `gpmc_mem_init: disabling cs 0` because the boot loader leaves CS0 mapped at 0x0, while the LAN9221 is on CS5 [inferred]; `hid-generic … unknown main item tag 0x0` is the Xbox One BT pad's report descriptor; bluetoothd's `Can't get HIDP connection info`, once per pad connect, is BlueZ 5.66 asking before the kernel session exists (`profiles/input/device.c`) [inferred]; bluetoothd's `Failed to reset Adv Monitors: Unknown Command (0x01)`, once per adapter, is BlueZ 5.66 sending `MGMT_OP_REMOVE_ADV_MONITOR` (`src/adapter.c` `reset_adv_monitors`), which the 4.14 mgmt interface (1.14) lacks; LE advertisement monitoring is unused here; `twl4030_madc: supply vusb3v1 not found, using dummy regulator` because the DT gives MADC no `vusb3v1-supply`, and adding one would make MADC hold the LDO the USB PHY driver also switches and may change the ADCIN3..6 readings [inferred from `twl4030-madc.c:889`].

**Verification is the cost that scales, but the exposure is one step.** A kernel that fails to boot does
not trigger recovery: U-Boot prints `Failure to load system kernel image` and lands at the `rw20 #`
prompt with nothing changed ([Boot chain and recovery](#boot-chain-partitions-and-recovery)). Booting an alternate
*filename* needs that prompt, so it needs the console; overwriting `uImage-system` does not, and its
recovery is a card pull plus copying a backup back onto p1 (plain FAT). ⚠️ **Assert an image over SSH,
never by the panel**, which stays blank until the panel driver exists; from SSH on, every panel and touch
iteration is a `.ko` copied over, and touch itself still ends at an operator ([Touch](#touch)).

**Mainline stays the policy, and the DRM/KMS reason does not apply.** `omapdrm` would give `/dev/fb0` only through
`CONFIG_DRM_FBDEV_EMULATION`, a **fixed** pixel format, while this project switches bpp at runtime in three components
([Display](#display)), and the DSS overlay sysfs is gone. That the emulation would *reject* the switch is **[inferred]**.
Mainline 7.3.4 still carries `omapfb` (`drivers/video/fbdev/omap2/omapfb/`, own `dss/`), and `kernel/config-7.3.4` builds it with
`DRM_OMAP` off, so the switch and the overlay sysfs stay as on 4.14 (panel lit and retro cores running, `.188`, 2026-11-14/15,
[measured]; the 32/16 bpp switch itself was not isolated [unverified]).

⚠️ **What a rebuild does not buy: enumeration.** "Recompile the kernel and the USB problems go away" is
not true and has been proposed. It buys the config defects above and the *ability* to patch the driver.
It does **not** buy enumeration reliability: a cold port stays dark because VBUS here is driven solely
by the DEVCTL `SESSION` bit and nothing sets that bit on a port that probed with an empty socket
([USB](#usb)) — no `.config` option changes which code writes that register, so this needs a
**driver change**, which a rebuild enables rather than performs. The userspace one-tap RESCAN is the
answer until such a change is written and measured; the refuted mechanisms are tabulated in
`usb_host/README.md`.

---

## Hardware policy

**Use the device as delivered: no modification to the board.** Settled by the operator 2026-09-06, and it
is a scope rule rather than a feasibility claim — several of the things it rules out are entirely doable.
⚠️ **The no-soldering half has been spent once, deliberately:** the operator fitted the `P4` console
header 2026-09, for the boot visibility an image we build otherwise has no way to get
([Serial ports](#serial-ports)). The rule stands for everything else.

**What it excludes.** Anything whose first step is a wire, a pad or an iron. The two worked examples:

| Ruled out | Why it was tempting | What was actually possible |
|---|---|---|
| The six idle MADC general-purpose channels ([ADC and temperature](#adc-and-temperature-twl4030-madc)) | a potentiometer on one channel is a real analogue paddle, and two plus `/dev/dsp` is a whole controller with no USB | nothing in software reaches them — `ADCIN2..ADCIN7` have no populated test point, so an input device needs one physically wired to a channel |
| XBee wireless | the header is on the board | closed on **value**, not on difficulty — a BGA pin could have been patched up |

⚠️ **This is why an entry that reads "needs a reachable pad" is out of scope, not merely expensive** —
and it is a different judgement from [Kernel policy](../../SYSTEM_ANALYSIS.md#7-kernel-policy), where the tree is ours to change
and an image is the deliverable. Here the tree is fine and the *board* is the boundary.

**What it does not exclude**, and these stay good candidates: every reading obtainable through a driver
already probing. `in_voltage9` is the RTC supercap, `cat`-able today with no wire — a "backup cell low" warning is
Control Panel work. The SoC temperature needs the OMAP3 thermal driver first ([ADC and temperature](#adc-and-temperature-twl4030-madc)). The rule bars adding a *sensor*, not surfacing one.
