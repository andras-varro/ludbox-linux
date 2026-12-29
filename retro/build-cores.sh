#!/bin/bash
# Reproducible build of the libretro cores we run on the Cortex-A8 device.
#
# Each core: fresh clone (or reuse of its own work-dir clone), checkout of the
# pinned commit, `git clean -fdx`, apply retro/patches/<core>.patch if present,
# cross-build with the ARM soft-float toolchain, strip into the out dir, then
# gate the result with native_apps/check-arm-safe.sh (hard zero sdiv/udiv).
#
# Runs inside WSL. Never builds in ~/retro-src (other workers' clones).
#
# Usage:
#   retro/build-cores.sh [--out DIR] [--work DIR] [--pgo-gen|--no-pgo] [core ...]
#     --out DIR   output directory for the stripped .so files (default ~/retro-build/out)
#     --work DIR  clone/build area, one subdirectory per core (default ~/retro-build)
#     core ...    any of: ep128emu-core fuse fceumm vice mame2003-plus snes9x2002 snes9x2002-noasm snes9x2005 pcsx_rearmed uae4arm dosbox-pure picodrive a5200 gpsp mupen64plus-next flycast ppsspp (default: all but the GPU cores)
#     --except ID leave this core out of the default (all) selection; repeatable
#   The GPU cores (mupen64plus-next flycast ppsspp) build only by name, against the Raspberry Pi 4 GPU stack in
#   $GPU_STAGE (default ~/rpi4-gpu/stage); rootfs/board/rpi4/build-gpu.sh builds them. flycast and ppsspp are CMake and
#   builds with the rootfs (Buildroot GCC 13) toolchain in $BR_HOST (default ~/br-rw/host), not the one above.
#     --pgo-gen   vice only: instrumented build (-fprofile-generate), used by retro/pgo-vice.sh
#     --no-pgo    vice: ignore the profile, build plain -O2
#   A vice build is profile-guided (-fprofile-use) when $RETRO_PGO_DIR (default
#   ~/retro-build/pgo/vice, written by retro/pgo-vice.sh) holds .gcda files, else plain -O2.
#
# Pins are the HEAD commits of the hand-made clones in ~/retro-src, each on
# its upstream libretro branch.

set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd -P)"

# ── Table: core key, upstream URL, pinned commit, extra make args, output .so ──
CORES=(ep128emu-core fuse fceumm vice mame2003-plus snes9x2002 snes9x2002-noasm snes9x2005 pcsx_rearmed uae4arm dosbox-pure picodrive a5200 gpsp mupen64plus-next flycast ppsspp)
GPU_CORES=(mupen64plus-next flycast ppsspp)

