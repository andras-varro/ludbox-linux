# Improvement Plan

**Open work only.** Finished items are not listed here — the code and `git log` are the record.

**How to read this**

- **B**n = bug, **F**n = feature, **D**n = doc/infra, **C**n = cleanup. IDs are never reused or
  renumbered, because commit messages cite them. ⚠️ **Nothing outside this file may cite one** — an entry
  is deleted the moment it closes, so any citation elsewhere has a scheduled expiry built in
  (`tests/doc_check.sh` group B counts them, resolving or not). To find a closed one: `git log --grep=B13i`.
- **Status is one word after the heading:**

  | Status | Means |
  |---|---|
  | `open` | Nothing has shipped. Found by reading the code; not reproduced on the device. |
  | `open, confirmed <date>` | Reproduced — on the panel or by running the command. Still unfixed. |

- **A recorded cause and a prescribed fix are both hypotheses.** `open, confirmed` means the
  *symptom* reproduced and nothing more. Reproduce it, then find the cause yourself; and when an
  entry says "compare with X", read X. See `CLAUDE.md` → *Working style*.
- Kernel work is in scope; the image is `kernel/build-image.sh` on mainline 7.3.4. What stays excluded is in [Out of Scope](#out-of-scope).

**Before starting anything, read [`SYSTEM_ANALYSIS.md`](SYSTEM_ANALYSIS.md) §1 — *Read this first*.**
Device facts live there; this file holds only what we intend to *do* about them.

---

## Needs a human at the panel

**No request is outstanding.** Past an app's first screen a check is scripted with `arca_tap` (`CLAUDE.md` → *Non-obvious
constraints*); what still needs a human is what an eye or a finger judges, and panel time is the project's scarce
resource: price the check before requesting it, group requests into **one checklist**, split an item when
only part of it is gated, and record the answer with the confidence it was given — "I think it works" is a
hedge, and a verdict is a weaker answer than a description, so say which one the next item needs.

---

## Bugs

Operator reports against v3.2.2 (2026-12-03) and v3.3.0 (2026-12-08); not reproduced unless the status says so.

### B89. Networking stops after an address change until reboot — open, operator report 2026-12-03, future

Joining Wi-Fi and then unplugging the LAN cable leaves the unit without working networking until a reboot. **Done when**
an address or interface change keeps the unit reachable without a reboot.

### B97. The Update page offers an older release as an update — open, operator report 2026-12-08 (Pi 3, v3.3.0 card)

A unit on v3.3.0, with v3.2.3 still the latest published release, shows "Latest: v3.2.3, Update available: YES", and Install
starts downloading the older release. **Done when** the page offers an update only when the latest release is newer than the
running one (an older or equal one reads "up to date"), with a host test for older, equal and newer tags.

### B99. Bluetooth headset audio breaks up and stops on a Pi 3 — open, operator report 2026-12-08 (v3.3.0 card), not reproduced

