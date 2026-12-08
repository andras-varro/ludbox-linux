#!/bin/bash
# Downloads the pinned noVNC release, verifies its sha256, makes one change to app/ui.js
# and unpacks it to www/ next to this script, together with the tracked index.vnc.
# www/.fetch-id is this script's sha256, so a changed script means a stale www/.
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

rm -rf "$WORK/x/tests" "$WORK/x/docs" "$WORK/x/.github" "$WORK/x/po" "$WORK/x/snap" "$WORK/x/utils"
cp "$HERE/index.vnc" "$WORK/x/index.vnc"
rm -rf "$WWW"
sha256sum "$HERE/fetch-novnc.sh" | cut -d' ' -f1 > "$WORK/x/.fetch-id"
mv "$WORK/x" "$WWW"
echo "noVNC $VERSION installed in $WWW"