declare -A CORE_URL=(
    [ep128emu-core]=https://github.com/libretro/ep128emu-core
    [fuse]=https://github.com/libretro/fuse-libretro
    [fceumm]=https://github.com/libretro/libretro-fceumm
    [vice]=https://github.com/libretro/vice-libretro
    [mame2003-plus]=https://github.com/libretro/mame2003-plus-libretro
    [snes9x2002]=https://github.com/libretro/snes9x2002
    [snes9x2002-noasm]=https://github.com/libretro/snes9x2002
    [snes9x2005]=https://github.com/libretro/snes9x2005
    [pcsx_rearmed]=https://github.com/libretro/pcsx_rearmed
    [uae4arm]=https://github.com/libretro/uae4arm-libretro
    [dosbox-pure]=https://codeberg.org/schelling/dosbox-pure
    [picodrive]=https://github.com/libretro/picodrive
    [a5200]=https://github.com/libretro/a5200
    [gpsp]=https://github.com/libretro/gpsp
    [mupen64plus-next]=https://github.com/libretro/mupen64plus-libretro-nx
    [flycast]=https://github.com/flyinghead/flycast
    [ppsspp]=https://github.com/hrydgard/ppsspp
)
declare -A CORE_COMMIT=(
    [ep128emu-core]=6af5d03de220e6effcd0ffcd99e0fb8e8c77cc9e
    [fuse]=e997e2bc32c888348f862f69f2c53babfedf7791
    [fceumm]=ac0d00a7fc01166f84c7bac01d1084ebfd2b865e
    [vice]=f63b56688f3133a2bb17499db9eebb7ab81df5f5
    [mame2003-plus]=505733a2df272a0eaa46c143628bd30d6fafb232
    [snes9x2002]=6ffbf9ef4f0063e1f1b78a40d10c50fc52f2524c
    [snes9x2002-noasm]=6ffbf9ef4f0063e1f1b78a40d10c50fc52f2524c
    [snes9x2005]=a79dfe9047e7fec58808aefe48ad2bf499c7af11
    [pcsx_rearmed]=c8816799b50388e61cfe237fe2cdbb7d8175f20a
    [uae4arm]=26f444f01771f0dfa2fa652906ff8222e92e476e
    [dosbox-pure]=d9c1356a6376fc35bd9a900b46c4666b3f4500e6
    [picodrive]=1890c2932234c9d30f4cd3851d02228baae8f09e
    [a5200]=40c6f2f1ad4a3145b328d5baaf010fae6c7e752b
    [gpsp]=5819380c2ffb0900219d700a382ee68c464ebb99
    [mupen64plus-next]=8623e490a8773fcb6c10f424cebbdb0ac44e88ea
    [flycast]=3ca60892cc2d852cec41a49f9398ec0cf22ed15b
    [ppsspp]=fa50bb1976065c4f8b1b47af227d367fe9771555   # v1.20.4
)
# Extra make variables beyond platform=unix and the toolchain.
declare -A CORE_MAKE_EXTRA=(
    [ep128emu-core]=""
    [fuse]=""
    [fceumm]=""
    [vice]="EMUTYPE=x64"
    [mame2003-plus]=""
    [snes9x2002]="ARM_ASM=1 ASM_CPU=0 ASM_SPC700=0"   # ARM tile/mode7 renderers only: the CPU and SPC700 asm segfault Super Mario Kart
    [snes9x2002-noasm]="ARM_ASM=0 TARGET_NAME=snes9x2002_noasm"   # the Raspberry Pi 4's core (snes.sys core.rpi4): the ARM renderers segfault there
    [snes9x2005]=""
    [pcsx_rearmed]="-f Makefile.libretro"
    [uae4arm]="-f Makefile.libretro HAVE_NEON=1 USE_PICASSO96=1 MORE_CFLAGS=-DARMV6T2 CPU_FLAGS=-marm CAPS= EXTRA_INCLUDES=-I./deps"
    [dosbox-pure]="STRIPCMD=true"
    [picodrive]="-f Makefile.libretro platform=armv-neon-softfloat-armasm"   # ARM asm cores (Cyclone 68K, DrZ80, SVP/SH2 DRC); the platform name carries no -mcpu, so our -march=armv7-a is not contradicted
    [a5200]=""
    [gpsp]="platform=armv-softfloat"   # the Makefile's generic 32-bit ARM platform (ARM dynarec, -marm, no -mcpu); under platform=unix it picks the build host's x86 dynarec
    [mupen64plus-next]="ARCH=arm WITH_DYNAREC=arm HAVE_NEON=1 FORCE_GLES3=1 CPUFLAGS=-marm"   # GLideN64 on OpenGL ES 3, so Pi 4/400 only (n64.sys requires=gles3); the ARM dynarec runs in ARM state; its armv platforms add a -mcpu, so plain unix
    [flycast]=""   # CMake, not make: see the flycast branch of build_core
    [ppsspp]=""   # CMake, not make: see the ppsspp branch of build_core
)
declare -A CORE_SO=(
    [ep128emu-core]=ep128emu_core_libretro.so
    [fuse]=fuse_libretro.so
    [fceumm]=fceumm_libretro.so
    [vice]=vice_x64_libretro.so
    [mame2003-plus]=mame2003_plus_libretro.so
    [snes9x2002]=snes9x2002_libretro.so
    [snes9x2002-noasm]=snes9x2002_noasm_libretro.so
    [snes9x2005]=snes9x2005_libretro.so
    [pcsx_rearmed]=pcsx_rearmed_libretro.so
    [uae4arm]=uae4arm_libretro.so
    [dosbox-pure]=dosbox_pure_libretro.so
    [picodrive]=picodrive_libretro.so
    [a5200]=a5200_libretro.so
    [gpsp]=gpsp_libretro.so
    [mupen64plus-next]=mupen64plus_next_libretro.so
    [flycast]=flycast_libretro.so
    [ppsspp]=ppsspp_libretro.so
)

