#!/bin/sh
# wine-add.sh - the Add program tile (add.app): open the Control Panel on its Add program page. A manifest
# args= key is only an argument mode, never a word list, so the page flag cannot sit in the manifest; this
# wrapper carries it. It runs as the default user; the page's one root step goes through `arca_priv wine-add`.
# setup.sh installs it as /opt/arca/wine-add.sh. CONTROL_PANEL names the binary (tests).
# Usage: wine-add.sh <framebuffer> <touch device>
exec "${CONTROL_PANEL:-/opt/games/control_panel}" "$@" --wine-add -
