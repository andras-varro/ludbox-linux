#!/bin/bash
# Downloads the pinned noVNC release, verifies its sha256, makes one change to app/ui.js,
# adds one module tag to vnc.html and unpacks it to www/ next to this script, together with the
# tracked index.vnc and relative-mouse.js.
# www/.fetch-id is the sha256 of this script followed by relative-mouse.js, so a change to either
# means a stale www/.
set -eu

VERSION="1.7.0"
SHA256="b1003a11b6e6e8d8f7f5e5586daae7f8ca651d8aee0aa155ff9ac841c48f52c6"
URL="https://github.com/novnc/noVNC/archive/refs/tags/v${VERSION}.tar.gz"

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WWW="$HERE/www"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

curl -fsSL --max-time 120 -o "$WORK/novnc.tar.gz" "$URL"
GOT="$(sha256sum "$WORK/novnc.tar.gz" | cut -d' ' -f1)"
if [ "$GOT" != "$SHA256" ]; then
    echo "fetch-novnc: sha256 mismatch for noVNC $VERSION" >&2
    exit 1
fi

if tar -tzf "$WORK/novnc.tar.gz" | grep -qE '(^/|(^|/)\.\.(/|$))'; then
    echo "fetch-novnc: archive holds an absolute or parent path" >&2
    exit 1
fi

mkdir "$WORK/x"
tar -xzf "$WORK/novnc.tar.gz" -C "$WORK/x" --strip-components=1 --no-same-owner
for f in vnc.html LICENSE.txt app/ui.js core/rfb.js; do
    [ -f "$WORK/x/$f" ] || { echo "fetch-novnc: $f missing from the archive" >&2; exit 1; }
done

# noVNC reconnects with the last password (UI.reconnect) and does not stop when the server
# rejects it, so a viewer open across a password change would retry the old one forever. Forgetting
# it on a security failure makes the next attempt ask for the password.
sed -i 's/^    securityFailed(e) {$/&\n        UI.reconnectPassword = null;/' "$WORK/x/app/ui.js"
if [ "$(grep -c 'UI.reconnectPassword = null;' "$WORK/x/app/ui.js")" != 1 ]; then
    echo "fetch-novnc: app/ui.js has no securityFailed handler to change" >&2
    exit 1
fi

# relative-mouse.js wraps these noVNC names at run time; each must be defined in core/rfb.js.
for name in _sendEncodings _handleRect _handleMouse _sendMouse _convertButtonMask \
            clientEncodings pointerEvent extendedPointerEvent; do
    if ! grep -qE "^    (static )?${name}\(" "$WORK/x/core/rfb.js"; then
        echo "fetch-novnc: core/rfb.js has no $name, which relative-mouse.js wraps" >&2
        exit 1
    fi
done
for name in _extendedPointerEventSupported _rfbConnectionState _viewOnly _mouseButtonMask _FBU _canvas _sock _display; do
    if ! grep -q "this\.${name}\b" "$WORK/x/core/rfb.js"; then
        echo "fetch-novnc: core/rfb.js has no $name, which relative-mouse.js reads" >&2
        exit 1
    fi
done
if ! grep -qE '^    get scale\(\)' "$WORK/x/core/display.js"; then
    echo "fetch-novnc: core/display.js has no scale getter, which relative-mouse.js reads" >&2
    exit 1
fi
if ! grep -qE '^    showStatus\(' "$WORK/x/app/ui.js"; then
    echo "fetch-novnc: app/ui.js has no showStatus, which relative-mouse.js calls" >&2
    exit 1
fi

# One module tag loads relative-mouse.js after noVNC's own error handler.
sed -i 's|^\( *\)<script type="module" crossorigin="anonymous" src="app/error-handler.js"></script>$|&\n\1<script type="module" src="relative-mouse.js"></script>|' "$WORK/x/vnc.html"
if [ "$(grep -c 'src="relative-mouse.js"' "$WORK/x/vnc.html")" != 1 ]; then
    echo "fetch-novnc: vnc.html has no error-handler script tag to add the module after" >&2
    exit 1
fi

rm -rf "$WORK/x/tests" "$WORK/x/docs" "$WORK/x/.github" "$WORK/x/po" "$WORK/x/snap" "$WORK/x/utils"

# The app/images SVGs carry Inkscape's export-filename, a path on the noVNC author's machine.
# It does nothing in a browser, and the release leak gate refuses any /home/<user> path in a
# bundle, so it is removed, and the fetch fails if any /home/ path is left anywhere.
find "$WORK/x" -name '*.svg' -exec sed -i -E 's/[[:space:]]*inkscape:export-filename="[^"]*"//' {} +
if grep -rlaE '/home/[A-Za-z0-9._-]+' "$WORK/x" >&2; then
    echo "fetch-novnc: the files above still hold a /home/ path" >&2
    exit 1
fi
cp "$HERE/index.vnc" "$HERE/relative-mouse.js" "$WORK/x/"
rm -rf "$WWW"
cat "$HERE/fetch-novnc.sh" "$HERE/relative-mouse.js" | sha256sum | cut -d' ' -f1 > "$WORK/x/.fetch-id"
mv "$WORK/x" "$WWW"
echo "noVNC $VERSION installed in $WWW"
