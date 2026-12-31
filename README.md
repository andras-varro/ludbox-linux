# Ludbox Linux

User manual (every screen and control): [MANUAL.md](MANUAL.md).

Ludbox Linux turns small display devices into a games and apps box: touch games, a touch
instrument, a terminal, a classic-adventure engine (ScummVM), a music and video player for
your own Jellyfin server, a picture frame, a clock, a remote-desktop viewer and a settings
app (the launcher grid is in section 3). It runs from its own microSD card. Supported boards:

| Board | What it is | Network | Details |
|---|---|---|---|
| **RW20** | The Steelcase RoomWizard wall display (800x480 touch, 600 MHz, no graphics chip) | Ethernet cable, which is also its power (PoE); no Wi-Fi fitted | [`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md), [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md) |
| **Raspberry Pi 4 / 400** | An HDMI monitor, USB keyboard and mouse (touch if the monitor has it) | Ethernet or Wi-Fi (Control Panel, Wi-Fi) | [`boards/rpi4/README.md`](boards/rpi4/README.md) |

Everything is drawn in software, so expect simple games, not modern ones; a Pi runs the same
apps faster and can use the monitor's native resolution where an app asks for it.

It also runs classic consoles and computers through libretro emulators (the **Retro** app):
NES, SNES, Mega Drive, 32X, Master System, Game Gear, PlayStation, Amiga, Atari 5200, Game Boy Advance, DOS and arcade
(MAME 2003-Plus). Commodore 64, ZX Spectrum and Enterprise 128 work too, but are built from
source rather than shipped. **No games, ROMs or BIOS images are included**; you bring your
own. Details: [`retro/README.md`](retro/README.md).

> **No warranty.** Opening an RW20 is feasible but takes care, and an inexperienced
> attempt can break the enclosure or the touch cable. Steelcase and RoomWizard are
> trademarks of their respective owner; this project is unaffiliated with, and not
> endorsed by, Steelcase.

## 1. Before you start

- **Keep the card the unit came with and flash a spare.** Never write over the original.
  Put it back and the unit returns to its old software (an RW20 returns to the Steelcase
  software; a Pi to whatever the card held).
- You need a microSD card of **2 GB or more** and a card writer for your PC. The image is
  1.76 GiB; the system grows to fill a bigger card on first boot.

### RW20: reaching the card

⚠️ **The card socket is inside the unit, but easy to reach.** The microSD card sits on
the main board and you get at it by removing the **back** cover with plastic prying
tools. No screwdriver is needed. First unplug the RJ45 (PoE) cable, since that is the
only power lead. Then pry around the back cover and pop the box open; the card is
right there. Go gently: plastic clips break.

### Raspberry Pi 4 / 400: reaching the card

The card slot is on the board and needs no tools. Power the Pi from its USB-C supply and
connect an HDMI monitor; the image starts at 800x480 and apps that ask for it switch to
the monitor's native mode ([`boards/rpi4/README.md`](boards/rpi4/README.md)).

## 2. Flash, insert, use

1. Download `ludbox-<version>.img.xz` and its `.sha256` file from the project's **Releases**
   page on GitHub, and check the checksum. The file holds the `.xz` hash and, after
   decompressing, the raw `.img` hash. [unverified: which writers take the `.xz` directly]
2. Write the image to the spare card with a card writer (Raspberry Pi Imager, balenaEtcher
   or Rufus, using its "write a disk image" option). This erases the card.
3. Put the card in the unit. **RW20:** refit the back cover; it can sit loosely without fully
   clicking in, which is handy if you re-flash the card later.
4. Power it. **RW20:** connect the **PoE (power over Ethernet) adapter**: the unit gets its power over the
   Ethernet cable. **Pi:** plug in the USB-C supply. For network, plug in a network cable (the network
   needs a DHCP server); a Pi can also use Wi-Fi once set up. It also works with no network at all: every app
   starts, the network apps say so, and plugging the cable in later brings the network up.
5. **The first boot takes several minutes. Do not switch the unit off during it.** The system grows its storage to
   fill the whole card, and for most of that time little changes on the screen, so it can look stuck. The time grows
   with the card's size and with a slower card: an RW20 on a 128 GB card needs about **3 minutes** before the launcher
   appears, and a bigger or slower card can take longer. Switching off part-way risks the card's file system; if the
   unit then does not start, flash the card again. This happens once: later boots are fast.
   What you will see on an RW20: the two LEDs flash for the first few seconds; after about 8 seconds the screen comes
   on and boot text scrolls; it pauses a little (around 11 seconds) at "starting udevd"; then the unit names itself
   (`arca-` plus four random hex digits; "arca" is the project's codename and shows up in names like this) and spends
   about 2 minutes 20 seconds growing its storage, with little on screen. With no DHCP server it then waits about
   15 seconds for the network and carries on without it. **Pi:** the first-boot timings are unmeasured.
   [unverified: times on RW20 cards other than 128 GB]
   What the LEDs mean on an RW20: [`boards/rw20/SYSTEM.md#what-the-two-leds-mean-user-view`](boards/rw20/SYSTEM.md#what-the-two-leds-mean-user-view).
6. The launcher appears: a grid of tiles. Tap one to start it. Leaving an app returns to
   the launcher. The mark at the top left shows the network: a cable when wired, Wi-Fi arcs by signal (moving while it connects), dim with a red cross when offline. Tap it for the Wi-Fi or Network page.
7. If the status line says **NOT CALIBRATED**, open Control Panel, **Input**,
   **CALIBRATE**, and tap the targets as shown. Touch calibration is fitted per unit and
   is not part of the image.

Besides touch, a USB keyboard, mouse and Xbox 360 controller work in the launcher, the
Control Panel and the games (arrows, Enter/Space, Esc/Backspace to go back). The unit's USB
port on an RW20 is micro-USB, so you need a micro-USB-to-USB (OTG) adapter and/or a USB hub; a Pi has full-size ports. An Xbox
controller needs a **powered** hub.

Games have no on-screen menu button: **hold two fingers on the screen for a second** to pause (or Start / Esc); a hint says so.

## 3. The apps

| Tile | What it is |
|---|---|
| Snake, Tetris, Pong, Brick Breaker, SameGame, Frogger, Coffee Run, Office Runner (a platformer), Tap-a-Theremin | Games. They take touch, keyboard and pad. Scores are kept. Pause a game (two fingers held for a second, Esc, or a pad's Start) for RESUME, SAVE, RETIRE (end the round and score it) or EXIT: a paused or interrupted round is kept, and the game offers to continue it at the next start; SAVE keeps a round in one of three slots, which LOAD on the game's menu brings back. Backup item **Saved games** copies both. Tap-a-Theremin is a touch instrument, not a game: slide a finger to change the pitch. |
| Retro | Classic consoles and computers, run by libretro emulators: pick a system, then a game from your own files. **No games or BIOS images are included.** Open the pause menu with Select+Start on a pad (the twelfth function key on a keyboard): disk swap, save state, load state, quit. **Save states are experimental and do not always work:** try save and load with that emulator and that game first, and do not rely on them. Setup and per-system options: [`retro/README.md`](retro/README.md). Enterprise 128, ZX Spectrum and Commodore 64 are not in the image and are built from source: [`retro/README.md`](retro/README.md#cores-not-in-the-image). |
| Ludfin, Ludkino | A music player for your own Jellyfin server: browse albums, artists, playlists, genres and songs, search, keep a queue, save playlists. Sign in on the app's own screen (server address, user, password; the unit keeps a token, not the password). Music stops when you leave the app. NOW PLAYING shows the source format (container, codec, bit depth, sample rate, channels, bitrate); song rows carry an icon of their format (FLAC, MP3, WMA and others; a plain page for any other), and the queue marks the playing song with a green triangle. Keys: Tab or pad RB next pane, Shift+Tab or LB previous; arrows only inside a pane; Enter, Space or A activates; Esc, Backspace or B goes back; on NOW PLAYING Left and Right seek 10 s; Shift+Up and Shift+Down reorder the queue; PgUp and PgDn page lists. On the home screen B, Start and Esc leave (with an EXIT? dialog only while music plays), and inside that dialog they cancel it. A genre opens its tracks, with PLAY ALL and ADD ALL TO PLAYLIST. On search results, PLAY ALL and ADD ALL TO PLAYLIST expand album and artist hits (a search matching one artist shows its albums, which count too) to their tracks in hit order, duplicates dropped; at most LIST LENGTH tracks are queued or added (banners FIRST n QUEUED and FIRST n TRACKS ONLY). Adding tracks already in a playlist asks ADD ANYWAY, SKIP EXISTING (offered when only some are in it) or CANCEL. Media keys from a paired Bluetooth speaker (play, pause, next; an Amazon Echo sends its voice command "stop" as pause) work in the app; previous, fast-forward and rewind are [unverified] on hardware. Settings: LIST LENGTH sets the longest queue, track list, search result set and saved playlist (500, the default, 100 or 200); TAP picks what tapping a song does (REPLACE QUEUE, the default, ADD AND PLAY, or ADD ONLY); VISU FLASH (off by default) lets a detected beat brighten the visualiser and thicken its wave; FILE TAGS (off by default) reads the first 64 KB (up to 128 KB) of the playing file to show conductor, work, performers (WITH) and album artist, year and genres under the seek bar on NOW PLAYING. A server that ignores the partial request is marked SERVER REFUSED and gets no more until FILE TAGS is switched off and on; names in CJK scripts show as boxes (no glyphs in the font). The VISU button on NOW PLAYING opens a full-screen music visualiser (moving colour patterns that react to the music, scenes changing every 15 to 19 seconds); a tap moves to the next scene, Esc, Backspace or pad B returns (so does holding two fingers on the panel for one second, as its on-screen hint says), and the screen stays lit only while it is open and music plays. Credits: the visualiser pays tribute to Ryan Geiss's Geiss (https://github.com/geissomatik/geiss), and the sound enhancer to Adrian Iosif's Winamp Enhancer, which gave us the idea. VOL- and VOL+ sit at the end of the NOW PLAYING and QUEUE button rows. Ludkino is the video player for the same server: the screen stays lit while a video plays and blanks as usual when it is paused or idle, and media keys from a paired Bluetooth speaker pause and resume. |
| Terminal | A text login on the unit's screen. Root needs a password first (section 5). |
| Files | A two-pane file manager over MY FILES (your own folder), USB sticks and a mounted CD (Simple mode, always how it starts): copy, move, delete, rename, make a folder, and open a text file, .jpg or .png. Disc images (.iso, .udf, .cue) open read-only; EJECT unmounts them. To mark several files: Space or Insert, Shift+arrows for a range, Ctrl+click or Shift+click with a mouse. The EXPERT button asks for the admin password and then adds the shared folders (SHARED, GAMES, audio) and the whole system; it ends when Files closes. In Expert mode a system file you cannot write (up to 64 KB) is edited on a private copy and saved with admin rights. |
| Pictures | A picture frame: a slideshow (INTERVAL, ORDER, FILL) of pictures kept on the unit as copies sized to cover the screen (the originals are not kept). LIBRARY imports from a USB stick or from a photo album on your Jellyfin server (the saved Ludfin sign-in is used), views all pictures as a grid and deletes one or all. The screen stays lit during the slideshow only.  |
| Clock | A full-screen clock with date, a daily alarm, a timer, and night dimming; the tap menu also picks the digits (7-SEG or a plain TEXT font). Alarm and timer run only while the Clock is on screen. The screen stays lit. |
| Control Panel, VNC Client | Settings and tests for the unit itself; shows another computer's screen (both section 4). |
| ScummVM | Runs classic point-and-click adventures. **No game data is included.** |

**ScummVM games: you bring your own.** USB sticks work (the Files app lists FAT, exFAT and ext4 sticks; NTFS does not): copy a game folder
from a stick into the games folder with **Files**, then **Add Game** in ScummVM's own launcher.
[unverified: that exact route end to end on the current image; the games folder is
`/home/root/data/games`] The other route is a copy over SSH (section 5), for example
`scp -r <game-folder> root@<ip>:/home/root/data/games/<game-folder>/`; backup item **ScummVM games** copies only that folder. Copy with `scp` or an SFTP client
(`sftp://root@<ip>/...`), not a file manager's `fish://` mode: fish writes byte by byte and
the copy crawls with the CPU at 100%. Free, legal games (Beneath a Steel Sky, Flight of the
Amazon Queen and others) are listed at <https://www.scummvm.org/games/>; prefer the floppy
versions, which are a few MiB. Beneath a Steel Sky (CD 1.2) was tested on the stock image and
starts. The ScummVM in the default build has the SCUMM, HE, AGI, SCI, AGOS, Sky and Queen
engines; other engines are not in it. [unverified: that the published image was built with
the default engine set (a Sky-engine game runs on it, which answers only that engine), and
which folder Add Game on the panel can reach; a game copied to `/home/root/games` was added
and started, while the path in the ScummVM port's own README is `/home/root/data/games`]

## 4. Configure

Open **Control Panel** from the launcher. Its pages, from the source:

| Page | What it does |
|---|---|
| Audio | Sound on or off, music and effects, output device (speaker, USB audio, a paired Bluetooth headset), a test chime; KEEP BT SPEAKER AWAKE (off by default; shown only when a Bluetooth adapter is present) plays a near-inaudible one-second tone to an idle Bluetooth speaker every two minutes so that it does not switch itself off. |
| Display | Backlight, ROTATION 0/90/180/270 (applies at the next app launch; calibrate touch at 0; needs `optargs=omap2fb.vrfb=y` in p1 `uEnv.txt`, which new card images carry), which screen area is visible and which is touchable, display tests. |
| LED | The two indicator LEDs: on or off, brightness, tests. |
| USB | The devices on the USB port; RESCAN revives a port that came up dead. |
| Bluetooth | Scan, pair, connect, remove; use a headset for audio. Needs a USB Bluetooth adapter, since the unit has no radio. Tested with the TRENDnet TWB-107UB; other adapters are [unverified]. |
| Wi-Fi | Switch it on (needs a Wi-Fi adapter; shown off with NO WI-FI ADAPTER on the display unit), pick a network from the scanned list (a padlock marks a secured one) and CONNECT with its password on the masked on-screen keyboard (SHOW reveals it); DISCONNECT and FORGET. WPA2/WPA3 personal only. Off at first boot; RESET DEFAULTS keeps saved networks. |
| Apps | One row per launcher app, tap to switch SHOWN or HIDDEN; a hidden app has no tile (the launcher rescans when the Control Panel closes). RESET DEFAULTS shows every app again. |
| Update | Shows the installed version and checks for a newer release (CHECK FOR UPDATE); INSTALL UPDATE asks first, then downloads, verifies, backs up and applies it, and the unit reboots. While the download runs a dialog shows how much has arrived and offers CANCEL, which stops it and removes the partial files (the page cannot be left until then; the dialog has no CANCEL once the download is done and the update is being checked and applied). A failed run shows its message and can be retried. Shown only on a unit that has been provisioned with `arca-update`. |
| Input | Touch calibration and diagnostics; keyboard, mouse and pad testers; which pad is player 1 to 4. |
| Network | Gateway, DNS, and each interface's state, IP address and MAC. |
| SSH | Remote login: mode, root login, host name. The PASSWORD line shows root and the default user ("ROOT SET, ARCA DEFAULT"; KEY + PASSWORD waits while the user still has the image password), and the USERS button opens the Users page, where passwords are set. |
| Users | Administration: the admin password, the user's password, and whether the user is admin. Shows **Security: off** until an admin password is set. |
| Monitor | Uptime, load, temperature, memory and storage, with graphs. |
| System, Log | Date, time and time zone; the unit's logs, read-only. |
| Wine Cellar | Raspberry Pi 4 and 400 only (shown on a Pi 3 as untested; not on the RoomWizard): install, update or remove the Windows-programs add-on (below). |
| Profiles | Give each person on the unit their own favourites, saved games, pinned shortcuts, hidden tiles and looks (below). |
| Backup | Export your settings, scores, saves and keys to a USB stick (a `ludbox-backup` folder), or import them back after re-flashing a card; REBOOT NOW appears only if an imported item needs it. The export holds passwords and keys, so keep the stick private. |
| Information | Kernel, host name, boot target and other identity figures; **RESET DEFAULTS** (backs the settings file up first). |

**Profiles** (Control Panel, **Profiles**) let several people share one unit, each with their own favourites, saved games, shortcuts and looks; see [MANUAL.md](MANUAL.md#profiles-and-the-lock-screen) for the picker, PINs, restricted profiles and the lock screen. Profiles are a lock against tapping, not privacy.

**VNC Client** shows another computer's desktop, for example a Raspberry Pi running a VNC
server such as x11vnc. No server is configured out of the box, so the first launch cannot
connect: on the reconnect screen tap **SETTINGS**, enter host, port and password, then
tap the back arrow at the top left, which saves and reconnects. Inside a session, hold the top-left corner for 3 seconds to reopen
the settings. VNC passwords are cut to 8 characters, so use a throwaway LAN password.
[unverified: connecting to a server that has no password]

**Wine Cellar** (optional, Raspberry Pi 4 and 400) runs 32-bit Windows programs of the Windows 9x era, using Wine and an x86 emulator in a separate Linux system. It is not on the card image: **Control Panel, Wine Cellar, INSTALL** downloads it (about 0.45 GB; about 1.7 GB on the card; needs network access), checks its signature, installs it and prepares the Windows C: drive (about a minute). **UPDATE** appears when a newer version is released, **REMOVE** takes it off. A Pi 3 shows the page marked untested; the RoomWizard does not have it. No Windows program is included: you bring your own, and many will not run. **Install** first opens a game settings page (screen size, pad as mouse, Windows version) that applies to the whole install session; the programs the installer adds get the same choices. A **bottle** is one Windows C: drive with everything installed in it; one is active at a time. **SWITCH** makes the selected bottle active. **NEW** makes an empty one (about a minute, about 0.6 GB). **SAVE COPY** copies the selected bottle under a new name. **IMPORT** copies a bottle from a folder on a USB stick (a folder holding `prefix/drive_c`) or straight from a backup export on the stick (its `ludbox-files-*` folder), leaving the stick unchanged. **DELETE** removes the selected bottle and its programs, and **CLEAR THIS BOTTLE** empties the active one to a fresh C: drive; both ask first. **Backup** has an item **Wine Cellar bottles (large)**, off by default because bottles are big; it copies only the bottles. To restore, install Wine Cellar first, then import the backup (Backup page); the bottles come back owned by the Wine account. While a bottle or a program copy runs, starting a Windows program is refused with "A bottle or program copy is still running. Try again when it has finished.", and the Control Panel refuses a second job ("another Wine Cellar job (a bottle or a program copy) is running; wait until it ends"). [unverified: a restore onto a re-flashed card]

## 5. Reaching the unit over SSH (optional)

You need SSH only to add ScummVM games or copy files off; the screen is enough for
everything else. Apps run as an ordinary user (`arca`), not as root. The image ships with
**root locked and SSH closed to everyone**: the unit asks you once, at the first start of
the launcher (and again at every start until you choose), how it is administered:

- **Make this user admin (not secure)**: anyone at the screen may change system settings
  with no password, as on a unit without accounts. Root stays locked.
- **Set admin password**: opens the Control Panel **Users** page; the admin (root) password
  protects system changes (SSH, restoring a backup, installing Wine Cellar) and the debug
  tools. Everyday actions (Wi-Fi, Bluetooth, power, reboot, the clock, touch calibration)
  never ask. You can set the user's own password there too.

Until you choose, the unit behaves as the first option, and the Users page shows
**Security: off**. This is **[unverified]** on a unit: it has run in host tests only.

The Terminal app asks `login:`. Type `arca` and its password for the ordinary shell, or
`root` and the admin password for the root shell (no password when the user is admin).

1. Users page: set the **user's password** (typed twice on the on-screen keyboard); the
   default account is called `arca`.
2. SSH page, **MODE**: choose **KEY + PASSWORD** and confirm. (Root login over SSH stays
   **KEY ONLY** unless you tap **ROOT LOGIN**, **ALLOW**.)
3. From your PC run `ssh-copy-id arca@<ip>` (Linux, macOS, WSL) and give the password. The
   IP is on the Control Panel **Network** page, the host name on **Information**;
   `ssh arca@arca-xxxx.local` may work too.
   [unverified: that `.local` names resolve from Windows and macOS PCs, and a Windows
   command for copying the key without `ssh-copy-id`]
4. Check that `ssh arca@<ip>` logs in with the key, then on the SSH page choose
   **KEY ONLY** (refused unless an account that may log in has a key: root with root login
   allowed, or `arca`). **OFF** closes the port instead, also across reboots. With no screen (a headless Pi), put your public key on the card's boot partition (the one a PC can read) as a file named `authorized_keys`: the next boot adds it for root and renames the file `authorized_keys.imported`; then `ssh root@<ip>` works with no password.

After you flash a card again, the unit has a new host key: run `ssh-keygen -R <ip>` or SSH
refuses with a warning.

## 6. Updating

**Two ways to update in place.** On the unit: Control Panel, **Update** (section 4) checks for a newer release, then
downloads, verifies, backs up and applies it and reboots; it is shown only on a unit that has been provisioned with `arca-update`.
From a PC over SSH: `./provision.sh <ip>` backs up the unit's state, installs and reboots (developers: [DEVELOPING.md](DEVELOPING.md)).

**Or flash the new image to the card again.**
⚠️ A re-flash wipes everything on the card: **high scores, touch calibration, settings,
the SSH password and keys, and ScummVM games and saves.** Copy what you want to keep off
the unit first (over SSH, from `/home/root/data`), or use Control Panel, **Backup**, to a USB stick.

## 7. Troubleshooting

| Symptom | Try |
|---|---|
| Blank screen just after power-up | Normal for the first 8 seconds on an RW20. Its first boot on a large card takes about 3 minutes (Pi: unmeasured). If it lasts much longer, see the RW20 LED section below (an RW20 only), then re-flash the card and check the download's checksum. |
| Does not boot from the new card | Re-seat the card and re-flash it. Put the original card back to confirm the unit itself is fine. |
| Touch is off | Control Panel, **Input**, **CALIBRATE**. |
| Cannot find the unit on the network | Check the Control Panel **Network** page, or your router's device list for `arca-xxxx`. The unit needs a DHCP server. |
| Terminal says "bad salt" | Root has no password yet: section 5, step 1. |
| SSH warns the host key changed | You re-flashed: `ssh-keygen -R <ip>`. |
| VNC cannot connect | Check host, port and password in its settings; the server must be reachable from the unit's network. |
| Silent | Control Panel, **Audio**: check the output device and press TEST. |
| Go back to the original software | Power off and put the original card back. |

### RW20: the two LEDs

The LED states during boot, what a failed boot's last state means, and the red-LED warnings (over temperature, USB overload) are in
[`boards/rw20/SYSTEM.md#what-the-two-leds-mean-user-view`](boards/rw20/SYSTEM.md#what-the-two-leds-mean-user-view). A Pi has no such LEDs.

## Licence and source

The project's own code is **MIT**. The image also carries GPL, LGPL and other open-source
programs (the Linux kernel, BusyBox, ScummVM, BlueZ and more), each under its own licence.
Their licence texts are on the card in `/usr/share/doc/arca-licenses/` (`LICENSE.md`,
`manifest.csv`, `licenses/`, `SOURCE-OFFER.txt`). **The complete corresponding source of
every image is attached to the same GitHub release as a source archive with its checksum;
that is the written offer under GPL-2.0 section 3(a).** The full list is in `LICENSE.md`.
[unverified: the exact wording and asset name; take both from the release that is actually
published]

Developers: building, deploying and the repository layout are in [DEVELOPING.md](DEVELOPING.md).
