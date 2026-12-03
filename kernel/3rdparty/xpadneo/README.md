# xpadneo (hid-xpadneo): Xbox pad driver over Bluetooth

Third-party kernel module source, unmodified: `src/` is `hid-xpadneo/src/` of
https://github.com/atar-axis/xpadneo at commit `75158dd141051af1fc7c74795a2f1b6dbcc07a59` (contains fix 9aa168e for the
truncated Xbox One S descriptor, issue 636). Upstream's `AGENTS.md` and `.editorconfig` files are left out; nothing else is changed.

Pin: tarball `https://github.com/atar-axis/xpadneo/archive/75158dd.tar.gz`, sha256
`f282ff89b4ac766f329667403f2a9bfaa818abd0875da3a77a0c165768e9d884` (fetched 2026-12-03).

Licence: the module is GPL-2.0-only (SPDX in every file, `MODULE_LICENSE("GPL")`); `LICENSE.md` is upstream's scope note and
`LICENSES/LICENSE.gpl-2.0.txt` the text. Upstream's udev rules and docs are GPL-3.0-or-later and are not used: our rule is `device-files/60-xpadneo.rules`.

Built by `kernel/build-xpadneo.sh` against a built kernel tree (called by `kernel/build-modules.sh` for the RW20 and
`kernel/rpi4/build-image.sh` for the Pi); installed into `/lib/modules/<release>/extra/`, found by udev through the alias in `modules.alias`.