# ── Toolchain (same as ~/retro-src/env.sh, kept here so the script is self-contained)
TC=arm-linux-gnueabi
ARMFLAGS="-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp"
CC="$TC-gcc $ARMFLAGS"
CXX="$TC-g++ $ARMFLAGS"
AR="$TC-ar"
STRIP="$TC-strip"
GPU_STAGE="${GPU_STAGE:-$HOME/rpi4-gpu/stage}"
BR_HOST="${BR_HOST:-$HOME/br-rw/host}"   # flycast only: the rootfs toolchain (rootfs/build-rootfs.sh), GCC 13

usage() {
    sed -n "2,25p" "$0" | sed 's/^# \{0,1\}//'
}

die() {
    echo "ERROR: $*" >&2
    exit 1
}

OUT="$HOME/retro-build/out"
WORK="$HOME/retro-build"
PGO_MODE=auto   # auto: use the profile if there is one; gen: instrument; off: never
PGO_DIR="${RETRO_PGO_DIR:-$HOME/retro-build/pgo/vice}"
SEL=()
EXC=()
while [ $# -gt 0 ]; do
    case $1 in
        --out)  OUT=${2:?--out needs a directory}; shift 2 ;;
        --work) WORK=${2:?--work needs a directory}; shift 2 ;;
        --except) EXC+=("${2:?--except needs a core id}"); shift 2 ;;
        --pgo-gen) PGO_MODE=gen; shift ;;
        --no-pgo)  PGO_MODE=off; shift ;;
        -h|--help) usage; exit 0 ;;
        -*) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
        *)
            [[ -n "${CORE_URL[$1]:-}" ]] || die "unknown core '$1' (known: ${CORES[*]})"
            SEL+=("$1"); shift ;;
    esac
