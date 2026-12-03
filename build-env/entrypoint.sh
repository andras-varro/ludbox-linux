#!/bin/bash
# entrypoint.sh — the container's fixed environment, the clone, then the command.
# Runs as `arca` with HOME=/build and the host name `build` (run.sh passes --hostname). The
# build scripts say ${HOME}/..., so this layout needs no script edit.
set -euo pipefail
export HOME=/build TZ=UTC LANG=C.UTF-8 LC_ALL=C.UTF-8
umask 022
# ftpmirror.gnu.org accepts the connection and then sends nothing; a read timeout lets Buildroot
# fall through to its backup mirror instead of hanging for 15 minutes per file.
printf "read_timeout = 20
timeout = 20
tries = 2
" > "$HOME/.wgetrc"
# run.sh hands the commit in as a git bundle at /in/repo.bundle: a fresh clone replaces the
# source volume's content, so a release never builds a leftover.
if [ -f /in/repo.bundle ]; then
    find /build/src -mindepth 1 -delete
    git clone -q /in/repo.bundle /build/src
    git -C /build/src checkout -q "${ARCA_COMMIT:?}"
    # LFS-tracked files arrive as pointers in a bundle; run.sh sends the real content.
    if [ -f /in/lfs.tar ]; then
        tar -xf /in/lfs.tar -C /build/src
        # The overlaid files differ from the pointer blobs in the index, so `git describe --dirty`
        # (rootfs/board/arca/post-build.sh, VERSION_ID) and `git status` would call this clean
        # clone dirty. Tell git not to compare exactly those files; anything else still counts.
        tar -tf /in/lfs.tar | grep -v '/$' | git -C /build/src update-index --assume-unchanged --stdin
    fi
fi
# The time every embedded timestamp uses: the commit's, so two builds of one commit agree.
if [ -d /build/src/.git ]; then
    SOURCE_DATE_EPOCH="$(git -C /build/src log -1 --format=%ct)"
    export SOURCE_DATE_EPOCH
fi
cd /build/src
exec "$@"
