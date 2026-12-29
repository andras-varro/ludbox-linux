# A neutral build machine: Ubuntu 20.04 pinned by digest, user `arca`, HOME=/build, and every
# host package the build needs, installed by setup-build-env.sh and listed nowhere else. This
# file names only what that script needs in order to run (sudo, git, ca-certificates,
# lsb-release, locales, tzdata) plus git-lfs. It lives in build-env/ rather than at the root
# because the repo root is a build tree of its own; the build context is the root and
# .dockerignore passes in only setup-build-env.sh and build-env/entrypoint.sh.
#
# Use build-env/run.sh, which builds this image, clones a commit into a volume (never a bind
# mount of the checkout), runs with --hostname build and copies the output out. By hand:
#   docker build -f build-env/Dockerfile -t ludbox-build .
#   docker run --hostname build ludbox-build <command>     (add --privileged ONLY for
#   an image stage, i.e. rootfs/make-card-image.sh, whose loop devices and mounts need it)
# The fixed layout (/build/src, /build/out, HOME=/build, host `build`, UTC) is what makes the
# strings in an artifact the same on every host: the notes are in build-env/run.sh.
FROM ubuntu:20.04@sha256:8feb4d8ca5354def3d8fce243717141ce31e2c428701f6682bd2fafe15388214
ENV DEBIAN_FRONTEND=noninteractive TZ=UTC LANG=C.UTF-8 LC_ALL=C.UTF-8
RUN apt-get update \
 && apt-get install -y --no-install-recommends sudo git git-lfs ca-certificates lsb-release locales tzdata \
    libfreetype6-dev libpng-dev libzstd-dev zlib1g-dev \
 && rm -rf /var/lib/apt/lists/*
RUN useradd -u 1000 -d /build -M -s /bin/bash arca \
 && mkdir -p /build/src /build/out /build/br-dl /build/br-rw /build/rw-kbuild-73 /build/sv-cache /build/retro-build /build/.config/arca \
 && chown -R arca:arca /build \
 && echo 'arca ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/arca \
 && chmod 0440 /etc/sudoers.d/arca
COPY setup-build-env.sh /usr/local/src/setup-build-env.sh
# apt lists were removed above, so refresh them for the script's own apt-get, then drop them.
RUN apt-get update \
 && bash /usr/local/src/setup-build-env.sh --install-deps \
 && rm -rf /var/lib/apt/lists/*
# The update asset is signed twice and ML-DSA-65 needs OpenSSL >= 3.5, which Ubuntu 20.04 (1.1.1) lacks:
# build one from the pinned release tarball into its own prefix (release.sh's ARCA_OPENSSL_PREFIX), leaving
# the system library that apt and the cross builds use alone.
ARG OPENSSL_VER=3.5.4
ARG OPENSSL_SHA256=967311f84955316969bdb1d8d4b983718ef42338639c621ec4c34fddef355e99
RUN cd /tmp \
 && apt-get update && apt-get install -y --no-install-recommends curl && rm -rf /var/lib/apt/lists/* \
 && curl -sSfL -o openssl.tar.gz "https://github.com/openssl/openssl/releases/download/openssl-${OPENSSL_VER}/openssl-${OPENSSL_VER}.tar.gz" \
 && echo "${OPENSSL_SHA256}  openssl.tar.gz" | sha256sum -c - \
 && tar -xzf openssl.tar.gz && cd "openssl-${OPENSSL_VER}" \
 && ./Configure --prefix=/opt/openssl-3.5 --libdir=lib no-docs no-tests \
 && make -j"$(nproc)" >/dev/null && make install_sw >/dev/null \
 && cd / && rm -rf /tmp/openssl.tar.gz "/tmp/openssl-${OPENSSL_VER}"
ENV ARCA_OPENSSL_PREFIX=/opt/openssl-3.5
COPY build-env/entrypoint.sh /usr/local/bin/arca-entrypoint
RUN chmod 0755 /usr/local/bin/arca-entrypoint
ENV HOME=/build
USER arca
WORKDIR /build
ENTRYPOINT ["/usr/local/bin/arca-entrypoint"]
CMD ["bash"]
