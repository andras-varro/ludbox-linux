# The RoomWizard as shipped: what we learned

The vendor-era material: what Steelcase's software stack, partitions, network files, cron jobs and kernel did on a unit
as it left the factory, as far as we measured it. None of it runs on a unit with our image; it is kept because it explains
what a unit still in vendor state does, and because recovery work sometimes starts from one. The tree that last
commissioned the vendor root filesystem is the git tag `last-vendor-rootfs`; the archived origin repository is
<https://github.com/andras-varro/roomwizard>. What is true about the board as we run it is [`SYSTEM.md`](SYSTEM.md).

## Vendor U-Boot: a Gumstix Overo derivative

**The vendor U-Boot is a Gumstix Overo derivative** (its strings carry Overo's "Unrecognized expansion board" and
`rw20-storm`). **The SDRAM setup it leaves behind**, read with `devmem` on `.188` 2026-10-09 and found as the same words in one
table in all three vendor SPLs: 256 MB on CS0 only (`SDRC_MCFG_0` `0x03588099`, CS1 disabled), `ACTIM_CTRLA_0`
`0x7AE1B4C6`, `ACTIM_CTRLB_0` `0x00024217`, `RFR_CTRL_0` `0x0005E601`, `MR_0` `0x32`, `CS_CFG` `0x2`, `SHARING` `0x100`,
`DLLA_CTRL` `0xA`. Clocks: 13 MHz sys_clk, core 332 MHz, L3 166 MHz, MPU 600 MHz. The refresh word is the 200 MHz table's,
so at 166 MHz refresh runs about every 9.1 µs [inferred from the decode].

## Vendor boot-ROM words on the kernel command line

Under the vendor U-Boot the command line also carries `curBoot1`, `curBoot2`, `prmRstSt`, `coldBoot1`, `coldBoot2` (boot-ROM status words, appended by the vendor U-Boot `[inferred]`: the recovered `sysargs` lacks them). Nothing in our
tree reads them; the vendor rootfs's `/opt/sbin/getBootStatus.sh` parses them out of `/proc/cmdline` into `/var/volatile/tmp/bootROMStatus`, and the `/opt/sbin/ctrlblk` binary names that script
(`grep -a`; whether it runs it is `[unverified]`). Our U-Boot appends none of them.

## What occupies each partition of the vendor card

Measured 2026-08-05 on the second captured card, stock and
uncommissioned. `/home/root/{data,log,backup}` are **mount points**, so a rootfs mounted offline shows
all three empty; the vendor's config and logs are on the other partitions.