done
if [ ${#SEL[@]} -eq 0 ]; then
    for c in "${CORES[@]}"; do
        skip=0; for e in ${EXC[@]+"${EXC[@]}"} "${GPU_CORES[@]}"; do [ "$c" = "$e" ] && skip=1; done
        [ "$skip" -eq 1 ] || SEL+=("$c")
    done
fi

if [ "$PGO_MODE" = gen ] && { [ ${#SEL[@]} -ne 1 ] || [ "${SEL[0]}" != vice ]; }; then die "--pgo-gen needs exactly the core: vice"; fi
command -v "$TC-gcc" >/dev/null || die "$TC-gcc not found (run inside WSL with the ARM toolchain)"
command -v git >/dev/null || die "git not found"

OUT=$(realpath -m "$OUT")
WORK=$(realpath -m "$WORK")

# Guards (before anything is created): outputs never inside the repo; never build in the hand-made clones.
case "$OUT/" in "$REPO"/*) die "--out must not be inside the repo ($REPO)" ;; esac
case "$WORK/" in "$REPO"/*) die "--work must not be inside the repo ($REPO)" ;; esac
case "$WORK/" in "$HOME/retro-src"/*) die "--work must not be ~/retro-src (other workers' clones)" ;; esac

mkdir -p "$OUT" "$WORK"

JOBS=$(nproc)

# ── ppsspp dialog-text atlas fonts: free fonts (SIL OFL 1.1), pinned by commit and sha256, fetched once into $WORK.
# PPSSPP's own ppge_atlas.zim is rasterised from proprietary fonts and is never shipped or copied.
NOTO_CJK_COMMIT=f8d157532fbfaeda587e826d4cd5b21a49186f7c      # github.com/notofonts/noto-cjk
NOTO_COMMIT=e0ddd89f2ace818daaa29029b6f19374b8ce4d77          # github.com/notofonts/notofonts.github.io
NOTO_FONTS=(
    "NotoSansCJK-Regular.ttc|https://raw.githubusercontent.com/notofonts/noto-cjk/$NOTO_CJK_COMMIT/Sans/OTC/NotoSansCJK-Regular.ttc|b76b0433203017ca80401b2ee0dd69350349871c4b19d504c34dbdd80541690a"
    "NotoSans-Regular.ttf|https://raw.githubusercontent.com/notofonts/notofonts.github.io/$NOTO_COMMIT/fonts/NotoSans/hinted/ttf/NotoSans-Regular.ttf|478c558ea716033cd60c03438f628dfa75694dcf6b5f6d505a2f05fd2b4f3823"
    "NotoSansHebrew-Regular.ttf|https://raw.githubusercontent.com/notofonts/notofonts.github.io/$NOTO_COMMIT/fonts/NotoSansHebrew/hinted/ttf/NotoSansHebrew-Regular.ttf|cdefaf8efd47045f6820928eba84db5bed7557539328952b5f828315485e02ee"
    "NotoSansThai-Regular.ttf|https://raw.githubusercontent.com/notofonts/notofonts.github.io/$NOTO_COMMIT/fonts/NotoSansThai/hinted/ttf/NotoSansThai-Regular.ttf|61cf814eec46b294d6ea4401ac295d0cecd5207bd2331dcc5a15e7301d30ee44"
    "OFL-NotoSansCJK.txt|https://raw.githubusercontent.com/notofonts/noto-cjk/$NOTO_CJK_COMMIT/Sans/LICENSE|6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2"
    "OFL-NotoSans.txt|https://raw.githubusercontent.com/notofonts/notofonts.github.io/$NOTO_COMMIT/fonts/LICENSE|f2095b08bed08b23a6fe26112fcd679a2bee3f002eef077eb05d215ed1051bd8"
)

# ppsspp_assets <ppsspp-tree> <out-dir>: the data files the core reads from <system>/PPSSPP/ (libretro.cpp: compat.ini,
# flash0, ppge_atlas.zim; Config.cpp: langregion.ini; MIPSVFPUUtils.cpp: vfpu/). assets/lang is the desktop UI's and is not needed.
ppsspp_assets() {
    local src=$1 dst=$2 fd="$WORK/ppsspp-fonts" ent name url sum
    rm -rf "$dst"; mkdir -p "$dst/licenses" "$dst/flash0/font" "$fd"
    for ent in "${NOTO_FONTS[@]}"; do
        IFS='|' read -r name url sum <<<"$ent"
        [ -f "$fd/$name" ] && [ "$(sha256sum "$fd/$name" | cut -d' ' -f1)" = "$sum" ] && continue
        curl -fsSL --retry 3 -o "$fd/$name" "$url" || die "ppsspp: cannot fetch $url"
        [ "$(sha256sum "$fd/$name" | cut -d' ' -f1)" = "$sum" ] || die "ppsspp: sha256 mismatch for $name"
    done
    # make-atlas.sh reads the system font paths of the distro package; point it at the pinned files instead. The atlas tool is a HOST build: a fixed PATH keeps the Buildroot pkg-config (build-gpu.sh) from answering for freetype.
    local scr="$WORK/ppsspp-atlas-script.txt"
    sed -e "s#/usr/share/fonts/opentype/noto/#$fd/#; s#/usr/share/fonts/truetype/noto/#$fd/#" \
        "$REPO/retro/ppsspp-atlas/ppge_atlasscript.txt" >"$scr"
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin ATLAS_SCRIPT="$scr" bash "$REPO/retro/ppsspp-atlas/make-atlas.sh" "$src" "$WORK/ppsspp-atlas-out" \
        "$WORK/ppsspp-atlas-work" >"$WORK/ppsspp-atlas.log" 2>&1 || die "ppsspp: atlas build failed, see $WORK/ppsspp-atlas.log"
    local w h
    read -r w h < <(sed -n 's/.*Writing .ZIM \([0-9]*\)x\([0-9]*\).*/\1 \2/p' "$WORK/ppsspp-atlas-out/atlastool.log")
    { [ "${w:-0}" -le 2048 ] && [ "${h:-9999}" -le 2048 ]; } || die "ppsspp: atlas is ${w}x${h}, over 2048x2048"
    cp "$WORK/ppsspp-atlas-out/ppge_atlas.zim" "$WORK/ppsspp-atlas-out/ppge_atlas.meta" "$dst/"
    for ent in compat.ini compatvr.ini langregion.ini knownfuncs.ini; do cp "$src/assets/$ent" "$dst/"; done
    cp "$src"/assets/flash0/font/*.pgf "$dst/flash0/font/"
    cp -r "$src/assets/vfpu" "$dst/vfpu"
    cp "$src/LICENSE.TXT" "$dst/licenses/PPSSPP-LICENSE.TXT"
    cp /usr/share/common-licenses/GPL-2 "$dst/licenses/GPL-2"
    cp /usr/share/common-licenses/GPL-3 "$dst/licenses/GPL-3"
    cp "$fd/OFL-NotoSansCJK.txt" "$fd/OFL-NotoSans.txt" "$dst/licenses/"
    cat >"$dst/licenses/PGF-FONTS-NOTICE.txt" <<'NOTICE'
flash0/font/*.pgf are PPSSPP's replacement fonts, converted from free fonts with JPCSP's ttf2pgf (PPSSPP git history,
Core/Font and assets/flash0/font): Liberation Sans (SIL OFL 1.1), Sazanami Gothic and UnDotum (free licences),
Ume Gothic / Ume Hy Gothic / Ume P Mincho (Ume Font License, redistribution permitted) and Source Han Sans (SIL OFL 1.1).
The font names stored inside the files are labels PPSSPP chose so that games accept them; the glyphs are not Sony's.
ppge_atlas.zim is generated here from Noto Sans, Noto Sans CJK JP, Noto Sans Hebrew and Noto Sans Thai (SIL OFL 1.1);
the licence texts are OFL-NotoSans.txt and OFL-NotoSansCJK.txt.
NOTICE
    echo "ppsspp assets: $dst ($(du -sh "$dst" | cut -f1), atlas ${w}x${h})"
}

build_core() {
    local core=$1
    local url=${CORE_URL[$core]}
    local commit=${CORE_COMMIT[$core]}
    local so=${CORE_SO[$core]}
    local extra=${CORE_MAKE_EXTRA[$core]}
    local src="$WORK/$core"
    local patch="$REPO/retro/patches/$core.patch"
    local dest="$OUT/$so"
    local blog="$WORK/$core.build.log"
    local glog="$WORK/$core.armsafe.log"

    echo "== $core  $url @ $commit"

    if [ -e "$src" ]; then
        [ -d "$src/.git" ] || die "$src exists and is not a git clone; remove it or pick --work"
        [ "$(git -C "$src" remote get-url origin)" = "$url" ] || die "$src has a different origin"
        if ! git -C "$src" cat-file -e "$commit^{commit}" 2>/dev/null; then
            git -C "$src" fetch -q origin
        fi
        git -C "$src" checkout -f -q "$commit"
    else
        git clone -q "$url" "$src"
        git -C "$src" checkout -f -q "$commit"
    fi
    git -C "$src" clean -fdxq
    [ "$(git -C "$src" rev-parse HEAD)" = "$commit" ] || die "$core: HEAD is not $commit"

    # picodrive: submodules (Cyclone, libchdr, emu2413, dr_libs, libpicofe) at the pinned gitlinks, cleaned
    # (git clean -fdx above does not enter them), then the Cyclone 68K core is generated with the HOST
    # compiler. Its generator runs at build time, and the cross build would make an ARM generator the host cannot run.
    if [ "$core" = picodrive ]; then
        git -C "$src" submodule update --init --recursive -q
        git -C "$src" submodule foreach --recursive -q 'git clean -ffdxq'
        (cd "$src/cpu/cyclone" && make CONFIG_FILE=../cyclone_config.h HAVE_ARMv6= CC=gcc CXX=g++ \
            && rm -f ./*.o Disa/*.o cyclone_gen) >"$blog" 2>&1 || die "$core: host Cyclone generation failed, see $blog"
    fi

    if [ -f "$patch" ]; then
        git -C "$src" apply --ignore-whitespace "$patch"   # uae4arm sources are CRLF; the patch is LF (.gitattributes)
        echo "   applied $(basename "$patch")"
    else
        echo "   no patch (retro/patches/$core.patch absent)"
    fi

    # Profile-guided vice. The flags ride on CC/CXX (compile and link both see them; gen needs
    # -fprofile-generate at link time or dlopen fails on __gcov_indirect_call). The profile is a
    # tree of .gcda files relative to the source root; gcc finds them next to the objects, so
    # they are copied in after the clean + patch, and the tree must sit at the path the
    # instrumented build used (--work). A source that no longer matches the profile is a gcc error.
    local cc=$CC cxx=$CXX
    if [ "$core" = vice ]; then
        local have=0
        if [ -d "$PGO_DIR" ] && [ -n "$(find "$PGO_DIR" -name '*.gcda' -print -quit)" ]; then have=1; fi
        if [ "$PGO_MODE" = gen ]; then
            cc="$CC -fprofile-generate"; cxx="$CXX -fprofile-generate"
            echo "   PGO: instrumented build (-fprofile-generate)"
        elif [ "$PGO_MODE" = auto ] && [ "$have" = 1 ]; then
            cp -R "$PGO_DIR"/. "$src"/
            cc="$CC -fprofile-use -fprofile-correction -Wno-missing-profile"
            cxx="$CXX -fprofile-use -fprofile-correction -Wno-missing-profile"
            echo "   PGO: -fprofile-use, profile $PGO_DIR"
        else
            echo "   PGO: none (plain -O2)"
        fi
    fi
    # The .s/.S files of picodrive and of the mupen64plus-next dynarec carry no .note.GNU-stack, so the linked
    # .so asks for an executable stack and the unit's dlopen refuses it ("cannot enable executable stack");
    # mark every assembled object instead.
    if [ "$core" = picodrive ] || [ "$core" = mupen64plus-next ]; then cc="$CC -Wa,--noexecstack"; cxx="$CXX -Wa,--noexecstack"; fi
    local make_vars=("platform=unix" "CC=$cc" "CXX=$cxx" "AR=$AR")
    # mupen64plus-next links libEGL and libGLESv2 of the Raspberry Pi 4 GPU stack, from the stage of its build
    # (headers and link files). The libraries need the device's newer glibc; those symbols resolve at run time.
    if [ "$core" = mupen64plus-next ]; then
        if [ ! -f "$GPU_STAGE/usr/include/GLES3/gl3.h" ] || [ ! -e "$GPU_STAGE/usr/lib/libGLESv2.so" ]; then
            die "$core: no GPU stage at $GPU_STAGE (build the Pi 4 GPU stack first, or set GPU_STAGE)"
        fi
        make_vars=("platform=unix" "CC=$cc -I$GPU_STAGE/usr/include" "CXX=$cxx -I$GPU_STAGE/usr/include" "AR=$AR"
                   "GL_LIB=-L$GPU_STAGE/usr/lib -Wl,-rpath-link,$GPU_STAGE/usr/lib -Wl,--unresolved-symbols=ignore-in-shared-libs -lGLESv2")
    fi

    local built="$src/$so" strip=$STRIP
    if [ "$core" = flycast ]; then
        # CMake, and the rootfs toolchain: the Ubuntu gcc-9 libstdc++ lacks the atomic wait/notify helpers
        # Flycast uses (a hand-made futex shim hung the emulator). That GCC defaults to Thumb-2 and Flycast's
        # ARM32 recompilers (vixl aarch32) abort there, hence -marm. libstdc++ and libgcc are linked in.
        local brcc="$BR_HOST/bin/arm-buildroot-linux-gnueabi"
        [ -x "$brcc-gcc" ] || die "$core: no $brcc-gcc (build the rootfs toolchain first, or set BR_HOST)"
        if [ ! -f "$GPU_STAGE/usr/include/GLES3/gl3.h" ] || [ ! -e "$GPU_STAGE/usr/lib/libGLESv2.so" ]; then
            die "$core: no GPU stage at $GPU_STAGE (build the Pi 4 GPU stack first, or set GPU_STAGE)"
        fi
        command -v cmake >/dev/null || die "$core: cmake not found"
        # Only the submodules the libretro build compiles (the tree also names Android, Windows and Discord ones,
        # and discord-rpc fails to recurse); tinygettext needs its own tinycmmc.
        git -C "$src" submodule update --init -q -- core/deps/DreamPicoPort-API core/deps/SDL core/deps/Vulkan-Headers \
            core/deps/VulkanMemoryAllocator core/deps/asio core/deps/glslang core/deps/libchdr core/deps/libjuice \
            core/deps/luabridge core/deps/rcheevos core/deps/websocketpp core/deps/xbyak
        git -C "$src" submodule update --init --recursive -q -- core/deps/tinygettext
        sed -i 's/cmake_minimum_required(VERSION 3\.22\.1)/cmake_minimum_required(VERSION 3.16)/' "$src/CMakeLists.txt"   # the host cmake is 3.16
        local armf="-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp -marm -isystem $GPU_STAGE/usr/include"
        local tcf="$WORK/$core.toolchain.cmake"
        cat >"$tcf" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER $brcc-gcc)
set(CMAKE_CXX_COMPILER $brcc-g++)
set(CMAKE_C_FLAGS_INIT "$armf")
set(CMAKE_CXX_FLAGS_INIT "$armf")
set(CMAKE_FIND_ROOT_PATH $GPU_STAGE)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
EOF
        (cd "$src" && rm -rf build-arca && mkdir build-arca && cd build-arca \
            && cmake .. -DCMAKE_TOOLCHAIN_FILE="$tcf" -DCMAKE_BUILD_TYPE=Release -DLIBRETRO=ON -DUSE_GLES=ON \
                -DUSE_OPENGL=ON -DUSE_VULKAN=OFF -DUSE_OPENMP=OFF -DUSE_HOST_LIBZIP=OFF -DUSE_HOST_SDL=OFF \
                -DUSE_ALSA=OFF -DUSE_LIBAO=OFF -DUSE_PULSEAUDIO=OFF -DUSE_BREAKPAD=OFF -DUSE_LUA=OFF \
                -DUSE_DISCORD=OFF -DCMAKE_PREFIX_PATH="$GPU_STAGE/usr" \
                -DCMAKE_SHARED_LINKER_FLAGS="-static-libstdc++ -static-libgcc" \
            && make -j"$JOBS") >"$blog" 2>&1 || die "$core: cmake build failed, see $blog"
        built="$src/build-arca/$so"
        strip="$brcc-strip"
    elif [ "$core" = ppsspp ]; then
        # CMake with the rootfs toolchain, as flycast. FFmpeg (PSP video, ATRAC3 audio) is built here from the ppsspp-ffmpeg
        # submodule in the unit's soft-float ABI: its prebuilt armv7 libraries are hard-float and do not link. Static, and
        # libatomic static too, so the .so needs only the GPU libraries beyond libc and libm.
        local brcc="$BR_HOST/bin/arm-buildroot-linux-gnueabi"
        [ -x "$brcc-gcc" ] || die "$core: no $brcc-gcc (build the rootfs toolchain first, or set BR_HOST)"
        [ -e "$GPU_STAGE/usr/lib/libGLESv2.so" ] || die "$core: no GPU stage at $GPU_STAGE"
        git -C "$src" submodule update --init --recursive -q -- ffmpeg libretro/libretro-common ext/armips ext/glslang \
            ext/SPIRV-Cross ext/rapidjson ext/miniupnp ext/zstd ext/cpu_features ext/rcheevos ext/naett ext/libchdr \
            ext/lua ext/freetype ext/nanosvg ext/aemu_postoffice ext/OpenXR-SDK assets/debugger
        local ffo="$WORK/$core-ffmpeg" ffb="$WORK/$core-ffmpeg-build" sdir="$WORK/$core-static"
        rm -rf "$ffo" "$ffb" "$sdir"; mkdir -p "$ffo" "$ffb" "$sdir"
        (cd "$ffb" && "$src/ffmpeg/configure" --target-os=linux --prefix="$ffo" --enable-cross-compile --arch=arm \
            --cc="$brcc-gcc" --cross-prefix="$brcc-" --nm="$brcc-nm" --extra-libs=-lgcc \
            --extra-cflags="-O3 -fasm -Wno-psabi -fno-short-enums -fno-strict-aliasing -finline-limit=300 -mfloat-abi=softfp -mfpu=neon -marm -march=armv7-a -fPIC" \
            --disable-shared --enable-static --disable-zlib --disable-everything \
            --disable-avdevice --disable-filters --disable-programs --disable-network --disable-avfilter --disable-postproc \
            --disable-encoders --disable-protocols --disable-hwaccels --disable-doc \
            --enable-decoder=h264 --enable-decoder=mpeg4 --enable-decoder=mpeg2video --enable-decoder=mjpeg --enable-decoder=mjpegb \
            --enable-decoder=aac --enable-decoder=aac_latm --enable-decoder=atrac3 --enable-decoder=atrac3p --enable-decoder=mp3 \
            --enable-decoder=pcm_s16le --enable-decoder=pcm_s8 \
            --enable-demuxer=h264 --enable-demuxer=m4v --enable-demuxer=mpegvideo --enable-demuxer=mpegps --enable-demuxer=mp3 \
            --enable-demuxer=avi --enable-demuxer=aac --enable-demuxer=pmp --enable-demuxer=oma --enable-demuxer=pcm_s16le \
            --enable-demuxer=pcm_s8 --enable-demuxer=wav \
            --enable-encoder=huffyuv --enable-encoder=ffv1 --enable-encoder=mjpeg --enable-encoder=pcm_s16le --enable-muxer=avi \
            --enable-parser=h264 --enable-parser=mpeg4video --enable-parser=mpegaudio --enable-parser=mpegvideo \
            --enable-parser=aac --enable-parser=aac_latm \
            && make -j"$JOBS" && make install) >"$WORK/$core-ffmpeg.log" 2>&1 \
            || die "$core: ffmpeg build failed, see $WORK/$core-ffmpeg.log"
        cp "$BR_HOST/arm-buildroot-linux-gnueabi/lib/libatomic.a" "$sdir/"   # a directory holding only the .a, searched first
        local armf="-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp -marm -isystem $GPU_STAGE/usr/include"
        local tcf="$WORK/$core.toolchain.cmake"
        printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR arm)\nset(CMAKE_C_COMPILER %s-gcc)\nset(CMAKE_CXX_COMPILER %s-g++)\nset(CMAKE_C_FLAGS_INIT "%s")\nset(CMAKE_CXX_FLAGS_INIT "%s")\nset(CMAKE_FIND_ROOT_PATH %s)\nset(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)\nset(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)\nset(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)\n' \
            "$brcc" "$brcc" "$armf" "$armf" "$GPU_STAGE" >"$tcf"
        (cd "$src" && rm -rf build-arca && mkdir build-arca && cd build-arca \
            && cmake .. -DCMAKE_TOOLCHAIN_FILE="$tcf" -DCMAKE_BUILD_TYPE=Release -DLIBRETRO=ON -DARMV7=ON \
                -DUSING_GLES2=ON -DUSING_EGL=OFF -DUSING_X11_VULKAN=OFF -DUSE_VULKAN_DISPLAY_KHR=OFF \
                -DUSE_FFMPEG=ON -DUSE_SYSTEM_FFMPEG=OFF -DFFMPEG_DIR="$ffo" -DUSE_SYSTEM_LIBPNG=OFF \
                -DUSE_DISCORD=OFF -DUSE_MINIUPNPC=OFF -DUSE_CCACHE=OFF -DCMAKE_PREFIX_PATH="$GPU_STAGE/usr" \
                -DCMAKE_SHARED_LINKER_FLAGS="-L$sdir -static-libstdc++ -static-libgcc -L$GPU_STAGE/usr/lib -Wl,-rpath-link,$GPU_STAGE/usr/lib -Wl,--unresolved-symbols=ignore-in-shared-libs" \
            && make -j"$JOBS" ppsspp_libretro) >"$blog" 2>&1 || die "$core: cmake build failed, see $blog"
        built="$src/build-arca/lib/$so"
        strip="$brcc-strip"
    else
        # shellcheck disable=SC2086  # $extra is a space-separated list of VAR=value words
        (cd "$src" && make -j"$JOBS" "${make_vars[@]}" $extra) >"$blog" 2>&1 \
            || die "$core: make failed, see $blog"
    fi
    [ -f "$built" ] || die "$core: $so not produced, see $blog"

    # The gate reads symbols (Thumb vs ARM). Some Makefiles link with -s (ep128emu does),
    # so the gate runs on every object the build produced, not on the .so.
    local objs=()
    mapfile -d '' objs < <(find "$src" -name '*.o' -print0)
    [ ${#objs[@]} -gt 0 ] || die "$core: no object files produced"
    if ! bash "$REPO/native_apps/check-arm-safe.sh" "${objs[@]}" >"$glog" 2>&1 \
        || ! grep -q 'unverified=0 bad=0' "$glog"; then
        cat "$glog" >&2
        die "$core: ARM gate FAILED or unverified (see $glog), nothing copied to $OUT"
    fi

    rm -f "$dest"
    "$strip" --strip-unneeded -o "$dest" "$built"

    local bytes
    bytes=$(stat -c %s "$dest")
    printf 'RESULT %-16s built  arm-safe PASS  %9s bytes  %s\n' "$core" "$bytes" "$dest"

    [ "$core" != ppsspp ] || ppsspp_assets "$src" "$OUT/ppsspp-assets"

    if [ "$core" = vice ]; then
        echo "WARNING: $dest embeds Commodore ROMs. It is for on-device testing only; never ship it." >&2
    fi
}

for c in "${SEL[@]}"; do
    build_core "$c"
done

echo "done: ${#SEL[@]} core(s) in $OUT"