Two symptoms on the same unit. Ludfin playback broke up at track start, with the visualiser on, and in plain playback; the same
app with the visualiser played about 8 minutes on the wired headphone jack without a breakup (operator, the same day), so the
operator takes it for a Bluetooth problem [inferred]. And while a Retro game ran, sound through the paired headset stopped; the headset still shows as connected, and the Audio page cannot
play through it either. Measured the same day on that unit: AVDTP `Suspend`/`Abort` timeouts, then bluealsa listed only the SCO
PCM, then every HCI command timed out (`command 0x041f tx timeout`; HCI Reset `0x0c03` `-110`) and `bluetoothctl power` failed:
the onboard BCM43430A1 (`hci_uart_bcm`, PL011) had wedged. Unbinding and rebinding `serial0-0` on `hci_uart_bcm` recovered it.
Cause of the stall unknown; the unit was on Wi-Fi (same combo chip) [inferred candidate]; under-voltage unmeasured (no
`get_throttled` node). Operator decision the same day: no manual reset button; the Bluetooth service recovers a wedged
controller by itself (rebind the driver of `hci0`'s device) and logs each recovery with the last `hci0:` kernel line; and an A/B
on the Pi 3 (long Ludfin and Retro sessions with the headset, on Wi-Fi versus Ethernet with Wi-Fi off) to find the cause. **Done when** the
cause is found and the headset plays without breakups and keeps playing, or recovers without a re-pair.

---

## Features

Userspace.

---

### F173. Ludkino: fall back to the software decoder when the hardware one fails — open, operator request 2026-12-08

The decoder is chosen once at startup, by whether an H.264 m2m device exists (`jv_url.c`, `jfvideo.c`), and the choice also
shapes the stream request (`jv_core.c`: H.264 stereo for the hardware path; the libavcodec path decodes only the MPEG stream it
asks for). So when `vid_dec_hw_open` fails (`vid_player.c`), the stream already arriving cannot be played and playback fails.
**Done when** a failed hardware open, before the first picture, re-requests the stream with the software limits and plays it
once through libavcodec, logs the switch, and a host test shows one software retry and no loop.

### F174. Update page: block the page during a download, with Cancel — open, operator request 2026-12-08

During a download the page can be left, and the download runs on unseen. **Done when** a download shows a modal dialog with
progress and a Cancel button that stops the download and removes the partial file, and the page cannot be left otherwise.

### F145. Update a unit from a bundle — open, operator request 2026-10-10, not designed

Two package kinds: a ready-to-use generic card image (`.img`) and a bundle update. The bundle update installs only what changed
(per component), and the upstream it fetches from is configurable (today `deploy-all.sh --from-release` fixes one). A bundle-based
update normally avoids reflashing, so the unit keeps its host keys. **Done when** a unit updates from a bundle with only the changed
components installed, from a configured upstream.

Operator 2026-12-04, three more parts, in this order:

1. **Pi 3 and Pi 4 updates.** The device side already picks its asset by board: `device-files/arca-update` `board()` reads
   `/proc/device-tree/compatible` and asks for `<stem>-update-rw20` or `-rpi4` (a Pi 3 also maps to `rpi4`). The gap is
   `release.sh`, which builds and signs only `UPDATE_BOARD=rw20`. Build, sign and publish one asset per board, each with
   that board's provision groups (`arca_provision_board_groups`); a board-specific step goes in the asset's own plan.
2. **Kernel and deeper system parts**, with a way back: the RW20's U-Boot fallback kernel and the Pi's `tryboot`
   (boot the new kernel once, commit only after it comes up). The Pi half is written, not yet run on hardware with a real
   update: one asset for both Pis with `update/kernel-rpi3/` and `update/kernel-rpi4/` parts, `arca-update` choosing the part
   by `compatible` and the driver by `/proc/device-tree/chosen/bootloader` (firmware `tryboot` on both Pis, no U-Boot). The Pi
   half ran on hardware in the v3.3.0 device tests (2026-12-07, Pi 3 and Pi 400). Open: the RW20 driver; `kdrv_rw20_check` in
   `device-files/arca-update` refuses a kernel part. What the RW20 has today (`uboot/BUILD.md`, read, not measured): `rwboot`
   boots `uImage-fallback` only when `uImage-system` fails to load or fails its CRC, never after a kernel that loads and then
   hangs, and that path is untested; `ENV_IS_NOWHERE`, so no boot counter survives a reset; the card image writes the same kernel
   to both files. Proposal, not agreed: U-Boot built with FAT write; the updater writes `uImage-trial` and `trial=1` into
   `uEnv.txt`; U-Boot writes `trial=0` before booting the trial kernel, so a hang ends in a watchdog reset onto `uImage-system`;
   Keep copies the trial kernel to both names, revert records it as bad (as on the Pi). The first such update replaces
   `u-boot.img` with no way back but a re-flash: try it on a desk unit first.
3. **Hybrid update signing, remaining:** the signer, verifier and device check exist (Ed25519 `.sig` plus ML-DSA-65 `.sig2`,
   both required). Open: the release Docker image (`build-env/`, OpenSSL 1.1.1) has no OpenSSL >= 3.5 signer, so
   `build-env/run.sh --key` cannot yet make a signed asset; and a hybrid-signed update has not been tried on a device.
   Measured 2026-12-05 on a Pi 3 (side-load of the Docker-built, hybrid-signed Pi asset): both signatures verified, the
   install and the trial reboot ran, and the self-test reverted it with "no /dev/input/event*" because no keyboard, pad or
   touch was attached. Operator ruling the same day: a missing input device fails only if the unit had one before the
   update, otherwise it is a warning (now in `arca-selftest`, like sound); not yet re-run on a device.
4. **Side-loading for testing:** apply a signed update from a USB stick (`usb0/update`) and from one fixed directory on
   the device, through the same verify-backup-install path as a download.

Operator 2026-12-04: the kernel update with fallback may be implemented and tested on the three desk test units (RW20 and
both Pis); they exist for this. Rulings the same day:

- **The RW20 boot partition and U-Boot may be changed** for update support and security. Kernel releases are named `7.3.4-arca<N>`.
- **Health is a self-test shipped inside the update**, not SSH (it may be disabled): the launcher stays up without respawning,
  the display, input and sound devices are present, no oops, a memory floor, CPU only as a gross limit. When it passes, the user
  is asked: a fourth power-menu entry "Keep update and reboot" makes the update permanent; a plain reboot reverts it.
- **Nothing is deleted or overwritten until the user keeps the update**: every overwritten or removed file goes to a shadow
  directory with a list of added files, and not keeping it rolls back. User data is outside the shadow.
- **Automatic kernel revert on every board**, the BeagleBone included, and after a revert the next boot shows a
  short message saying what happened. Suckless: one small mechanism. The Pis revert through the firmware's `tryboot`;
  proposal for the RW20 and the BeagleBone, not yet agreed: U-Boot's boot counter
  (`bootcount`/`bootlimit`/`altbootcmd`), the hardware watchdog turning a hang into a counted failed boot.
- **One package per board carries apps and kernel together**, so app and kernel versions never mix; the kernel is
  written only when its version (`7.3.4-arca<N>`) differs from the running one.

### F106. Support BeagleBone Black boards — open, operator idea 2026-10-01, future

The operator inherited many BeagleBone Black boards (photos: `boards/bbb/photos/beaglebone-black-board-{1,2}.jpg`). **Measured from the
photos:** TI AM3358 (Cortex-A8, 1 GHz — also no hardware integer divide), TPS65217C PMIC, 512 MB DDR3,
eMMC, SMSC LAN8710A PHY, an NXP HDMI framer to micro-HDMI, USB-A host, mini-USB, microSD, P8/P9 headers.

**Inferred, not built:** our apps need only `/dev/fb0`, evdev and ALSA, so the differences are board-specific —
no touch panel, other LED/backlight/watchdog paths, no speaker GPIO or bezel, 5 V power. That points to a
**board-profile layer** under `common/hardware.c`, `common/touch_input.c` and `provision.sh` rather than
`#ifdef`s. Our binaries are soft-float against the Arca rootfs while stock BBB Debian is hard-float, so
this ties to our own root filesystem (`rootfs/`; one rootfs for both boards). A BBB wants a mainline kernel with DRM fbdev emulation; the
Steelcase RoomWizard stays on omapfb, which the 7.3.4 image keeps (`panel-dpi`, per `kernel/README.md`). **Done when** the first question is answered: which board-specific
paths a launcher plus one game actually touch, listed from a BBB boot.

**Future scope, operator-agreed, not scheduled:** mouse-only operation of the launcher, Control Panel and games, for a unit with no touch and no keyboard or pad. The operator has a RoomWizard whose touch is broken, and a BeagleBone has no touch. The mouse pointer in the launcher and the Control Panel exists and is operator-verified; the games still take no mouse pointer.

### Potential ideas (not planned)

Recorded so they are not lost; none has an owner or a design.

- Meeting or home dashboard: clock, weather and a calendar (ICS) feed, with the red and green LEDs as busy and free, the device's original role.
- Home Assistant or MQTT control panel: buttons on the touch screen, state shown on the LEDs. Operator decision: Alexa integration is not a goal (no public local API).
- Notification display: an HTTP push (for example ntfy) shown on screen with an LED flash.
- Touch drawing board or whiteboard.
- Ambient sound or white-noise generator on `common/audio_gen.c`.

## Structural and cleanup

### C10. Make a deep game state reachable without playing to it — open

`brick_breaker`'s indestructible bricks only exist from **level 5 up**, so verifying them costs a full
play session of somebody's time. A `--level N` argument or a debug entry in the pause dialog turns it into
one launch, and would serve any future level-dependent bug; generalise to the other games where a state is
expensive to reach. **Operator ruling: a test-only command-line switch is acceptable** — the launcher
passes no arguments, so such a flag is reachable over SSH and deliberately not from the panel, which is
what a test entry point wants. `brick_breaker` already has both halves (`--test` and a pause toggle), so
its level-5 problem is open on the level number, not on the mechanism. A pause-dialog toggle (the shape
Office Runner's TRAINING toggle in `platformer.c` uses) is reachable by `arca_tap` taps, so a mode
with no CLI entry is still script-checkable; a CLI switch only makes the deep state cheaper to reach.

### C20. Shared controls: check the widget changes on a panel — open, code done 2026-12-05

The code is in the widgets (`list_view`, `top_bar`, `icon_grid`); what is left is checking it on a panel. Unverified: Backup SELECT ALL and its
arrows (needs a USB stick holding a backup); whether Down moves the focus on the Control Panel Apps page; the Up arrow; the X and back in
Retro, Jellyfin and Ludkino; a first tap on a Control Panel home tile that once did nothing (a second tap opened Display) [n=1].
**Done when** each is seen working, or a defect is filed.

---

## Out of Scope

Recorded so the decision is not re-litigated. Anything needing a connector, a populated device or a wire
is out under [`#8-hardware-policy`](SYSTEM_ANALYSIS.md#8-hardware-policy); a kernel config symbol on its own
blocks nothing, since we build the image. Requesting GPL source from Steelcase stays ruled out and
is needed for nothing ([`#7-kernel-policy`](SYSTEM_ANALYSIS.md#7-kernel-policy)).

| Item | Blocked by | Detail |
|------|---|---|
| Enable the two EHCI USB host ports | **Nowhere to plug in** — no second USB connector and no unpopulated footprint on the board, so `CONFIG_USB_EHCI_HCD` is not what blocks this and an image we build gains nothing here | [`#36-usb`](SYSTEM_ANALYSIS.md#36-usb) |
| SPI | Four controllers `okay` in the DT and `CONFIG_SPI` unset, but **nothing is on the bus** — no children are declared, and putting a device there needs a wire | [`#314-what-is-not-present`](SYSTEM_ANALYSIS.md#314-what-is-not-present) |
| Piezo buzzer on TWL4030 PWM | **Needs a wire**, and all 3 dmtimer PWMs are taken; `CONFIG_PWM_TWL` is the cheap half | [`#39-i2c`](SYSTEM_ANALYSIS.md#39-i2c) |
| `omapdrm` instead of `omapfb` | **Operator decision: the 7.3.4 image keeps `omapfb`** (`panel-dpi`, [`kernel/README.md`](kernel/README.md#driver-state-on-734)); `omapdrm` would break the runtime bpp switching and the DSS overlay sysfs | [`#7-kernel-policy`](SYSTEM_ANALYSIS.md#7-kernel-policy) |
| Ambient-light sensor / auto-backlight | **No such hardware.** The teardown found no sensor and, decisively, no aperture, window or light pipe anywhere in the enclosure — a sensor would have nothing to sense even if fitted. ⚠️ Do **not** probe for it: `pv02_app 5` can hang I2C bus 1, which carries the PMIC. *Time-of-day* dimming needs no sensor and is still available. | [`#39-i2c`](SYSTEM_ANALYSIS.md#39-i2c) |
| Serial console | Located and pinned out (`P4`), then declined: the recovery loop is *pull the card, reimage, DHCP, SSH*, and since NAND and U-Boot stay untouched the card **is** the entire failure surface. Serial would add boot visibility, not recovery capability. Revisit only if NAND or U-Boot ever get written — or once we are iterating on our own images (F101), where serial is the only channel that shows *why* one failed to boot, though fitting `P4` is itself a board change. | [`#312-serial-ports`](SYSTEM_ANALYSIS.md#312-serial-ports) |

**Note:** enabling **UART3** as a `ttyO2` is *not* in this table — it may be reachable by patching the
appended DTB, which needs no kernel source ([`#312-serial-ports`](SYSTEM_ANALYSIS.md#312-serial-ports)).

⚠️ **Operator ruling, 2026-09-06: no further USB work beyond USB audio.** Enumeration-at-probe is closed
and that is a result rather than a gap — three mechanisms read out of the MUSB driver were each applied
and **refuted on hardware**, and the answer that ships is the one-tap RESCAN, verified on a panel. Before
anyone proposes a fourth theory, read the refuted table in `usb_host/README.md`, which names the one
never-attempted candidate and the question any candidate must answer first. **The operator ruling of 2026-10-15 lifts this
for USB storage** (the file manager and the Backup page); the enumeration-at-probe closure above stands.

**Bundles hold built artifacts only — settled**, because the one consumer that installs device scripts runs
from a clone and has `device-files/` beside it either way.
