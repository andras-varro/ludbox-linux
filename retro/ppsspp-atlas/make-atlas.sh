# MIT (see LICENSE.md).
# STATUS: unfinished. With these ranges the texture comes out 2048x4135, over the V3D 4096 limit; see the handover in the commit message.
# Usage: make-atlas.sh <ppsspp-tree> <output-dir> [<work-dir>]
# Builds PPSSPP's atlastool (host) and regenerates ppge_atlas.zim/.meta from free fonts.
# Needs (apt): cmake g++ libfreetype6-dev libzstd-dev zlib1g-dev fonts-noto-cjk fonts-noto-core
# Fonts used: Noto Sans CJK JP (SIL OFL 1.1), Noto Sans (SIL OFL 1.1).
set -euo pipefail
P=$(readlink -f "$1"); OUT=$(mkdir -p "$2" && readlink -f "$2"); W=${3:-$HOME/atlas-build}
HERE=$(dirname "$(readlink -f "$0")")
FONTDIR=/usr/share/fonts
for f in $FONTDIR/opentype/noto/NotoSansCJK-Regular.ttc $FONTDIR/truetype/noto/NotoSans-Regular.ttf; do
  [ -f "$f" ] || { echo "missing font $f" >&2; exit 1; }
done
rm -rf "$W"; mkdir -p "$W/build" "$W/work/source_assets/image"
mkdir -p "$W/build"
# The tools' CMakeLists is stale (AtlasGen.cpp missing, "3.16))" typo), so compile directly against system freetype/libpng/zstd.
g++ -std=c++17 -O2 -DSDL -DMAX_LOGLEVEL=-1 -Wno-multichar -fno-strict-aliasing -include cmath -Dmain=atlastool_main \
  -I"$P" -I"$P/ext" -I"$P/ext/native/tools" $(pkg-config --cflags freetype2) \
  "$P/ext/native/tools/atlastool.cpp" "$P/Common/Data/Encoding/Utf8.cpp" \
  "$P/Common/Data/Format/PNGLoad.cpp" "$P/Common/Data/Format/ZIMSave.cpp" \
  "$P/Common/Render/AtlasGen.cpp" "$P/Common/File/Path.cpp" "$P/Common/File/FileUtil.cpp" "$P/Common/StringUtils.cpp" "$P/Common/Data/Convert/ColorConv.cpp" "$P/Common/File/VFS/VFS.cpp" "$P/Common/File/AndroidContentURI.cpp" "$P/Common/Buffer.cpp" "$P/Common/File/VFS/DirectoryReader.cpp" "$P/Common/Net/URL.cpp" "$P/Common/File/DirListing.cpp" "$P/Common/SysError.cpp" "$P/Common/LogReporting.cpp" "$P/Common/File/FileDescriptor.cpp" "$P/Common/File/AndroidStorage.cpp" "$HERE/logstub.cpp" "$HERE/atlasmain.cpp" \
  -o "$W/build/atlastool" $(pkg-config --libs freetype2) -lpng16 -lzstd -lz > "$W/build/make.log" 2>&1
TOOL=$W/build/atlastool
# Button images: deleted from the tree in 73b094a72d, so take them from its parent.
for i in cross circle square triangle; do
  git -C "$P" show 73b094a72d^:source_assets/image/$i.png > "$W/work/source_assets/image/$i.png"
done
cp "$HERE/ppge_atlasscript_free.txt" "$W/work/script.txt"
( cd "$W/work" && "$TOOL" script.txt ppge > "$OUT/atlastool.log" 2>&1 )
cp "$W/work/ppge_atlas.zim.png" "$OUT/" ; cp "$W/work/ppge_atlas.zim" "$W/work/ppge_atlas.meta" "$OUT/"
python3 -I "$HERE/patchmeta.py" "$OUT/ppge_atlas.meta"
ls -l "$OUT"