| Partition | Used | Largest items |
|---|---|---|
| p6 `/` | 379 MB | `/usr` 223 MB (`/usr/lib` 138, `/usr/share` 60) · `/opt` 142 MB (`openjre-8` 93, `jetty-9-4-11` 43). **Everything outside `/usr` and `/opt` totals 15 MB** |
| p2 `/home/root/data` | 144 MB | `cron/` **131 MB** — a *log*, not the spool · `test.hex` 10 MB · `websign/` 220 KB, the network config of [network and power](SYSTEM.md#network-and-power) |
| p3 `/home/root/log` | 31 MB | `jetty_logs` 18 MB · `browser.err` 8 MB · `messages` 4 MB |
| p5 `/home/root/backup` | 492 MB | `factory/` **472 MB** — vendor upgrade/restore images plus `.md5` files · `websigns/` 15 MB |

**`/usr/lib`'s 138 MB is a kiosk-browser stack that nothing in this project uses** — `libwebkit2gtk`,
`libicudata`, `libjavascriptcoregtk`, `libgtk-3`, the X11 and gstreamer trees, a spell checker — served by
`/etc/init.d/browser`, with `Xorg.0.log` and p3's `browser.err` as its output. Every component here draws
straight to `/dev/fb0`, so none of it is linked or loaded. `/usr/lib` also holds `libpython3.8`, `perl5/`
and `ts/` (tslib), which are worth keeping.

**The vendor's upgrade machinery is on disk and its payload is p5's `factory/`:**
`/etc/init.d/startautoupgrade`, `/opt/sbin/upgrade_logger.sh`, `IsUpgradeRunning` on p5, and the
litter of `upgradeProgressListener_upgradeStatus=*` files dropped in `/` show it has run.
**[unverified]** whether it can still fire unattended — nobody has established it either way.

**Vendor p5 content, measured on `.188` (2026-10-09):** `factory/nand_boot_redirect_oob.bin` (135168 B, plus
`.md5`), `factory/uImage-system-original` (5225796 B), `factory/upgrade.conf`, `serialno` and `pointercal`.
The full-card backup holds them.

## Control block and boot_tracker

**Binary:** `/opt/sbin/ctrlblk` · **Storage:** `ctrlblock.bin`, 28 bytes, on FAT32 p1 — not in
NAND, not in the U-Boot environment.

| Field | Values |
|---|---|
| `boot_from` | `bootstrap` \| `system` |
| `upgrade_type` | `factory` \| `field` |
| `boot_tracker` | 0–2 (failure counter) |
| `fwversion` | firmware version string |

Verified behaviour:

- U-Boot's `cb_getinfo` **only reads** it, setting `cb_boot_mode`, `cb_upgrade_type`,
  `cb_boot_tracker`. It never writes.
- It is incremented or reset only by **userspace** `/opt/sbin/ctrlblk`, driven by
  `/etc/init.d/ctrlblk` (`S40ctrlblk`), which acts only when `BOOTMODE=system && TRACKER==1` —
  i.e. the single boot immediately after a firmware upgrade.
- **`/opt/sbin/fail.sh` does not exist on this device.** The automatic recovery path that older
  notes referred to is already dismantled.

> **Therefore a kernel that fails to boot does not increment `boot_tracker` and does not trigger
> recovery mode.** U-Boot prints `Failure to load system kernel image`, `bootcmd` falls through,
> and you land at the `rw20 #` prompt. Nothing has changed state.

## The vendor upgrade package and its MD5 layers

- The MD5 scheme that *does* exist guards the **upgrade package** on p5
  (`/home/root/backup/factory/`), and is checked by scripts inside the bootstrap ramdisk, in three
  layers: the whole package (`upgrade.cpio.gz.md5`); each partition image
  (`sd_rootfs_part.img.md5`, `sd_boot_archive.tar.gz.md5`, `sd_data_part.img.md5`,
  `sd_log_part.img.md5`); and a post-write read-back comparison after each `dd`, with up to 3
  retries per partition and exit code 6 on final failure. Modify anything in that tree and every
  `.md5` beside it has to be regenerated.

## The stock software stack (as shipped)

```
Linux (SysVinit)   4.14.52 on firmware 4.13.1.0 — the release decides the kernel, see below
  -> X11 / Xorg
    -> WebKit browser (Epiphany), home page http://localhost/frontpanel/pages/index.html
      -> Jetty 9.4.11  (/opt/jetty-9-4-11/, init script /etc/init.d/webserver)
        -> OpenJRE 8   (/opt/openjre-8/)
          -> Steelcase room-booking application
            -> HSQLDB 2.0.0  (/home/root/data/rwdb/)
            -> Interbase     (/opt/interbase/data/websign.gdb, legacy)
```

This entire stack is removed or disabled in game mode. Java 8 still exists at `/opt/openjre-8/` if
something needs it; Python requires cross-compiled ARM binaries.

**⚠️ The firmware release is per unit and it decides the kernel — do not assume the unit in front of you
is the one this document was measured on.** `/etc/firmware.version` names it, `/etc/issue` the Yocto
version, `/lib/modules/` the kernel. `4.13.1.0` and `4.12.0.0` are both Yocto 3.1.4 on **4.14.52** and
the reference unit is `4.13.1.0`, so that is what was measured here; `4.7.1.0` is Yocto 1.8 on
**4.1.32** (two cards). So `uImage-system` is per-release rather than a constant — different md5, tree at
a different offset — and anything gated on that file's *identity* is gated on the release.

## Stock image details

**mDNS on the stock image:** `S30avahi-daemon` is absent while `/usr/sbin/avahi-daemon`, `/etc/avahi/` and
`/etc/init.d/avahi-daemon` are present, so the daemon never runs there.

On the stock image `/var/log` is `/home/root/log` (p3 on the vendor card) and `syslogd` also holds `upgrade.log` and `concurrent.log` open, besides `messages` (measured from `/proc/<pid>/fd` on a unit in service, 2026-08-05): truncate them, never unlink. Stock-only logs: `/var/log/browser.{out,err}` and `/var/log/jettystart`.

`/var/cron/tabs/root` as a dangling symlink and `/home/root/data` as an empty mount point, so it can
neither read nor write the crontab. The mounts of [partitions](SYSTEM.md#partitions) are not optional.

### 5.3 App launcher and manifests

`/etc/init.d/arca-app` reads `/opt/arca/default-app` and **respawns that binary
whenever it exits** — which is how quitting a game returns you to the launcher.

## The vendor kernel and what an image of ours must supply

**The tree in the repo is a working build tree.** `usb_host/linux-4.14.52/` is vanilla upstream 4.14.52,
not Steelcase source — but `kernel/build-bt-modules.sh` configures it from our image config
plus `olddefconfig`, and the `.ko`s in `usb_host/modules/` are **measured** building from it and loading
there (`vermagic=4.14.52`); the image is packaged by the recipe in
[Boot chain and recovery](SYSTEM.md#boot-chain-partitions-and-recovery). ⚠️ **The device is not running vanilla 4.14.52,
though.** Its config carries `CONFIG_CPU_SPECTRE` and `CONFIG_HARDEN_BRANCH_PREDICTOR`, absent for 32-bit
ARM in .52, so the vendor built with post-.52 stable backports (gcc 9.3.0 under Yocto — the 2018 build
date is not the build year). **Find a vendor change by function size, not by config — measured
2026-09-23:** of 31114 functions common to the vendor's `/proc/kallsyms` and our `System.map`, 55 differ in
size, and the boot-relevant one was `smsc911x_drv_probe` (2788 vs 2692 B); vendor-only symbols are just
`panjit_ts_*`, `sharp_*`, the rw20 logo, `__mach_desc_RW20` and the Spectre set (`cpu_ca17_*`). Disassemble
the decompressed vendor `Image` and resolve its calls through that `kallsyms`. What a 4.14.52 image must supply (on 7.3.4 each row is answered by a patch in `kernel/patches/`, the DT `kernel/dts/rw20.dts` or the touch module, not by a vendor symbol; the current dropped-symbol list is `dropped-symbols.txt` from `build-image.sh`):

| `/proc/config.gz` symbol | Absent from vanilla 4.14.52 | Cost |
|---|---|---|
| `CONFIG_SMSC911X=y` (survives `olddefconfig`) | the vendor's reset pulse in `smsc911x_drv_probe` | ⚠️ **no network at all, so an unpatched image answers nothing — measured 2026-09-23.** The vendor DT's `smsc,lan9221` node (GPMC CS5, `0x2c000000`) flags `reset-gpios = <&gpio1 17 0>` active-high; vanilla requests it `GPIOD_OUT_LOW` and never touches it again (`drivers/net/ethernet/smsc/smsc911x.c:453-455`), so the pin sits low, while the vendor probe drives it 0, sleeps 100 ms, drives it 1 (**measured** by disassembly), and the vendor kernel's `/sys/kernel/debug/gpio` shows `gpio-17 (reset) out hi`. That the LAN9221's reset is active-low is **[inferred]**, confirmed by outcome: with `kernel/patches/smsc911x-reset-pulse.patch` reproducing the pulse, `eth0` probes and takes DHCP. No config diff and no compatible-string check can see this — the node is claimed and the driver built in |
| `CONFIG_FB_OMAP2_PANEL_SHARP_LQ070Y3LG4A=y` | no `panel-sharp-lq070y3lg4a.c`, ever | **a blank panel, and not fixable by config** — the vendor DTB's `/display` is `compatible = "sharp,lq070y3lg4a"` alone, vanilla's `panel-dpi` matches only `omapdss,panel-dpi` (`displays/panel-dpi.c`, and `omapdss-boot-init.c` prepends the prefix), and a compatible string does not degrade — so nothing in the tree claims that node. `CONFIG_FB_OMAP2_PANEL_DPI=y` is **already set**. **Solved by DT, no driver — measured 2026-09-23 on `.188`**: `kernel/dts/rw20.dts` declares that node for stock `panel-dpi` (the measurement was taken with the same node made by an edit of the vendor DTB; the current DTS differs from that running tree by no hardware property) with the timings from [Display](SYSTEM.md#display) and hogs the other two control lines high from DT (`gpio-hog`, `gpiolib-of.c:244-264`), and the panel lights on our image; state and the remaining defects are in [`kernel/README.md`](../../kernel/README.md). ⚠️ **measured**: the vendor panel driver exposes no `bind`/`unbind`, so unlike touch this cannot be rehearsed on the running kernel |
| `arch/arm/boot/dts/omap3-rw20.dts` | absent | **low, and measured rather than asserted since 2026-09-21.** Every unique `compatible` string in the vendor DTB was checked against this tree (116 of them): all but twelve are claimed by a driver; nine more appear only in vanilla `.dts` files but are decorative CPU/DSP/bus-identity nodes, or are rescued by a driver-matched second string in the same property exactly as vanilla boards do it (`ti,omap3-l4-core` then `simple-bus`, `smsc,lan9221` then `smsc,lan9115`); one is `status = "disabled"`. **Exactly two enabled nodes have no possible binder — the panel and the touchscreen, both already rows in this table.** ⚠️ A claimed node can still fail at probe, which this check cannot see — the `smsc911x` row is that case. `kernel/build-image.sh` appends a DTB and packages the image with `mkimage`, so the packaging half is solved |
| `CONFIG_TOUCHSCREEN_PANJIT=y` | no `panjit*.c`; vanilla's `TOUCHSCREEN_USB_PANJIT` is an unrelated USB driver | **a dead touchscreen**, from a silent drop. ⚠️ **Not written from specs — adapted, measured 2026-09-21**: the tree already holds a same-family driver, `drivers/input/touchscreen/cy8ctmg110_ts.c` — I2C, `tristate`, register map at `:41-50` — and it bursts nine bytes from reg 3, spanning the second coordinate pair and the finger count, then discards the second point exactly as `panjit_ts` does ([Touch](SYSTEM.md#touch)). It is platform-data-only (`:187-190` returns `-ENODEV` without pdata), so the work is an `of_match_table`, gpiod for its legacy integer GPIO calls, a falling IRQ for its `IRQF_TRIGGER_RISING`, the hardcoded `759x465` range, and slot reporting for the pair it already reads. ⚠️ **The 110→120 delta is closed — measured 2026-09-21**: a nine-byte read from reg 3 on `/dev/i2c-2` matches that register map byte-for-byte, so the adaptation is against a known layout rather than a guessed one, and [Touch](SYSTEM.md#touch) carries the map, the 12-bit `0..4095` range that replaces the hardcoded `759x465`, and the `0x0fff` flag mask a port must apply. ⚠️ **And it is rehearsable before any image exists — measured**: `/sys/bus/i2c/drivers/panjit_ts/` carries `bind` and `unbind` with device `2-0003`, so a replacement module can evict the vendor driver on the running kernel, with a reboot as the undo and no write to p1. ⚠️ **Reading the controller needs not even that**: `I2C_RDWR` carries the target address inside each `i2c_msg` and never consults the busy list that makes `I2C_SLAVE` return `-EBUSY` (`drivers/i2c/i2c-dev.c`), so the map above was read with the vendor driver bound and serving touch normally — nothing to evict and nothing to undo. `input_mt_*` is exported there too, so multi-touch needs no image either |
| `CONFIG_OMAP_PACKAGE_CUS`, `CONFIG_MACH_RW20` | the vendor board file, absent | **nothing at all, and this row is closed — measured 2026-09-21.** Neither symbol can drive a line of code in this tree: `OMAP_PACKAGE_CUS` is a bare unreferenced `bool` (`arch/arm/mach-omap2/Kconfig:180`) and `omap3_mux_init` does not exist anywhere in 4.14.52, the legacy `omap_mux` layer having been deleted upstream before this release — so a vendor board file calling it would not even link. The machine descriptor is moot for the same reason it looked dangerous: DT match scores a descriptor by the **1-based position** of the string it hits in the root `compatible` list (`drivers/of/fdt.c:94-113`), the vendor root is `"ti,omap3-rw20", "ti,omap3"`, and vanilla's `OMAP3_DT` claims the second at score 2 (`board-generic.c:122`) — nothing matches the first, so `OMAP3_DT` wins and the image gets the full generic OMAP3 init (`omap3430_init_early`, then `omap_generic_init`). ⚠️ **And `MACH_RW20` is inert on the vendor kernel too — measured 2026-09-23:** its `__mach_desc_RW20` is field-for-field vanilla's `Generic OMAP3 (Flattened Device Tree)` (the same seven callbacks, `omap_reserve` through `omap3xxx_restart`), differing only in name and compatible, and `debug_ll_addr` is identical code in both (UART2 `0x4806c000`, `ttyO1`). None of that path touches pinmux, which matches a DTB bringing its own: 27 `pinmux` nodes, 11 `_pins` blocks, 13 `pinctrl-0`/`pinctrl-names` consumers including `/display`, and the audio binding (`ti,omap-twl4030`) |
| `CONFIG_LOGO_LINUX_RW20_CLUT224` | a vendor boot logo | **cosmetic** — and the running kernel suppresses it anyway with `initcall_blacklist=fb_logo_late_init` in `bootargs`, so an image we build is free to carry its own |

## Vendor host name, network files and mDNS

Vendor-image behaviour, kept as a record (the image we ship generates its own host name: see [3.5](../../SYSTEM_ANALYSIS.md#35-network-and-power)).

**Host name and resolution — the image ships a broken one.** `/etc/hostname` on the vendor rootfs
is `RW09`, and `/etc/hosts` carries an extra *non-loopback* line mapping that same name to an
external address that is unreachable from anywhere these units are used:

```text
127.0.0.1 localhost
<external address> RW09.<external domain> RW09
```

Two defects in one file. The name is **baked into the image** rather than generated, so every unit
cloned from it claims `RW09` — which is also where this repo's name for the reference unit came
from. And on a stock image **the device's own name resolves to a dead address**, so anything that
resolves its own hostname gets the wrong answer.

**⚠️ The vendor regenerates all four network files on every boot, so editing them is not the last
word.** `/opt/sbin/networkmanager` — a 24,894-byte shell script, started by `/etc/init.d/networkmanager`
and **byte-identical on both captured cards** — rewrites these from `/home/root/data/websign/net.*`:

| File | Written by | From |
|---|---|---|
| `/etc/hosts` | `set_manual()`: truncated to `# Generated by PV networkmanager` + `127.0.0.1 localhost`, then `<ip> <name>` appended | `net.ipaddress`, `net.hostname` |
| `/etc/hostname` | `set_manual()` and `set_dhcp()` | `net.hostname` |
| `/etc/resolv.conf` | truncated and rewritten | `net.dnsserver` |
| `/etc/dhclient.conf` → `send host-name` | `set_dhcp()` — **this is the name a DHCP server, and therefore a router's device list, sees** | `net.hostname` |

- **`websign/net.mode` selects the branch, and `manual` makes the unit unreachable.** `dhcp` runs
  `dhclient eth0`; `manual` runs `ifconfig eth0 <net.ipaddress> netmask <net.netmask> up` and **never
  sends a DHCP request** — so the unit appears in no lease list and answers only on whatever subnet its
  previous owner used. A stock card can ship either way: one captured unit is `manual`, with a static
  RFC-1918 address on its previous owner's subnet and `net.hostname = null`, and its own syslog records
  `Manual IP Mode detected.` / `Vaild host name found: null` / `status: manual-bound`.
- **Deleting `/home/root/data/websign` makes the script inert for the host name.** Both writers live
  *inside* `set_manual()`/`set_dhcp()`; with `net.mode` unreadable neither branch runs, so `/etc/hosts`
  and `/etc/hostname` are never touched again.
- ⚠️ **The vendor's own validator rejects hyphens.** `net.hostname` is filtered by an awk regex that
  accepts `RW09`, `RW20`, `rwtest` and `null` but **rejects `RW-Test` and `rw-test`**; a rejected name
  logs `Invalid host name detected.` and the DHCP client then announces the hardcoded fallback
  `rwtwenty`. Prefer a hyphen-free name on any unit that still has the vendor stack.
- **There are two dhclient scripts, and only the vendor's rewrites `/etc/hosts`.** `/etc/dhclient-script`
  (vendor, 10,370 bytes) has a `# PV02 Addition` block that on every `BOUND` event writes
  `net.hostname` into `/etc/hostname`, truncates `/etc/hosts` to `127.0.0.1 localhost` and appends
  `<leased-ip> <name>`. `/sbin/dhclient-script` (the stock ifupdown one, 16,772 bytes) contains
  **zero** references to `/etc/hosts`. Which one runs depends on who starts `dhclient`: the vendor
  `networkmanager` passes `-sf /etc/dhclient-script`, while `S40networking` +
  `auto eth0 / iface eth0 inet dhcp` uses the default. So once the `networkmanager` boot link is gone
  **nothing regenerates either file**, which is what makes an offline-set name stick — measured on a
  unit in service, five months of daily `/var/lib/dhcp/dhclient.leases` updates with `/etc/hosts` and
  `/etc/hostname` untouched.
- ⚠️ **`/etc/dhclient.conf`'s `send host-name` is a third copy of the name**, and it is the copy a
  router's device list shows: the vendor image ships `send host-name "RW09";`, and a unit renamed
  months earlier still announced `RW09`. `set-hostname` writes this file too.

**mDNS is present but not started.** `/usr/sbin/avahi-daemon` (109 KB) and a complete
`/etc/init.d/avahi-daemon` are both on the vendor image — there is simply **no `rc5.d` link**, so it
never runs. One symlink enables it (`provision.sh` now adds `S30avahi-daemon`), after which the
unit answers to `<name>.local` and neither SSH nor the deploy scripts need a DHCP-lease hunt. Its
`Required-Start` is `$remote_fs dbus`, so dbus must be running too.
The shipped `enable-wide-area=yes` and
`publish-workstation=no` do not affect `.local` resolution. **Listeners:** the vendor image had UDP 514 (syslogd, no
arguments), UDP 5353 plus a random avahi port, TCP 22, UDP 68; `SYSLOGD="-s -s"` in `/etc/default/syslogd` and avahi
`use-ipv6=no`, `allow-interfaces=eth0`, `enable-wide-area=no`, `enable-reflector=no` leave UDP 68, 5353 and TCP 22 only [measured, `.188`].
⚠️ This is only useful **after** each unit gets a unique name: with the stock image every unit is
`RW09`, and avahi resolves the collision by renaming to `RW09-2.local`, `RW09-3.local` and so on.
**Cost measured on RW09 2026-08-03 — cheap:** ~3.9 MB RSS total (2424 kB `avahi-daemon` + a 1512 kB
chroot helper) of 234 MB, and it does **not** start dbus — `dbus-daemon` was already running at a
lower PID and costs its own 1692 kB regardless.

## Steelcase cron watchdog

**Steelcase software watchdog — cron-based. MUST DISABLE.**

```
*/5 * * * * /opt/sbin/watchdog/watchdog.sh
```

`watchdog.sh` → `watchdog_test.sh` checks whether HSQLDB, Jetty and the browser are running and
whether the browser log is fresh. Any failure exits 100–112, `watchdog_repair.sh` runs, and when
repair fails it calls `/sbin/reboot`. There is a grace period of roughly 65 minutes of "repeat
failure in grace period" before it gives up.

**In game mode those services are all absent, so this reboots the device every ~70 minutes.**

**Our own root carries no cron and none of this.** `/opt/sbin/watchdog` is a *directory* of three scripts
(`watchdog.sh`, `watchdog_repair.sh`, `watchdog_test.sh`) that exists only on the vendor root.
`watchdog_test.sh` skips every check unless `/var/watchdog_test` (or `_checkmem`) exists. The hardware
watchdog above is a separate mechanism and stays.

## The OSS /dev/dsp shim (vendor era)

The vendor-era audio path was the `snd-pcm-oss` emulation at `/dev/dsp`. No client in this tree opens it any more; `native_apps/common/audio_out.c` is ALSA-only ([../../SYSTEM_ANALYSIS.md#34-audio](../../SYSTEM_ANALYSIS.md#34-audio)). The measurements are kept because code comments cite them and the shim is what stock software used. Hardware facts: [SYSTEM.md#audio](SYSTEM.md#audio).

- **The OSS shim adds no conversion when the parameters already match — it cannot reshape a waveform.**
  Every plugin in `snd_pcm_plug_format_plugins()` is gated on a mismatch (`sound/core/oss/pcm_plugin.c:414`
  onward: mu-law, channel reduction, resample, format), and with `S16_LE`/2/44100 granted at **both** layers
  — `SOUND_PCM_READ_*` on our side, `/proc/asound/card0/pcm0p/sub0/hw_params` on the slave's — none is
  built, so the write is a plain copy into the same ring `aplay` fills. `direct` is 0 here, but that only
  runs the *builder*, which then adds nothing. **[source-read, with both endpoint states measured]**
- ⚠️ **The production OSS buffer is 743 ms in 46.4 ms periods, and the shim grants 2048 frames and 16
  periods at EVERY rate and channel count tested** — measured `.188` 2026-08-17 and again 2026-08-18
  (`native_apps/tests/oss_geom.c`, both client configurations) with no `SNDCTL_DSP_SETFRAGMENT`:
  `period_size` **2048** frames, `buffer_size` **32768**, `fragsize` scaling with the frame size alone
  (8192 B stereo, 4096 B mono), against `aplay`'s 5512 / 27560. So at 22050 mono that same 2048 frames is
  **92 ms** and the ring **1486 ms**. It is what any OSS client gets.

⚠️ **Native ALSA's latency win over the shim is ~2× at the period, not the ~24× a 506 ms period would
imply.** `period_size=1024, buffer_size=4096` is **granted exactly** at 48000 (`period_time: 21333` µs)
and at 22050; vanilla `omap-pcm.c:49-52` (`period_bytes_min = 32`, `periods_min = 2`,
`buffer_bytes_max = 128 * 1024`) puts the floor at 8 frames and the ceiling at 32768. **A client that
does not ask for a small period gets a big one, and the shim cannot ask because
`SNDCTL_DSP_SETFRAGMENT` is ignored** — but it settles for 2048 frames, so it is 21 ms against 46 ms.

### The OSS shim is buggy, in six distinct ways

All of these are in `snd-pcm-oss` emulation, not the hardware. ALSA itself works correctly.

1. **A blocking `write()` stalls for hundreds of ms — the ~506 ms figure is that STALL, not a period.**
   The period is 2048 frames (46 ms) and the ring 32768 (743 ms), both measured twice (above), so a
   blocking write waits on the RING draining rather than on a period; the exact 506 ms is unaccounted
   for, and the ~22,317-frame "period" it was read as reproduces in **no** configuration `oss_geom.c`
   tested. Measured effect: 185 ms of audio, 321 ms of silence, repeating — the "bru-bru-bru-KLICK"
   artifact, diagnosed with `native_apps/tests/oss_diag.c`. **Always open `/dev/dsp` with `O_NONBLOCK`**
   and handle `EAGAIN` with a ~5 ms sleep.
2. **Speaker distortion at full scale.** Apply ~50 % software attenuation (`>>1` on int16) before
   writing. ScummVM does this post-mix.
3. **ioctls reset each other.** `SNDCTL_DSP_STEREO` is **silently ignored** (returns `rc=0,
   stereo=1` while the device stays mono — verified with `native_apps/tests/ch_test.c`);
   ⚠️ note the PCM underneath is **stereo-only** (measured above), so what stays mono is the *shim's*
   view of it, with `SND_PCM_OSS_PLUGINS` converting below — *inference from the two measurements, not
   itself measured.*
   `SNDCTL_DSP_SPEED` may reset format and/or channels; `SNDCTL_DSP_SETFMT` may reset speed; and
   set-ioctl output values may not reflect actual device state. **Workaround:** set SPEED → FMT →
   CHANNELS in that order, then read back the truth with `SOUND_PCM_READ_RATE`,
   `SOUND_PCM_READ_BITS`, `SOUND_PCM_READ_CHANNELS`, and use the read-back rate **and the read-back
   channel count**. *Evidence:* at
   22050 Hz music played at half speed; at 48000 Hz it got proportionally worse (~4×), consistent
   with `_outputRate` not matching the real device rate. No client in this tree opens the shim —
   `native_apps/common/audio_out.c` (which ScummVM also links) is ALSA-only.
4. **32-bit `time_t` overflow** is not an OSS bug and now lives in [../../SYSTEM_ANALYSIS.md#66-32-bit-userland-any-armhf-board](../../SYSTEM_ANALYSIS.md#66-32-bit-userland-any-armhf-board).
5. ⚠️ **The shim only hands ALSA WHOLE PERIODS, and an underrun DISCARDS what it was staging.**
   Measured on `.188` 2026-08-15 with `native_apps/tests/audio_mix_test` holding `/dev/dsp` open, from
   `/proc/asound/card0/pcm0p/sub0/`: our `O_NONBLOCK` open negotiates **`period_size` 2048 frames
   (46 ms) / `buffer_size` 32768 (743 ms) / 16 fragments of 8192 B**, and `appl_ptr` steps
   2048 → 4096 → 6144 and **never lands between two periods** — while `SNDCTL_DSP_GETOSPACE` counts the
   partial period the shim is still accumulating. So **a write smaller than one period is invisible to
   ALSA until the period completes**, and a writer that keeps only 1.7 periods queued leaves ALSA one
   playable period: it drains that, `state` goes **`XRUN`**, and the recovery throws the staged bytes
   away. Polled 14 × 40 ms, the cycle is `RUNNING → XRUN → RUNNING` about every **120 ms**, which is
   also the crack rate an operator counted by ear in a 3 s tone.
   **Consequence for any incremental writer here: measure the period and queue a whole number of them,
   at least three.** `native_apps/common/audio_gen.c`'s `audio_pump_lead_frames()` is that rule.
   ⚠️ **`GETOSPACE` over-reports what is really buffered by ~1.3 periods (~60 ms), so a nominal lead is
   worth that much less in real audio.** Measured `.188` 2026-08-18 by `native_apps/tests/oss_keepalive.c`,
   reading `GETOSPACE` and `/proc/asound/card0/pcm0p/sub0/status` at the same instant: `in_flight` stands
   **2650–2670 frames** above the kernel's own `buffer_size − avail` on every `RUNNING` row. A 3-period
   139 ms target therefore holds ~79 ms, falling to **44 ms** at its shallowest under a 33 ms service loop.
   ⚠️ **Hence a never-reset stream must be serviced every ~66 ms or better: 33 and 66 ms produce ZERO dry
   windows, 100 ms empties the ring on 15 of 59 services, and 150 and 200 ms on every one** (one run, one
   continuous stream, swept clean-to-dirty; 150/200 are the probe's own positive control, since both
   exceed the lead arithmetically). ⚠️ **An underrun here is otherwise INVISIBLE** — the shim swallows it,
   and `CONFIG_SND_PCM_XRUN_DEBUG` is unset (`usb_host/device_config:2730`) so neither `xrun_debug` nor a
   `dmesg` trace exists. The two `/proc` witnesses, and the way each of them lies, are in that probe's header. **Known limit, measured `.188` 2026-09-28:** the Mix Bus Test cracks from about 6 simultaneous 440 Hz voices while the screen is fully redrawn (7th with only the readout band repainted), not from clipping (`clip=0 lim=0`); the mechanism is an underrun at `snd_pcm_writei` hidden by `alsa_recover()` **[inferred]**, and the per-sample `sin()` in `audio_gen.c` is the suspected cost. Accepted, not fixed.
6. ⚠️ **The minimum audible tone length is a property of RESTARTING the stream, not of
   `SNDCTL_DSP_RESET`** — removing the reset does not change it. Measured on `.188` 2026-08-15: with the
   ring allowed to empty between sounds, 5–40 ms is inaudible, 60 ms partial, 100 ms clean; with the
   stream **continuously fed** (silence written between sounds; repeated 2026-08-18 on the never-reset
   stream), **5 ms is audible and 20 ms recognisable**. Any claim about
   a minimum tone length must say which regime it was measured under; nothing in the tree clamps it.

⚠️ **But the OSS shim reports the client's REQUEST back as the grant, on either card, so
`SOUND_PCM_READ_*` is not a capability probe.** A mixer asking 22050/1 is answered `granted 22050 Hz
16-bit 1 ch` on `/dev/dsp1` — the card just described, which advertises neither — and identically on
`/dev/dsp`, an A/B whose only variable was the `audio_device` key. Reading the grant back is still
correct, because it is what the shim will deliver; it simply cannot reveal what the card underneath
would have refused. **So a per-device rate preference has nothing to prefer** — the conversion is the
shim's either way, and moving it into a caller would double that caller's mixing and synthesis cost to
remove it.


**As shipped.** The vendor's `init_amixer.sh` never unmutes any mic — corroborating that nothing
was ever wired to the capture path.


## Display and touch as shipped

**Display.** X11/Xorg (`Xorg -br -nolisten tcp -nocursor -pn -dpms vt8 :0`, started by
`/etc/init.d/x11`) hosting a WebKit browser. All removed in game mode; apps render straight to the
framebuffer.

**Touch.** The stock stack used `xinput_calibrator` and `/etc/pointercal.xinput`. Both belong
to the removed X11 stack and are **not** used by anything current.
