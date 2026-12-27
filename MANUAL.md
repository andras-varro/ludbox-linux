# Ludbox Linux user manual

Ludbox Linux turns a small display device into a games and apps platform: a launcher, a Control Panel, media clients, tools, games and emulators. This manual describes what is on the screen and what each control does. Flashing, first start and developer topics are in [README.md](README.md). Screenshots were taken on a RoomWizard (RW20) unless a caption says "(Raspberry Pi)".

**The first start of a newly flashed card takes several minutes.** The unit grows its storage to fill the card while the screen shows little or nothing new. Leave it switched on until the launcher appears; switching off part-way can leave a card that has to be flashed again. Later starts are fast. Details: [README.md](README.md#2-flash-insert-use), step 5.

The **Only with** column in the tables says when a control exists or which input reaches it: "touch" means only on a unit with a touchscreen, or only by touching; "keyboard, pad" means only with those devices; "backlight", "LEDs" and "updater" need that part; "RoomWizard" and "Raspberry Pi" name the only board that has it. An empty cell means it is always there and every input reaches it. A control whose capability is missing is removed, not greyed out.

## Input

Touch, USB or Bluetooth keyboards, mice and Xbox-style pads all work through one shared layer, so the same keys work everywhere.

| Device | How it is used | Only with |
|---|---|---|
| Touchscreen | Tap and drag. A menu tap acts when the finger lifts over the item it pressed (slide off to cancel). Holding two fingers for about 1 s opens the pause dialog in games. | touch |
| Keyboard | Arrows or W A S D move; Enter and Space act; Esc and Backspace go back; Tab / Shift+Tab switch panes; Page Up/Down, Home, End scroll lists. Text fields take typing directly. | keyboard |
| Mouse | Works in almost every app: moving it shows an arrow, left click is a tap. | mouse |
| Xbox-style pad | D-pad or left stick moves; A acts; B backs out; Start pauses; Select goes back; LB/RB switch panes; the right stick moves the mouse arrow and R3 clicks. Buttons can be remapped in `/etc/input_config.conf`. | pad |
| Bluetooth | Keyboards, mice and pads pair on the Control Panel Bluetooth page and then act as their USB equivalents. | |

| Action | Keyboard | Pad |
|---|---|---|
| Move / change focus | Arrows, W A S D | D-pad, left stick |
| Activate focused item | Space, Enter | A or X |
| Run / sprint (games) | Shift | B |
| Back, cancel | Backspace | Select, B |
| Pause (games); Back elsewhere | Esc | Start |
| Next / previous pane | Tab / Shift+Tab | RB / LB |
| Scroll lists by page, to the ends | Page Up/Down, Home, End | none |

The pad column uses Xbox button names. Some pads (8BitDo, for example, and other Nintendo-style layouts) have A and B, and X and Y, swapped: press the button in the Xbox position, or remap it in `/etc/input_config.conf`.

**Focus.** Menus show no focus until the first arrow or d-pad press; then a frame marks the item and arrows jump to the nearest item in that direction. Touching the screen hides the frame again. In the launcher and Control Panel the title bar is its own pane: Tab, Shift+Tab, RB, LB move between bar and body.

![Control Panel with focus frame](docs/manual/cp-home-focus.png)

**Players.** Up to four slots (P1 to P4) can be bound to a pad or keyboard on the Control Panel Input page. "2 PLAYERS" in a game is offered only while P1 and P2 both hold a device.

### On-screen keyboard

Opens full screen wherever text is needed (Wi-Fi password, names, addresses). Screenshot: the host name prompt.

![On-screen keyboard](docs/manual/osk.png)

| Control | What it does | Only with |
|---|---|---|
| Keys | Add a character. Layout depends on the field: letters, letters and digits, full (case, digits, symbols) or digits with `.` and `:` | |
| DEL / CLEAR | Delete the last character / empty the field | |
| SHIFT, #+= | Case and symbol pages (full layout only) | |
| ABC / QWE | Alphabetical or QWERTY key order (QWERTY default) | |
| SPACE | Add a space (where allowed) | |
| Eye button | Show or hide the typed text in password fields | |
| CANCEL / OK | Leave unchanged / accept | |
| Physical keyboard | Types straight into the field; Backspace deletes | keyboard |
| Arrows or d-pad | Move a frame over the keys; Space, Enter or A presses; Backspace or Select deletes; Esc, Start or B cancels; Enter with no frame shown is OK | keyboard, pad |

## Launcher

The home screen: a paged grid of app tiles sorted by name. Apps hidden on the Control Panel Apps page get no tile; apps that need touch get none on a unit without a touchscreen. The top bar shows an optional message, the product name, the clock, an optional CPU load chip (the Monitor page switch SHOW CPU MARK, off by default; green, yellow or red by the load of the last few seconds; tap it to open the Monitor page) and the power button (top right). The grid is 3 x 2 tiles in landscape, 2 x 3 in portrait, with page arrows and dots. To reorder tiles, hold one for 0.6 s (or hold Enter / pad A) and choose MOVE: with a finger or mouse, hold the tile still, then drag it to a new place (rest at the left or right edge to turn the page) and let go; or move it with the arrow keys or D-pad. Esc or B saves the order. The VIEW button on the Apps page (reached from TILES... in the tile menu) switches the grid between normal, small icons and a list. On a home shortcut (a game tile you added), RENAME asks for a new name on the on-screen keyboard (empty or cancel keeps the old one) and ICON... opens a grid of the icons on the unit to pick from (tap, Enter or A picks; Esc or B cancels); built-in tiles show neither. If a tile you added can no longer start its program (the program or the game was deleted), tapping it asks "The shortcut can't start its program. Remove the shortcut?": YES deletes the shortcut, NO keeps it (touch, keyboard and pad all work; Esc or B is NO). A built-in tile that cannot start only shows the message with OK. On that page Tab (pad RB) moves between the top bar, the list and the buttons under it, Shift+Tab (LB) back; the arrows still work.

![Launcher home](docs/manual/launcher-home.png)

| Control | What it does | Only with |
|---|---|---|
| Tile | Starts the app (acts on release over the same tile). Leaving the app returns here | |
| Page arrow bands, page dots | Previous or next page | touch |
| Arrows / d-pad | Move the selection ring (the first press only shows it); Left/Right wrap across pages | keyboard, pad |
| Enter, Space, A, X | Start the selected tile | keyboard, pad |
| LB/RB, Tab/Shift+Tab | Switch focus between grid and top bar | keyboard, pad |
| "NOT CALIBRATED" (top bar) | Shown while a touch unit has no calibration; tap it to open the Control Panel Input page | touch |
| Power button (top right) | Opens the power dialog (shut down, reboot, cancel). A folder shows a back arrow here instead | |
| Esc, Backspace, Start, Select | Open the power dialog | keyboard, pad |

![Power dialog](docs/manual/launcher-power.png)

| Control | What it does | Only with |
|---|---|---|
| SHUT DOWN | Turns the LEDs off and powers down. Unplug when the screen goes white or dark | |
| REBOOT | Restarts the unit | |
| CANCEL | Closes the dialog (preselected) | |

**Ctrl+Alt+Del.** On a unit with a keyboard, the chord opens a blue screen over whatever is running, which stops while it is open, with the unit's CPU, memory and temperature of the last two minutes. **Esc** goes back to the app exactly where it was; **Enter** closes the running app (or the Windows session) and brings back the home screen; pressing **Ctrl+Alt+Del** again restarts the unit. On a game pad, hold **Select and Start** for 2 s (the Esc and Enter of that screen are **B** and **A**; holding Select and Start for 2 s again restarts the unit). Let go of the keys after the first chord: a held chord is ignored for the first 2 s. In Retro the pause menu opens when Select+Start is pressed, and the blue screen follows if you keep holding; Esc brings the menu back. A unit on a card from before this screen existed (an RW20 that was not re-flashed) restarts at once instead.

## Profiles and the lock screen

With two or more profiles (Control Panel, Profiles) the launcher opens on a **WHO'S HERE?** picker: tap a profile, or move the ring with the arrows or D-pad and press Enter or A. A profile with a PIN then shows the PIN pad. The power menu gets **SWITCH PROFILE**, which returns to the picker. With only one profile and a PIN set, the launcher shows its name and asks for the PIN at start (tap to enter it).

**The PIN pad.** Tapping a profile with a PIN (or UNLOCK) shows the pad at once: type the PIN with the keys, the number keys or the keypad, and confirm with ENTER (the keypad Enter works too); BKSP deletes a digit and CANCEL (Esc, pad B) goes back. USE PASSWORD, in the column at the right, asks for the admin password instead; it always opens any profile. Five wrong PINs in a row lock that PIN for 60 seconds (TOO MANY TRIES - WAIT 60 SECONDS), then you get five more. ADMIN LOGIN stays available during the wait.

**What is kept per profile:** favourites and pinned tiles, hidden tiles and their order, looks and the launcher title, Ludfin and Ludkino sign-ins and settings, the VNC server list, Retro favourites, recent games, saves, save states and options, and ScummVM saved games. Shared by everyone: the ScummVM game list, high scores, ROMs, cores and BIOS files, Wine programs, the Pictures library, the Clock settings, logs and system settings.

**Restricted profiles.** A restricted profile shows only the apps ticked under ALLOWED, plus shortcuts it pinned itself. It never gets the Control Panel, Files or the Terminal, and no app that needs the admin password, however it is ticked. Leaving it (SWITCH PROFILE) needs the parent PIN, or the admin password when no parent PIN is set.

**Blanking and locking.** The screen goes dark after the Control Panel Display setting SCREEN OFF. That alone locks nothing. If it stayed dark for at least the profile's LOCK delay, the next touch or key press locks: in the launcher you land on the picker (a restricted profile gets the lock screen instead, so it cannot just pick another profile); in an app, a lock screen appears over the frozen app. The lock screen shows UNLOCK if the profile has a PIN (the PIN pad opens) or CONTINUE (tap) if not, and SWITCH PROFILE, which asks to confirm because it closes the running app. Apps that keep the screen on (Clock, the picture frame, video playback, the VNC Client with its KEEP ON setting on) and Windows programs never go dark, so they never lock. ScummVM goes dark like any app, and the input that wakes it is not passed to the game (it has no lock screen).

**Backup.** Saved games and sign-ins of every profile are in the **Profiles** backup item; it starts unticked because it holds sign-ins.

**Profiles are a lock against tapping, not privacy.** Anyone with the admin password, SSH access or the card itself can read every profile's files; so can an unrestricted profile in Files, and a backup holds them all. A restart brings up the picker, where any profile without a PIN can be chosen.

## In-game menu

Every native game (the ones under [Games](#games); not the emulated games in Retro) opens on the same arcade start menu: title, instruction lines and up to six entries in one column. Entries are plain text; the selected one is drawn as a boxed outline (some older pages say `> LABEL <`). Menu hint text varies per game and shows only the controls for the input you have.

| Control | What it does | Only with |
|---|---|---|
| START | Begins the game | |
| Choice entries (e.g. DIFFICULTY) | Tap, or Left/Right, cycles the value and wraps | |
| 1 PLAYER / 2 PLAYERS | Same cycling; 2 PLAYERS needs two devices on P1 and P2, otherwise "CONNECT A SECOND CONTROLLER (INPUT PAGE)" | |
| EXIT | Back to the launcher | |
| Up / Down | Move the selection | keyboard, pad |
| Enter, Space, A, X | Activate | keyboard, pad |
| Esc, Backspace, Start, Select | Same as EXIT | keyboard, pad |
| First key after a touch | Only brings the selection back | keyboard, pad |

**Attract mode.** After 15 s idle the menu shows the game's demo (if it has one), then the high scores, then the menu again. Any input returns to the menu and does nothing else.

**Pause and game over.** Esc, Start or the two-finger hold opens a PAUSED dialog (RESUME and the game's other options; Esc or Start again resumes). When a run ends and the score makes the top 5, the on-screen keyboard asks for a name (up to 10 characters, empty becomes `PLAYER`); the table then shows for up to 15 s. Scores are kept per game in `/home/root/data`.

## Control Panel

The settings app: a grid of page tiles under a "Control Panel" bar with a back arrow at top left. Tap a tile (or focus it and press Enter, Space or A). Back (Esc, Backspace, B do the same) closes a sub-view first (the Backup file picker, archive list and done screen, the Wine Cellar bottle picker, the Bluetooth pairing overlay), then returns to the grid; on the grid it leaves the panel. The grid is paged (side arrows; 15 tiles a page on the 800x480 view). Settings save as you change them; there is no Save button. Changes that reach into the system ask for confirmation first.

![Control Panel home](docs/manual/cp-home.png)

Raspberry Pi home (no LED tile):

![Control Panel home (Raspberry Pi)](docs/manual/pi-cp-home.png)

Tiles in grid order: Audio, Display, Customization, LED, USB, Bluetooth, Wi-Fi, Apps, Update, Wine Cellar, Input, Network, SSH, Users, Profiles, Screen Mirror, Monitor, System, Backup, Log, Information, CP Settings; a board leaves out the tiles it lacks (no LED tile on the Raspberry Pi; Wine Cellar only where it is offered). While a Wine Cellar bottle or program copy runs, starting a Windows program is refused with "A bottle or program copy is still running. Try again when it has finished.", and the Wine Cellar page refuses a second job ("another Wine Cellar job (a bottle or a program copy) is running; wait until it ends"). On the RW20 15 tiles fill page 1, ending at Screen Mirror, and Monitor onward is page 2. CP Settings, the last tile, opens the Control Panel Settings page. Hold a tile (600 ms, or hold Enter or A) for a menu: START, HIDE THIS, MOVE (arrows or tap another tile; Enter, A or tap the tile ends), TILES... (opens Control Panel Settings). Tap outside the menu to close it, or press Esc or B. A hidden applet gets no tile but stays reachable from the top-bar marks and as `control_panel <page>`; hiding is about clutter, not access. If every applet is hidden, only the CP Settings tile remains.

### Audio

![Audio page](docs/manual/cp-audio.png)

| Control | What it does | Only with |
|---|---|---|
| AUDIO ENABLED | Master switch (default on). Off: no app opens a sound device and the rest of the page greys out | |
| MUSIC / EFFECTS | Music and sound effects on or off for all apps; apply the next time an app starts | |
| OUT: ONBOARD / USB / BLUETOOTH / AUTO | Cycles the output. AUTO (default) picks Bluetooth if connected, else USB, else onboard. USB and BLUETOOTH are offered only while attached | |
| TEST | Plays a short chime on the chosen output | |
| MIX BUS TEST | Full-screen mixer test tool (leave with Esc, B, Select or Start) | |
| EQUALISER | Shared equaliser and sound enhancer; DONE saves, CANCEL restores | |
| VOL slider | System volume 0 to 14 (default 10; 0 is MUTE): touch or drag the knob, or focus it and press Left / Right (Enter does nothing) | |
| ICON | Switch (default on): shows or hides the speaker mark in the top bar. The mark is a speaker with one to three waves for the level, a red cross at volume 0, grey when the unit has no audio output, blue waves while the output is a connected Bluetooth device; tap it to open this page. Takes effect in the launcher at its next start | |

Raspberry Pi: the OUT row is the same; there is no separate HDMI entry.

![Audio page (Raspberry Pi)](docs/manual/pi-cp-audio.png)

### Display

![Display page](docs/manual/cp-display.png)

| Control | What it does | Only with |
|---|---|---|
| BACKLIGHT - bar + | Brightness in 10% steps, 20 to 100 (default 100); live | backlight |
| SCREEN OFF: NEVER / n MIN | Idle time before the screen blanks: NEVER, 1, 2, 5, 10, 30 MIN | |
| ROTATION: 0 / 90 / 180 / 270 | Applies to the next app launch; calibrate touch at 0. "(NEEDS VRFB)" is appended when the hardware cannot do the angle. Needs root | RoomWizard |
| VISIBLE, EDGES, TOUCHABLE rows | Information: screen size, pixels hidden per side by the enclosure, area touch can reach (orange if the dead band is unusually large) | touch (EDGES, TOUCHABLE) |
| BACKLIGHT RAMP | Sweeps brightness down to 20% and back; any touch stops it | backlight |
| TEST PATTERNS | Six pages: DISPLAY INFO, COLOR BARS, GRADIENT, PIXEL GRID, SAFE AREA (red visible, green touchable), ALPHA BLEND. Tap or Right/Enter next, Left back, top-right corner or Esc exit | |
| SCREEN EDGES | Runs only the edge steps of the calibration wizard | touch |

![SAFE AREA test pattern](docs/manual/cp-display-safe-area.png)

The Raspberry Pi screenshot below was taken while a test tool (`arca_tap`, Control Panel Input page, REMOTE TAP) was emulating a touchscreen, so it shows the touch rows (EDGES, TOUCHABLE) and SCREEN EDGES. A Pi 400 with no touchscreen does not show them; a Pi with a touchscreen shows them as here. EDGES are 0 because nothing hides the edges of an HDMI screen.

![Display page (Raspberry Pi)](docs/manual/pi-cp-display.png)

### LED

Front LEDs. The page is removed on a unit without LEDs.

![LED page](docs/manual/cp-led.png)

| Control | What it does | Only with |
|---|---|---|
| LEDS ENABLED / DISABLED | Off turns the LEDs off for all apps; test and brightness buttons grey out | LEDs |
| BRIGHTNESS - / + | 0 to 100 in steps of 10; previews on the LEDs | LEDs |
| RED LED, GREEN LED, BOTH LEDS, PULSE, BLINK, COLORS | Full-screen LED tests (leave with Esc, B, Select or Start) | LEDs |

### USB

Read-only list of what is plugged in.

![USB page](docs/manual/cp-usb.png)

| Control | What it does | Only with |
|---|---|---|
| DETECTED USB DEVICES | One row per device: kind badge (HUB, AUDIO, BT, STORAGE, HID, VENDOR, USB), name, vendor:product id. Updates on plug and unplug | |
| RESCAN | Re-reads the bus. On an RW20 with a dead-looking port (only hubs) it first re-probes the controller (a few seconds) | |

### Bluetooth

Needs `bluetoothctl`; otherwise the page shows BLUETOOTHCTL NOT RUNNING and RETRY.

![Bluetooth page](docs/manual/cp-bluetooth.png)

| Control | What it does | Only with |
|---|---|---|
| POWER | Radio on or off | |
| SCAN / STOP SCAN | Discover nearby devices; stops by itself after 30 s | |
| < / > | Page the lists (shown when there is more than one page) | |
| Device rows | MY DEVICES (paired, connected first), then FOUND. Each shows name, status (CONNECTED, PAIRED, NEW) and kind | |
| PAIR | For a NEW device: pairs, trusts and connects it | |
| CONNECT / DISCONNECT | For a paired device | |
| TRUST / UNTRUST | A trusted device may reconnect by itself (keyboards and pads need it) | |
| REMOVE | Forget the device after confirmation | |
| USE FOR AUDIO | For a connected audio device: sets Audio OUT to BLUETOOTH pinned to it | |
| ICON (beside POWER and SCAN, or under POWER in portrait) | Switch (default on): shows or hides the Bluetooth mark in the top bar. Takes effect in the launcher at its next start | |

Pairing: turn POWER on, SCAN, put the device in pairing mode, tap it under FOUND, tap PAIR. A device may ask for a code (full-screen prompt: type the 6-digit code on the device itself, then Enter; CANCEL aborts), show a number (YES/NO), or ask "ALLOW THIS DEVICE?" (YES/NO).

### Wi-Fi

Screenshots are from a Raspberry Pi (the RW20 has no Wi-Fi). Status lines: WI-FI IS OFF, CONNECTING..., CONNECTED with the IP, NO WI-FI ADAPTER.

![Wi-Fi page (Raspberry Pi)](docs/manual/pi-cp-wifi.png)

| Control | What it does | Only with |
|---|---|---|
| WI-FI | Switch (default off): starts or stops the Wi-Fi service and saves the choice for next boot | |
| SCAN | Scan for networks (Wi-Fi must be on) | |
| ICON | Switch (default on): shows or hides the network mark in the top bar (it shows Wi-Fi and wired state); works with Wi-Fi off. Takes effect in the launcher at its next start | |
| Network list | Found networks, lock mark for secured ones. Enter on the list = CONNECT | |
| UP / DN | Scroll the list when longer than the screen | touch |
| CONNECT | Joins the selected network. A new secured network opens the PASSWORD keyboard | |
| DISCONNECT / FORGET | Drop the connection / delete a saved network and password after confirmation | |

![Wi-Fi password keyboard (Raspberry Pi)](docs/manual/pi-cp-wifi-password.png)

The password is 8 to 63 characters (SHOW/HIDE key). A wrong password gives WRONG PASSWORD and the network is not saved. There is no country setting; the country code is derived from the time zone at boot.

### Apps

Choose which apps appear on the launcher.

![Apps page](docs/manual/cp-apps.png)

| Control | What it does | Only with |
|---|---|---|
| LAUNCHER TILES rows | SHOWN or HIDDEN; tap flips it, saved at once. A hidden app stays installed. Touch-only apps are listed only on units with a touchscreen. The Control Panel is not listed: it cannot be hidden | |
| VIEW button | Cycles the grid of the launcher home, a launcher folder or the Wine Cellar through NORMAL, SMALL (smaller icons, more tiles per page) and LIST (one row per app); saved at once beside the grid's hidden list and kept after a restart. RESET DEFAULTS returns to NORMAL. The Control Panel home has its own VIEW and tile list on the Control Panel Settings page (below) | |
| UP / DN | Scroll | |

### Control Panel Settings

Choose which Control Panel tiles appear, in what order, and how the grid looks. Open it from the CP Settings tile; the tile also stays when every applet is hidden, so the grid is never empty.

| Control | What it does | Only with |
|---|---|---|
| TILE rows | SHOWN or HIDDEN; tap flips it, saved at once. A hidden applet stays installed and still opens from its top-bar mark | |
| MOVE UP / MOVE DOWN | Change a tile's place in the grid | |
| VIEW button | Cycles the Control Panel grid through NORMAL, SMALL and LIST; RESET DEFAULTS returns tiles, order and view to the defaults | |

### Update

Software update from the network. The page exists only if the updater is installed.

![Update page](docs/manual/cp-update.png)

| Control | What it does | Only with |
|---|---|---|
| INSTALLED / STATE / UPDATE AVAILABLE | Installed version, progress state, YES / "NO, UP TO DATE" / NOT CHECKED | updater |
| CHECK FOR UPDATE | Looks for a newer version (RETRY CHECK after a failure) | updater |
| INSTALL UPDATE | Asks, then downloads, verifies, backs up, installs and restarts. Enabled only after a check found an update | updater |

### Input

Touch tools, device testers and the player slots.

![Input page](docs/manual/cp-input.png)

| Control | What it does | Only with |
|---|---|---|
| TOUCH: CALIBRATED / NOT CALIBRATED | Whether `/etc/touch_calibration.conf` exists | touch |
| CALIBRATE | Starts the calibration wizard (below) | touch |
| DIAGNOSTIC | Raw touch tool until it exits | touch |
| MULTI-TOUCH | Full-screen finger tracker (slot, raw and screen position per finger, trail). Exit: top-right tap, Esc or B | touch |
| RESET GEOMETRY | After confirmation restores the full hardware touch range and default edges (old file backed up). Needs root | touch |
| REMOTE TAP | Test-tool switch (default off): allows `arca_tap` to inject touches; off takes effect within a second | |
| KBD TEST, MOUSE TEST, PAD TEST | Full-screen testers, greyed with "NONE FOUND" when no device of that kind is present. Show held keys and event log / crosshair, buttons and wheel / sticks, d-pad, buttons and triggers. Leave by holding Esc (keyboard), Esc or left+right (mouse), Select or Start (pad), or `< BACK` | |
| P1 to P4 | One chooser per player slot: AUTO (plug order) or a specific pad or keyboard. The pin survives unplugging ("(UNPLUGGED)" in yellow). Greyed with nothing to choose between | |

**Calibration wizard** (landscape only; in portrait it says "CALIBRATE IN LANDSCAPE MODE"). Nothing is written until you accept; 60 s idle reverts.

![Calibration wizard](docs/manual/cp-calibrate.png)

| Step | What it does | Only with |
|---|---|---|
| Tap targets | Tap the centre of each of the 11 targets (the screen shows "TARGET n/11 TAP n/3"); a tap far off is not counted. STOP aborts | touch |
| CALIBRATION RESULT | CANCEL, REDO, RESET (hardware range), ACCEPT. A fit that barely overlaps the hardware range is rejected in red | touch |
| Edge sweep | Slide one finger along each edge; each ends REACHES or FALLS SHORT. NEXT (SKIP until all four are done) | touch |
| Edge margins | A [-] value [+] stepper per side sets pixels hidden by the enclosure. Pad/keys: Up/Down side, Left/Right 1 px, A next, B cancel | |
| VISIBLE VS TOUCHABLE | Touch-safe inset per side (orange when unusually large). NEXT switches to the new mapping to try it | |
| DOES THE NEW MAPPING WORK? | KEEP THESE saves (old config backed up). With no press it reverts after 20 s | |

### Network

Read-only, refreshes every 2 s. Use Wi-Fi to connect.

![Network page](docs/manual/cp-network.png)

| Control | What it does | Only with |
|---|---|---|
| ROUTING: GATEWAY, DNS | Default gateway and name servers | |
| INTERFACES | Each interface (not loopback): state (green UP, red DOWN), IP ADDR ("NO IPV4" if none), MAC | |

### SSH

![SSH page](docs/manual/cp-ssh.png)

| Control | What it does | Only with |
|---|---|---|
| SSH ACCESS: OFF | Stops the SSH server and keeps it off after reboot | |
| SSH ACCESS: KEY ONLY / KEY+PASS | Logins need a key / a key or a password. Open sessions are kept | |
| ROOT LOGIN: PASSWORD / KEY ONLY | Whether root may log in by password or only by key | |
| PASSWORD: SET / CHANGE | Types the root password twice on the on-screen keyboard (6 to 32 characters) | |
| HOST NAME: RENAME | Renames the unit (letters, digits, `-`, up to 63; lower-cased); applies at once | |
| IP | The unit's IPv4 address | |

The page refuses changes that would lock you out ("NO AUTHORIZED KEY FOR ROOT", "SET A PASSWORD FIRST" and similar); new sshd settings are tested before replacing the old ones. It does not list authorised keys.

### Users

Who administers the unit. The unit ships with root locked; the Users page sets the admin (root) password, the password of the ordinary user the apps run as, and whether that user counts as admin. It says SECURITY: OFF until an admin password is set. On a fresh unit the launcher opens this page once at start with a WELCOME choice: MAKE THIS USER ADMIN (NOT SECURE) or SET ADMIN PASSWORD. It asks again at every start until you choose.

| Control | What it does | Only with |
|---|---|---|
| SET / CHANGE ADMIN PASSWORD | Types the new password twice on the masked on-screen keyboard. Once a password exists (and admin mode is off) it first asks for the current admin password and checks it at once (a wrong one is refused before you type the new one; it counts toward the same lockout as any wrong try) | |
| SET / CHANGE (user name) PASSWORD | The same for the ordinary user's password, which the Terminal and SSH ask for. The current password may be the admin password or the user's own current one, except while the user still has the image default password (then only the admin password works). Wrong tries share the one lockout | |
| (user name) IS ADMIN: YES / NO | Admin mode: while YES, anyone at the screen may change system settings with no password. Not secure; leave it NO once an admin password is set | |
| MAKE THIS USER ADMIN (NOT SECURE) | First-start choice only: admin mode with no password asked. Its neighbour, SET ADMIN PASSWORD, is the secure choice | first start |

### Profiles

Lets several people share one unit, each with their own favourites, saved games, pinned shortcuts, hidden tiles, sign-ins and looks. How it behaves at the launcher is under Profiles and the lock screen, below. Adding and deleting a profile always ask for the admin password, so the page asks you to set one on the Users page first.

| Control | What it does | Only with |
|---|---|---|
| Profile list | One row per profile (avatar, name, NORMAL or RESTRICTED, a marker on the active one). Tap a row to select it; the buttons act on the selected profile | |
| ADD PROFILE | Asks for a name, then adds the profile (up to 12). The very first add explains that the unit's games and settings move into profile 1 and that there is no going back to no profiles | admin password |
| DELETE | Removes a profile with its games, saves and settings, after a confirmation. The active profile and the last one cannot be deleted | admin password |
| RENAME, AVATAR | Change the name, or pick one of twelve pictures. A person may change their own freely | |
| SET RESTRICTED / SET NORMAL | Switches the kind (see Restricted profiles below). Changing it needs the parent PIN, or the admin password when no parent PIN is set | |
| ALLOWED | Restricted profiles only: a checklist of apps, tap a row to tick or untick, DONE to leave | restricted profile |
| SET / CHANGE PIN, CLEAR PIN | A PIN of 4 to 8 digits for the selected profile, typed twice; CLEAR PIN removes it | |
| SET / CHANGE PARENT PIN, RESET PARENT PIN | One PIN for the whole unit that approves what a restricted profile may not do alone | |
| LOCK: (delay) | Cycles OFF, IMMEDIATELY, 5, 15, 30 MIN: how long the screen must have been dark before the next touch or key press locks (below). The default is 5 minutes | |

Notes: a warning button appears while some profiles have no PIN (tap it to set one), because anyone can pick such a profile at the picker. While admin mode is on, the page warns that profiles with full access can change system settings without a password.

### Monitor

Live and read-only, refreshed every second; it has no controls.

![Monitor page](docs/manual/cp-monitor.png)

| Shown | What it is | Only with |
|---|---|---|
| UPTIME, LOAD AVG | Time since boot, load averages | |
| SOC TEMP, RTC CELL | Chip temperature and RTC battery voltage; each row only if readable | |
| MEMORY, STORAGE | RAM and swap; used space of `/`, `/home/root/data`, `/home/root/log` | |
| History graphs | Last 2 minutes of CPU load, memory and (with a sensor) temperature | |

### System

Clock and time zone.

![System page](docs/manual/cp-system.png)

| Control | What it does | Only with |
|---|---|---|
| LOCAL, RTC | Current local time; hardware clock (green SYNCED within 2 s, yellow "OFF n S", or NOT READABLE) | |
| `<` `>`, APPLY | Step through zones (UTC, New York, Chicago, Denver, Los Angeles, London, Berlin, Budapest, Tokyo, Sydney); APPLY asks, then sets the zone (a yellow name is not yet applied) | |
| TIME FORMAT: 24 H / 12 H | Clock format for every app (default 24 H) | |
| YEAR / MON / DAY / HOUR / MIN `+` `-`, SET | Edit a date and time (2024 to 2099); SET asks, then sets the system and hardware clock. Network time at the next online boot overrides it | |

### Backup

Copy settings and data to a FAT32 USB stick (folder `ludbox-backup`) and restore them. Without the tool or a stick it says why ("NO USB STICK", "STICK NOT SUPPORTED: USE FAT32").

![Backup page](docs/manual/cp-backup.png)

| Control | What it does | Only with |
|---|---|---|
| Item list (BACK UP THIS UNIT) | Tap a row to mark it; flags SECRET, UNIT, REBOOT. Secret items start unmarked; marking one asks for the admin password (once per visit). UP / DN scroll | |
| EXPORT TO USB | Writes one backup with the marked items. Game and picture items (Retro games, ScummVM games, Pictures library) go as plain files into a `ludbox-files-<unit name>` folder beside it, so a later export copies only new or changed files; a file FAT32 cannot hold (over 4 GB, or a name with a character FAT32 forbids, such as `:` or `?`) is skipped and counted in the status line ("n FILES WERE NOT COPIED"). Import restores them from that folder | |
| IMPORT FROM USB | Lists backups on the stick; choose one, then mark what to import ("n UNKNOWN ITEMS LEFT OUT"; from another unit, unit-bound items start unmarked) | |
| SELECT ALL / NONE, IMPORT SELECTED | Mark all or none; IMPORT SELECTED asks, then replaces those items | |
| REBOOT NOW / DONE | After an import that needs a reboot | |

### Log

![Log page, ERRORS ONLY view](docs/manual/cp-log.png)

| Control | What it does | Only with |
|---|---|---|
| Title drop-down | SYSLOG, RESPAWN, KERNEL, then extra logs from `/opt/arca/logs.d` | |
| ERRORS ONLY: OFF / ON | Only lines that look like errors | |
| REFRESH | Re-read the log | |
| TOP, PGUP, UP, DOWN, PGDN, END | Scroll strip; holding repeats | |
| FOLLOW OFF / ON | Keep showing the newest lines (saved; scrolling up turns it off) | |
| Drag in the text | Scroll | touch, mouse |

Shows the last 256 KB of a source, up to 4000 lines.

### Information

![Information page](docs/manual/cp-info.png)

| Control | What it does | Only with |
|---|---|---|
| SYSTEM, KERNEL, HOSTNAME, DEFAULT APP, HARDWARE, FRAMEBUFFER, CONFIG | Read-only facts: image version, kernel, unit name, boot app, CPU, display format, settings file | |
| RESET DEFAULTS | After confirmation resets backlight, LED, audio and orientation settings and makes all apps visible; touch calibration is kept | |

## Apps

### Ludfin

A music client for a Jellyfin server: browse the library, stream, queue, visualiser. You need a reachable Jellyfin server (HTTP or HTTPS) and an account. Leaving the app stops the music. On first start (and after sign-out or an expired session) a sign-in screen asks for SERVER (host, host:port, or host with a path prefix), USER and PASSWORD on the on-screen keyboard, then SIGN IN (absent until server and user are filled) or EXIT; only a token is saved, never the password.

![Ludfin home](docs/manual/ludfin-home.png)

| Control | What it does | Only with |
|---|---|---|
| Title drop-down ("LUDFIN · ARTISTS") | Picks the category: ALBUMS, ARTISTS, PLAYLISTS, GENRES, SONGS | |
| List row | Opens a folder row; a track plays per the TAP setting | |
| SEARCH, NOW PLAYING, SETTINGS | Search keyboard; now-playing screen; settings (home only; below home the third button is PLAY ALL) | |
| + PLAYLIST | Adds the list to a playlist (picker with "+ NEW PLAYLIST", ADD, CLOSE) | |
| Mini player strip | Tap opens NOW PLAYING; PAUSE/PLAY, VOL-, VOL+ | |
| Scrolling | Drag (flick), mouse wheel, Up/Down/PgUp/PgDn/Home/End | |
| B or Esc on home | Leaves; asks "EXIT?" first only while music plays | keyboard, pad |

![Ludfin now playing](docs/manual/ludfin-nowplaying.png)

| Control | What it does | Only with |
|---|---|---|
| Progress bar | Tap or drag to seek; focus it and press Left/Right | |
| Prev, pause, stop, next | Transport | |
| QUEUE | Opens the queue | |
| MIX, I-MIX | MIX: pick options (same artist, same decade, genre), START or CANCEL. I-MIX: instant mix of the playing track, after a question | |
| EQ | Five-band equaliser plus enhancer; DONE saves | |
| VISU | Full-screen visualiser | |
| VOL-, VOL+ | System volume | |

Bluetooth speaker and keyboard media keys (play, pause, next, previous) work on every screen.

![Ludfin queue](docs/manual/ludfin-queue.png)

| Control | What it does | Only with |
|---|---|---|
| Prev, pause, stop, next | Transport | |
| SAVE | Saves the queue as a server playlist | |
| CLR / RND / REMOVE | Clear (after YES/NO) / shuffle / remove the highlighted track | |
| EQ, VOL-, VOL+ | As on now playing | |

The queue is saved and restored (paused) on the next start.

MIX on the now-playing screen opens this picker: tick what the mix should share with the playing track (same artist, same decade, genre), then START builds a new queue from the server, or CANCEL.

![Ludfin MIX picker](docs/manual/ludfin-mix.png)

The visualiser (VISU on now playing):

![Ludfin visualiser](docs/manual/ludfin-visu.png)

| Control | What it does | Only with |
|---|---|---|
| Tap | Next scene | touch |
| Enter, A, Right | Next scene | keyboard, pad |
| Hold two fingers about 1 s | Close | touch |
| Esc, Backspace, B, Start | Close | keyboard, pad |

![Ludfin settings](docs/manual/ludfin-settings.png)

| Control | What it does | Only with |
|---|---|---|
| LIBRARY | Only with two or more music libraries: choose one or ALL | |
| TAP: REPLACE QUEUE / ADD AND PLAY / ADD ONLY | What tapping a track does (default REPLACE QUEUE) | |
| LIST LENGTH: 100 / 200 / 500 | Items a list loads and the queue holds | |
| FILE TAGS: OFF / ON | Reads embedded tags for extra now-playing lines (default OFF) | |
| VISU FLASH: OFF / ON | Beat flash (default OFF) | |
| VISU DETAIL: AUTO / HIGH / MEDIUM / LOW | Visualiser resolution; AUTO lowers it if frames are slow | |
| SIGN OUT FROM `<server>` | After confirmation forgets the login, queue and cached art; returns to sign-in | |

### Ludkino

A Jellyfin video client: movies and shows streamed over the network (nothing is downloaded). Sign-in works like Ludfin's; the server must be `https://` (plain `http://` only for a private-network address). REUSE SAVED LOGIN copies Ludfin's server and user. There is no sign-out; the login is dropped only when the server rejects it. If you were interrupted while watching, the next start reopens that film's page once.

![Ludkino home](docs/manual/ludkino-home.png)

| Control | What it does | Only with |
|---|---|---|
| CONTINUE / NEXT UP | Items to resume / next episodes (tiles shown only with content) | |
| MOVIES / SHOWS | Poster grid of the library | |
| SEARCH | Keyboard, then a result list | |
| Top bar back arrow | Back one level (Esc, Backspace, B too); on the top page, leave the app | |

![Ludkino movies grid](docs/manual/ludkino-movies.png)

Posters open the item; a show opens seasons, then episodes. Banner shows "n OF total". `^` / `v` buttons scroll the grid one row (touch); with a keyboard or pad, arrows past the last visible row do the same.

![Ludkino item detail](docs/manual/ludkino-details.png)

| Control | What it does | Only with |
|---|---|---|
| AUDIO / SUBTITLES | Cycle audio or text subtitle tracks (only if there is a choice) | |
| PLAY / RESUME m:ss, FROM START | Start; continue at the saved position; start over | |
| CAST, SIMILAR | Actors and their titles; similar titles | |

![Ludkino player](docs/manual/ludkino-player.png)

Title and control bands appear on touch or key and hide after 4 s (they stay while paused).

| Control | What it does | Only with |
|---|---|---|
| `<<` / `>>` | Seek; presses in a burst grow the step: 10 s, 30 s, 1 min, 5 min | |
| PAUSE, STOP | Pause; stop and forget the film (not offered to resume) | |
| EQ, VOL-, VOL+, AUDIO, SUBS | Equaliser; volume; next audio track; next subtitle track or OFF | |
| Progress bar, tap bare picture | Seek; hide or show the bands | touch |
| Title band `<` | Leave but remember the position | |
| Left/Right, Space or A | Seek; pause | keyboard, pad |
| Up/Down, Tab, RB/LB, Enter | Show the bands and move along the buttons | keyboard, pad |
| Esc, Start, Backspace, Select | Hide the bands; when hidden, stop and forget | keyboard, pad |

Settings are a text file `/home/root/data/ludkino/settings.conf` (`key=value`): `audio_lang` (default `default`), `sub_mode` (`off`, `lang`, `forced`, `foreign`; default `foreign`), `sub_lang` (default `hun`), `sub_scale` (2 or 3), `av_offset_onboard_ms` / `av_offset_usb_ms` (-500 to 500; Bluetooth output uses the USB value), `agc` (loudness levelling, default true), `library_movies`, `library_shows`.

### Pictures

A digital picture frame: a library of screen-sized JPEG copies (originals are not kept; a notice says so before the first import) in `/home/root/data/pictures/`, shown as a slideshow.

![Pictures start menu](docs/manual/frame-menu.png)

| Control | What it does | Only with |
|---|---|---|
| START SLIDESHOW | Starts; with an empty library offers the import choices | |
| INTERVAL | 5, 10, 20, 30 or 60 SEC (default 10) | |
| ORDER | SEQUENTIAL or SHUFFLE (default SEQUENTIAL) | |
| FILL | OFF: whole picture with bars. LANDSCAPE: same-orientation pictures cropped to fill. ALL: every picture cropped | |
| LIBRARY, EXIT | Library menu; leave | |

![Library menu](docs/manual/frame-library.png)

| Control | What it does | Only with |
|---|---|---|
| VIEW ALL PICTURES | Thumbnail grid | |
| IMPORT FROM USB | Scans the stick (sub-folders to 4 levels, 5000 files) for jpg, jpeg, png; duplicates skipped | |
| FROM JELLYFIN | Lists the server's photo libraries and albums (DOWNLOAD ALL PHOTOS, OPEN, BACK); uses the sign-in saved by Ludfin | |
| DELETE ALL PICTURES | After confirmation removes every picture | |

![Picture grid](docs/manual/frame-grid.png)

| Control | What it does | Only with |
|---|---|---|
| Thumbnail | Opens the slideshow there (4 per row, 3 rows per page) | |
| `<` `>`, Page Up/Down | Previous or next page | touch / keyboard |
| SELECT (Tab, RB, Home) | Selection mode: mark pictures; DELETE (n) removes them after confirmation | |
| BACK / CANCEL | Leave selection, or return to the library menu | |

![Slideshow](docs/manual/frame-slide.png)

| Control | What it does | Only with |
|---|---|---|
| Tap left 40% / right 40% / centre 20% | Previous / next / picture menu (RESUME, DELETE THIS PICTURE, EXIT SLIDESHOW) | touch |
| Right, Down, PgDn, Enter, Space, A / Left, Up, PgUp | Next / previous | keyboard, pad |
| Tab, RB, Home | Picture menu | keyboard, pad |
| Esc, B, Start | Leave the slideshow | keyboard, pad |

### Clock

Full-screen clock with date, a daily alarm, a countdown or pomodoro timer and night dimming. **The alarm and timer run only while Clock is open.** The panel stays awake. 12/24 h follows the System page. Settings: `/home/root/data/clock.conf`.

![Clock main screen](docs/manual/clock-main.png)

Tap anywhere (or press any key) to open the menu. A green line shows an armed alarm or running timer.

![Clock menu](docs/manual/clock-menu.png)

| Control | What it does | Only with |
|---|---|---|
| ALARM `<time or OFF>`, TIMER | Open the alarm screen / timer menu | |
| DIM: OFF / ON / hh:mm-hh:mm | Night dim screen; absent without a backlight control | backlight |
| DIGITS: SEG7 / TEXT | Digit style (default SEG7); saved | |
| BACK TO CLOCK, EXIT | Close the menu (preselected); leave and restore the backlight | |

![Alarm screen](docs/manual/clock-alarm.png)

ALARM ON/OFF, HOUR and MIN with `-` / `+` (hold repeats; defaults off, 07:00), DONE. Saved at once; with a keyboard or pad, Left/Right change a focused value.

![Night dim](docs/manual/clock-dim.png)

OFF never dims; ON dims until switched off; SET TIME opens DIM TIME and activates a schedule on DONE (default 22:00 to 07:00, also across midnight). Dim level is 10% (or lower if the unit already was).

![Dim time](docs/manual/clock-dimtime.png)

![Timer menu](docs/manual/clock-timer.png)

| Control | What it does | Only with |
|---|---|---|
| 1, 5, 10, 25 MIN | Start a countdown | |
| POMODORO | 25 min work, 5 min break, every 4th break 15 min, repeating | |
| PAUSE / RESUME, CANCEL TIMER, BACK | While a timer runs; BACK closes | |

When an alarm or timer ends the screen flashes red, the red LED pulses (where present) and an 880 Hz tone beeps for up to 60 s. DISMISS stops it; SNOOZE (alarm only; Left on keyboard or pad) rings again after 9 minutes.

### Files

A two-pane file manager. Actions work on the marked rows (or the row under the cursor) of the active pane, with the other pane's folder as destination.

![Files, two panes](docs/manual/files-main.png)

Roots ("OPEN A FOLDER"): DATA (`/home/root/data`), GAMES, AUDIO, each mounted USB stick (FAT32, exFAT or ext2/3/4; others show "not supported"), and SYSTEM (`/`) in EXPERT mode only.

![Files folders](docs/manual/files-folders.png)

| Control | What it does | Only with |
|---|---|---|
| Row (tap, then tap again) | Cursor; open a folder or file | touch |
| Pane header | Active pane: folder list. Other pane: make it active | touch |
| RENAME, MKDIR, DELETE | Rename the cursor row; new folder; delete marked rows after "DELETE?" | |
| EDIT | Opens a regular file in nano | |
| UNPACK | Unpacks the cursor file (.zip, .tar, .tar.gz, .tgz, .gz, .7z, .rar, .tar.xz, .tar.bz2) into a new folder named after it, in the background; an archive that holds a symbolic link is refused | |
| COPY, MOVE | Into the other pane's folder, with progress; FILE EXISTS asks OVERWRITE, SKIP, ALL, CANCEL | |
| MARK, ALL, SORT | Mark the row; mark all; cycle NAME, SIZE, DATE | |
| EJECT, RESCAN | Safely unmount the stick in the pane; look for sticks again | |
| EXPERT / SIMPLE | Switch mode (saved). Expert adds SYSTEM and permissions; `/`, top-level folders and `/proc`, `/sys`, `/dev` are protected | |
| Back arrow (top left) | Leave Files from any folder | |
| Backspace, pad Select | Up one folder (also the `..` row); at the top level, leave | keyboard, pad |
| Esc, pad B or Start | Leave Files at once, from any folder. Inside a dialog, Esc closes only the dialog | keyboard, pad |

![Files delete dialog](docs/manual/files-delete.png)

Opening a file: pictures open in Pictures; small text files in nano (read-only unless in DATA or on a stick). Keyboard: arrows, Enter open, Backspace up, Tab or Left/Right switch pane, Shift focus the button bar, F2 RENAME, F3 SORT, F4 mode, F5 COPY, F6 MOVE, F7 MKDIR, F8 or Delete DELETE, Insert MARK, keypad + ALL, F9 RESCAN, F10 or Esc EXIT. Pad: d-pad moves and switches pane, A opens, X marks, Select up, B button bar, Start exit.

### Terminal

A text terminal running the normal login prompt (xterm-style, 256 colours). If root has no password, a hint points to Control Panel, SSH. Exiting the shell returns to the launcher.

![Terminal](docs/manual/terminal-main.png)

| Control | What it does | Only with |
|---|---|---|
| Back arrow (top left) | Close | touch, mouse |
| KBD | On-screen keyboard; text is sent as one line | touch, mouse |
| CTRL, ALT | Sticky: apply to the next key, then clear | touch, mouse |
| ESC, TAB, ENT, ^C, `<` `^` `v` `>` | Send those keys | touch, mouse |
| FONT | Small (6x9) or large (12x18) cells | touch, mouse |
| Physical keyboard | Types directly, including F1-F12 | keyboard |
| Pad | D-pad arrows, A Enter, B Esc, X Tab, Start on-screen keyboard, Select Ctrl-C (held 1 s leaves), right stick/R3 mouse | pad |

### Tap-a-Theremin

A touch instrument; needs a touchscreen and is hidden without one. Touch and slide on the coloured pad: pitch glides from 200 Hz (left) to 2000 Hz (right); vertical position changes nothing; lifting fades the tone out. "FREQ: n HZ" shows the pitch. Leave with the back arrow (top left). No keyboard or pad control.

![Theremin idle](docs/manual/theremin-idle.png)
![Theremin playing](docs/manual/theremin-play.png)

### Retro

Plays games of older consoles and computers through emulators. No games or BIOS files are included: copy your own into `/opt/arca/retro/games/<folder>/` (shared by every user) or `~/data/retro/roms/<folder>/` (yours only; Files app or a USB stick), one folder per system. The title bar drop-down picks "All games" or one system. Use a pad or keyboard in the emulator (no touch play). A sub-folder counts as one game.

| System | Folder | File types | BIOS (in `/opt/arca/retro/system`) |
|---|---|---|---|
| NES (and Famicom Disk System) | `nes` | .nes .fds .unf .zip | Only for disk games: `disksys.rom` |
| SNES | `snes` | .sfc .smc .swc .fig .bs .st .zip | None |
| Mega Drive, 32X, Master System, Game Gear | `megadrive` | .md .gen .smd .bin .32x .sms .gg .sg .zip | None |
| PlayStation | `psx` | .cue .chd .pbp .iso .mdf .exe .m3u | Built in; a real `scph*.bin` is used if present |
| Amiga | `amiga` | .adf .dms .zip .hdf .lha .uae | Built in; a Kickstart file (`kick34005.A500`, `kick40063.A600`, `kick40068.A1200`) is used if present |
| Arcade (MAME 2003-Plus romsets) | `arcade` | .zip | Inside the romset |
| Atari 5200 | `atari5200` | .a52 .bin | Built in; a real `5200.rom` is used if present |
| Game Boy Advance | `gba` | .gba .agb (not zipped) | Built in; a real `gba_bios.bin` is used if present |
| DOS | `dos` | .zip .dosz .exe .com .bat .iso .chd .cue .img .ima .vhd .m3u .conf | None |

**Multi-disk games** (PlayStation, DOS): put a plain text file ending in `.m3u` next to the disk files, with one disk file name per line (for example `Game (Disc 1).cue`, `Game (Disc 2).cue`). The list then shows the game once and hides the single disks. When the game asks for the next disk, open the pause menu and change it at `< Disk n/m >`. Amiga uses a `.uae` file instead (`floppy0=...` lines and `nr_floppies=`); it cannot swap disks while playing.

**Per-game settings.** A text file next to the game, named like the game plus `.opt` (for `roms/dos/GAME.zip` it is `roms/dos/GAME.zip.opt`), changes emulator options for that game only: one `option=value` per line, `#` starts a comment. It mostly helps a game that stutters. Useful ones:

| Option | What it does |
|---|---|
| `picodrive_renderer=fast` | Mega Drive: faster, less exact drawing (`accurate` default, `good`, `fast`) |
| `dosbox_pure_cycles=<number>` | DOS: the speed of the emulated PC. Without it the emulator guesses, and it can leave a 1990s game at the speed of a 286, which plays like a slide show: Alone in the Dark 3 drew 14 pictures a second instead of 60. Raise it for a game that is sluggish (13400 is a 486 at 33 MHz, 26800 a 486 at 66 MHz, 77000 a Pentium 100), lower it for an old game that runs too fast (315, 1320, 2750, 4720) |
| `dosbox_pure_cpu_core=dynamic` | DOS: the fast way of emulating the processor; set it together with a raised `dosbox_pure_cycles` |
| `dosbox_pure_perfstats=detailed` | DOS: shows the emulated speed on the screen, to see what the emulator chose; remove it again afterwards |
| `retro_start=GAME.EXE` | DOS: start that program directly instead of a DOS prompt; a program in a subfolder works too, as `retro_start=DIR\GAME.EXE` |
| `uae4arm_resolution=320x240` | Amiga: the cheapest picture size (already the default) |

Every option of every emulator, and a settings file for all games of one emulator: [retro/README.md](retro/README.md) (developer detail).

![Retro game list: All games, with the empty search field above the list](docs/manual/retro-list.png)

**Favourites and Recent.** The title drop-down lists Favourites, Recent and Hidden (each only once it has a game), All games, then each system. Hold a game row for about half a second (touch), or hold Enter or A (or X), to open a menu: FAVOURITE (or UNFAVOURITE), ADD TO HOME (a tile for that game on the main launcher screen; REMOVE on it takes it off again), HIDE and CANCEL, and in Recent also REMOVE and CLEAR ALL; HIDE takes the game out of every normal list and out of cycling for the current profile only, asks no password and deletes no file, and the game is then listed under Hidden, where the same menu offers UNHIDE; a message strip says what happened. A short press starts the game. The ADD button beside the search field appears in All games and the system views only; when you pick a file to add, the system list puts the X on the row under the cursor (the guessed system is only where the cursor starts), and Enter, Space, A or a tap confirms that row. In the ADD browser, Left (pad or keyboard) or the MARK button marks the row under the cursor (a check shows), so you can mark several files and folders, in several folders, up to 32; SELECT then reads "ADD n MARKED" and adds them all in one go. The system list is asked once for items that share a system guess, the password once, and each conflicting item gets its own KEEP BOTH / REPLACE OLD question; one counter ("ADDING 2 OF 5") runs across the whole batch. Adding an `.m3u` also copies every disc file it lists, keeping the relative folders so the list still works; a listed file that is missing (or points outside the folder) is skipped and the result line says how many disc files were missing. When several selected files are discs of one game (names that differ only by Disc 1, Disk 2, CD2 and the like) and the system takes `.m3u` lists, "ONE ENTRY FOR ALL DISCS?" asks: YES (the default) copies the discs and writes one `<title>.m3u` that lists them in order, so the game shows once; NO adds them as separate games. A `.opt` file beside the game (`<name>.opt` or `<name>.<ext>.opt`) is copied with it and follows the new name after KEEP BOTH. Favourites are sorted by title; Recent holds the last 20 games you started, newest first. A favourite shows a `*` in the row (`* <System>` in All games and Recent). The list reopens on the view you left. A `.zip`, `.7z` or `.rar` that the system cannot read is listed greyed, after the games, as "Please unzip: <file>"; choosing it only says the file must be unpacked first (nothing is unpacked for you). Developer detail: [retro/README.md](retro/README.md).

![Retro Favourites view with one game](docs/manual/retro-favourites.png)

**Search.** The field above the list narrows the current view to games whose title contains what you type (capitals do not matter). It stays when you change view and is cleared when the Retro list starts again. Touch: tap the field, type on the on-screen keyboard, OK; X clears it. USB keyboard: just type; Backspace deletes (on an empty search it leaves, as before), and Esc clears the search first. Typing searches, so W/A/S/D and Space do not act as pad buttons in this list: use the arrows and Enter. Pad: Up from the first row goes to the field, Up again opens the drop-down, A on the field opens the keyboard, Right then A clears. "NO MATCHES" shows when nothing fits.

**Adding games.** ADD, next to SEARCH, copies games into the shared library from a USB stick or any folder. A one-pane browser opens on the plugged-in stick (else the home folder): tap a folder to open it, tap a game to select it, or select a whole folder (a disc-style game is a folder). With a pad or keyboard, Enter opens a folder or selects a file, Right selects the highlighted item, Esc or Back leaves. You always confirm the system from a list prefilled with the best guess from the file extension (pressed from inside a system, that system is prefilled). The first time in a session the unit asks for the admin password or the `arca` user's password. An archive is copied as it is when the system lists that format, otherwise it is unpacked (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tar.xz` and `.tar.bz2` too; the `.7z`, `.rar`, `.xz` and `.bz2` kinds need the unit's image to carry `bsdtar`). A game already in the library with identical content is skipped ("ALREADY IN THE LIBRARY"); one with the same title (ignoring the extension and tags in brackets) asks KEEP BOTH (the new copy gets a number, such as "name (2)"), REPLACE OLD or CANCEL. A progress box shows the files copied and a CANCEL button, and the list refreshes when you are done. Games are shared by every profile.

![Retro search for "nov" narrowing the list](docs/manual/retro-search.png)

| Control | What it does | Only with |
|---|---|---|
| Game row | Tap (or tap the cursor row again) to start; hold for the menu (favourite, add to home); drag scrolls | |
| Title | View drop-down | |
| Search field | Tap for the keyboard; X clears | |
| Up / Down, Left/Right or PgUp/PgDn | Cursor; page | keyboard, pad |
| RB/LB, Tab/Shift+Tab | Next or previous view | keyboard, pad |
| Enter, A, X | Start the game (on release); hold to add or remove a favourite | keyboard, pad |
| Esc, Backspace, B, Start, Select | Close the drop-down, else leave | keyboard, pad |

![Retro pause menu with Game options, over the DOS prompt](docs/manual/retro-pause.png)

The pause menu (Select+Start, F12, or Esc) offers Resume, Save state, Load state (with a "< Slot n >" selector, Left/Right), a disk selector for multi-disk games, "Game options" and Quit. Save states are experimental. Esc is a game key on computer cores; use F12.

**Game options.** "Game options" appears for Dreamcast and DOS (DOSBox Pure: CPU speed, CPU type, memory, graphics chip, sound card). It opens a page of rows; Left/Right or OK cycles a value (picture below, DOS). The change is kept for the game you are playing. For Crazy Taxi and Sega Rally 2 on a Raspberry Pi 400 set "Frame skipping" to 1: the picture is drawn every other frame and the games run smoothly, with the sound no longer breaking up. Other games do not need it. Details: [retro/README.md](retro/README.md#dreamcast-flycast).

![Retro Game options page for a DOS game](docs/manual/retro-game-options.png)

**Amiga on a pad.** A is joystick fire and B the second fire button. X, Y or LT is the left mouse button and RT the right one, so a title screen that asks for a mouse click takes a face button. The right stick moves the mouse arrow; Start switches the d-pad to the arrow (B left click, A right click) and back; Select opens the Amiga on-screen keyboard.

**DOS on a pad.** Press the left stick (L3) to open the DOSBox Pure menu. It has an on-screen keyboard, for the keys a setup program asks for (a function key, Y, a number), and the controller mapper, which puts any key or mouse button on a pad button. The mapper is saved for that game only. Its presets include Mouse on Left Analog, Gravis Gamepad, Basic Joystick and Thrustmaster. A game sees a DOS joystick only after one of those presets is chosen, so pick one before a setup program looks for a joystick. A USB keyboard and mouse work without any mapping. A DOS game that starts by itself returns to the game list when you quit it: one with a `retro_start` line, one you ticked to auto start in the DOSBox Pure start menu, or one that has a single program. To get that start menu back after quitting instead, put `dosbox_pure_menu_time=99` in the game's `.opt` file. Each DOS game keeps its mapping, the program it starts and the files it wrote (its saved games too) in `saves/<game>.pure.zip`, beside the `roms` folder. Deleting that file starts the game afresh, for example after a setup choice that cannot be undone, and also deletes its saved games.

### ScummVM

Classic point-and-click adventures. It opens ScummVM's own launcher (Start, Load..., Add Game..., Game Options..., Remove Game, Global Options..., About, Quit); add a game with Add Game... from `/home/root/data/games/<game>/`. Saves go to `/home/root/data/scummvm-saves`. Runs in 16-bit colour.

In Edit Game (Game Options...), the Game tab has **Show in Ludbox Linux launcher**: tick it and the game gets its own tile on the launcher's home screen, with the game's icon where ScummVM has one. The tile belongs to the current profile only, and tapping it starts that game directly. Untick it, or remove the game in ScummVM, to take the tile away. A tile whose game was removed meanwhile (in another profile, say) asks "remove the shortcut?" when tapped.

![ScummVM launcher](docs/manual/scummvm-launcher.png)

| Control | What it does | Only with |
|---|---|---|
| Tap / long-press 0.5 s | Left click / right click | touch |
| Triple-tap bottom-right / bottom-left / top-right corner | Global Main Menu / virtual keyboard / Enter | touch |
| F5, Ctrl+F5 | Save-load dialog, Global Main Menu | keyboard |
| Mouse left / right / middle | Left click / right click / Global Main Menu | mouse |
| Pad A / B, X / Y | Left / right click; Space / Esc | pad |
| Pad Start / Select, LB / RB | Menu / save-load; skip text | pad |
| D-pad, left stick | Move the cursor | pad |

`arca_content_area` in `/opt/games/scummvm.ini` (`safe` default, or `visible`) keeps the picture inside the pressable area or uses the whole screen.

### VNC client

Shows and controls a remote desktop from a standard VNC server (16-bit colour). It speaks only the classic VNC password (at most 8 characters), so it works with open servers such as x11vnc (tested), TigerVNC or TightVNC; RealVNC Server in its default mode uses its own login and encryption and does not work. It connects at start from `/opt/vnc_client/vnc_client.conf` (or `--host`, `--port`, `--password`). No screenshots were taken (no server available).

| Control | What it does | Only with |
|---|---|---|
| Touch | Pointer clicks on the remote | touch |
| Hold top-left corner 3 s / hold Select 1.5 s / hold Esc 1.5 s | Open the settings screen | touch / pad / keyboard |
| Keyboard, mouse | Forwarded (mouse acceleration 1x/2x/4x) | keyboard, mouse |
| Left stick or d-pad, A / B, LB / RB | Pointer; left / right button; wheel | pad |

Settings screen: HOST, PORT (default 5900), PASSWORD (max 8), ENCODINGS, COMPRESS 1-9 (default 6), QUALITY 1-9 (default 5), CONTENT (SAFE fits the pressable area, FULL uses the whole screen), KEEP ON (OFF, the default, lets the screen blank and lock like any app; ON keeps it lit for the session), SAVE & RECONNECT, BACK (saves quietly and returns), LEAVE VNC (saves quietly and quits the client). A reconnect screen with a countdown offers CANCEL, SETTINGS and CONNECT NOW.

## Games

All games use the in-game menu above and one pause dialog (RESUME, EXIT to the start menu); Back (Backspace or Select) leaves a run at once. Menu hints say which controls work.

### Brick Breaker

Clear 10 levels of bricks with a paddle and ball; 5 lives.

![Brick Breaker menu](docs/manual/brickbreaker-menu.png)
![Brick Breaker playing](docs/manual/brickbreaker-play.png)

| Control | What it does | Only with |
|---|---|---|
| Drag / mouse move | Paddle follows | touch, mouse |
| Tap / left click / Space, Enter, A, X | Launch the ball | |
| Left/Right, A/D | Move the paddle | keyboard, pad |
| Left stick | Proportional movement | pad |
| DIFFICULTY: NORMAL / EASY | EASY is practice: level 1 all explosive bricks, every brick drops a power-up from level 2 | |
| Pause: RESUME, RETIRE, EXIT | RETIRE ends the run with the current score | |

Power-ups: W wider paddle, N narrower, F fireball, B normal ball, `>` faster, `<` slower, `+` extra life, `-` lose a life, M multiball. 50 points per remaining life per level.

### Frogger

Cross the road and river to the five lily pads; 3 lives, 30 s per attempt.

![Frogger menu](docs/manual/frogger-menu.png)
![Frogger playing](docs/manual/frogger-play.png)

| Control | What it does | Only with |
|---|---|---|
| Tap | Hop toward the tapped side of the frog | touch |
| Arrows, d-pad | One hop per press | keyboard, pad |
| DIFFICULTY: EASY / NORMAL / HARD | Traffic speed 0.75x / 1x / 1.25x | |

+10 per new row, +50 per pad plus 10 per second left, +500 for clearing all five.

### Office Runner

Side-scrolling platformer through three office levels; stomp enemies, collect coins, reach the flag.

![Office Runner menu](docs/manual/officerunner-menu.png)
![Office Runner playing](docs/manual/officerunner-play.png)

| Control | What it does | Only with |
|---|---|---|
| Left/Right, A/D, d-pad or stick | Walk | keyboard, pad |
| Shift / B | Hold to run | keyboard, pad |
| Space / A | Jump (hold for higher) | keyboard, pad |
| Touch | Menus and pause only (no on-screen controls) | touch |
| DIFFICULTY: NORMAL / EASY | 3 lives / 10 lives plus a free life every 50 coins | |

Without a keyboard or pad the menu shows "NO CONTROLLER DETECTED". 100 per coin, 200 per stomp, 1000 per level.

### Pong

First to 11 against the computer or a second controller. You are green.

![Pong menu](docs/manual/pong-menu.png)
![Pong playing](docs/manual/pong-play.png)

| Control | What it does | Only with |
|---|---|---|
| 1 PLAYER / 2 PLAYERS | Needs two devices for 2 PLAYERS (2-player scores are not recorded) | |
| DIFFICULTY: EASY / NORMAL / HARD | Computer paddle speed (1 player only) | |
| Drag | Paddle follows; in 2 players each half steers one paddle | touch |
| Up/Down (Left/Right in portrait), stick | Move at fixed speed; stick proportional | keyboard, pad |

### SameGame

Remove groups of same-coloured blocks.

![SameGame menu](docs/manual/samegame-menu.png)
![SameGame playing](docs/manual/samegame-play.png)

| Control | What it does | Only with |
|---|---|---|
| DIFFICULTY: EASY / NORMAL | 4 or 5 colours (default NORMAL) | |
| Tap a block with a same-coloured neighbour, tap again | Highlight the group; remove it | touch, mouse, pad |
| Right mouse button | Clear the highlight | mouse |
| Right stick, R3 | Pointer arrow and click | pad |

A group of n scores (n-1) squared; clearing the board adds 1000. The keyboard alone cannot pick a block.

### Snake

Eat to grow; avoid the wall and yourself. The menu: Up/Down select, Left/Right change difficulty.

![Snake menu](docs/manual/snake-menu.png)

| Control | What it does | Only with |
|---|---|---|
| DIFFICULTY: EASY / NORMAL / HARD | Half, three-quarter, full speed (default NORMAL) | |
| Tap | Turn toward the tapped side of the head | touch |
| Arrows, d-pad | Turn (no reversing) | keyboard, pad |

10 points per food; the snake speeds up as it grows. No in-play screenshot was taken.

### Tetris

![Tetris menu](docs/manual/tetris-menu.png)
![Tetris playing](docs/manual/tetris-play.png)

| Control | What it does | Only with |
|---|---|---|
| Tap left / right of the board, centre, bottom strip | Move; rotate clockwise; hard drop | touch |
| Left/Right (hold repeats) | Move | keyboard, pad |
| Up, A, Space / B, Shift | Rotate clockwise / counter-clockwise | keyboard, pad |
| Down (hold) | Soft drop, +1 per row | keyboard, pad |
| X, Enter | Hard drop, +2 per row | keyboard, pad |

n rows at once score n x n x 100; every 10 rows raise the level (800 ms per row at level 1, 60 ms less per level, floor 120 ms).

## Credits

Ludbox Linux itself: see [LICENSE.md](LICENSE.md). The screenshots are the project author's captures of the device's own panel. Third-party content visible in them:

| Content | Author | Licence |
|---|---|---|
| Pictures (NASA/ESA images from Wikimedia Commons): Keyhole Nebula, Tarantula Nebula, Helix Nebula (PIA09178), Crab Nebula, NGC 6302, Earthrise (Apollo 8), Earth from Apollo 17, Ring Nebula, Hubble 25th Anniversary image, Pillars of Creation 2014 | NASA, ESA, Hubble Heritage Team (STScI/AURA), JPL-Caltech and the credited astronomers; Earthrise by Bill Anders | Public domain (as stated on each Commons file page) |
| Beneath a Steel Sky (CD) | Revolution Software / Virgin Interactive | Freeware, see the game's readme |
| Flight of the Amazon Queen | Interactive Binary Illusions | Freeware, see the game's readme |
| Lure of the Temptress | Revolution Software | Freeware, free distribution (LICENSE.txt) |
| Drascula: The Vampire Strikes Back | Alcachofa Soft | Freeware, free distribution (readme) |
| Runner (NES, shown in Retro) | Zorchenhimer | MIT, copyright 2019 Zorchenhimer |

Ludfin and Ludkino screenshots were taken against the public Jellyfin demo server (`https://demo.jellyfin.org/stable`). The content below belongs to its owners; the demo server's own terms and each title's licence were not verified (a read of jellyfin.org did not state them): **licence not verified**.

| Content (public Jellyfin demo server) | Credit |
|---|---|
| Music: artists Binärpilot, Joshua Boniface, Leap Fidei; album "You Can't Stop Da Funk"; track "Bend" (2006) | as named by the server's metadata |
| Films: The Boy in the Plastic Bubble (1976), Caminandes: Gran Dillama (2013), Caminandes: Llama Drama (2013), Caminandes: Llamigos (2016), Dracula (1931), The Great St. Louis Bank Robbery (1959), The Great Train Robbery (1903), Jungle Book (1942), King Lear (1953), Night of the Living Dead (1968) | as named by the server's metadata |
