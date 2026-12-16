#!/usr/bin/env bash
# GTAVSWITCH360 converter: your own Xbox 360 GTA V (Install disc, Play disc, Title Update 27) to an SD-card folder for a
# Switch with Atmosphère: the Switch program (NRO) built from your copy, its shader cache, LSFG frame generation from
# your own Lossless.dll, and a HOME menu icon made with your own console's prod.keys.
#
#   tools/converter/convert.sh --xbox <folder> --out <folder> [--lossless <Lossless.dll>] [--keys <prod.keys>]
#                              [--data <folder>] [--jobs N]
#
# --xbox      a folder with the two disc images (*Install*.iso, *Play*.iso) and Title Update 27
#             (tu00000009_00000000), anywhere below it; or a folder already laid out as docs/building-gtav.md says
#             (game/, update/, user/).
# --out       where the SD-card folder goes (an SD card's root works: everything lands under switch/ and the root).
# --lossless  Lossless Scaling's Lossless.dll (3.2.2 or later: the version with SPIR-V shaders). Without it: no frame
#             generation, the game shows its real frames.
# --keys      your console's prod.keys (Lockpick_RCM). Without it: no HOME menu icon (launch from the Homebrew Menu by
#             holding R on a game).
# --data      where the extracted game files are kept (default: out/converter/gtav-data). Reused by later runs.
# --jobs      compiler jobs (default 4; 16 GB of memory).
#
# Every step is skipped when its result is already there, so a second run (after a git pull, or for another SD card)
# redoes only what changed. Lines starting with ## are for the converter app: ##STEP n/N title, ##DONE path, ##FAIL text.
# Nothing made from the game, the DLL or the keys is written inside the repository's tracked files.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
XBOX="" OUT="" DLL="" KEYS="" DATA="" JOBS="${JOBS:-4}"
while [ $# -gt 0 ]; do
  case "$1" in
    --xbox) XBOX="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --lossless) DLL="$2"; shift 2 ;;
    --keys) KEYS="$2"; shift 2 ;;
    --data) DATA="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    -h|--help) sed -n 2,22p "$0"; exit 0 ;;
    *) echo "##FAIL unknown option $1"; exit 2 ;;
  esac
done

TOTAL=12
STEP=0
step() { STEP=$((STEP + 1)); echo; echo "##STEP $STEP/$TOTAL $*"; }
fail() { echo "##FAIL $*"; exit 1; }
LOGS="$ROOT/out/converter/logs"
mkdir -p "$LOGS"
# A step's output goes to its own log; the last lines come back on failure.
run() {
  local name="$1"; shift
  local log="$LOGS/$name.log"
  echo "   ($name: log in out/converter/logs/$name.log)"
  if ! "$@" > "$log" 2>&1; then
    tail -25 "$log"
    fail "$name failed: see out/converter/logs/$name.log"
  fi
}

[ -n "$XBOX" ] || fail "choose the folder with your Xbox 360 GTA V files (--xbox)"
[ -n "$OUT" ] || fail "choose where the SD-card folder goes (--out)"
[ -d "$XBOX" ] || fail "not a folder: $XBOX"
[ -z "$DLL" ] || [ -f "$DLL" ] || fail "no such file: $DLL"
[ -z "$KEYS" ] || [ -f "$KEYS" ] || fail "no such file: $KEYS"
DATA="${DATA:-$ROOT/out/converter/gtav-data}"
PY="$ROOT/out/venv/bin/python"

# ---------------------------------------------------------------------------------------------------------------------
step "Checking this Mac's tools"
[ "$(uname -s)" = Darwin ] && [ "$(uname -m)" = arm64 ] || fail "this converter is for a Mac with Apple silicon"
xcode-select -p > /dev/null 2>&1 || fail "install the Xcode command line tools: xcode-select --install"
missing=()
for tool in cmake ninja python3 git clang node; do
  command -v "$tool" > /dev/null || missing+=("$tool")
done
if [ ${#missing[@]} -gt 0 ]; then
  fail "missing: ${missing[*]} (Homebrew: brew install cmake ninja python git node)"
fi
command -v docker > /dev/null || fail "install OrbStack (orbstack.dev) or Docker Desktop: the Switch build runs in Docker"
docker info > /dev/null 2>&1 || fail "start OrbStack (or Docker Desktop), then try again"
free_gb=$(df -g "$ROOT" | awk 'NR==2 {print $4}')
[ "${free_gb:-0}" -ge 25 ] || fail "about 40 GB free is needed for the first build (${free_gb} GB free)"
echo "   tools found, ${free_gb} GB free, $JOBS compiler jobs"

# ---------------------------------------------------------------------------------------------------------------------
step "One-time setup (Python packages, glslang, SPIRV-Cross, uam, DXC)"
if [ ! -x "$PY" ]; then
  run venv python3 -m venv "$ROOT/out/venv"
fi
if ! "$PY" -c "import xxhash, numpy, PIL, capstone, cryptography; from compression import zstd" > /dev/null 2>&1 &&
   ! "$PY" -c "import xxhash, numpy, PIL, capstone, cryptography; from backports import zstd" > /dev/null 2>&1; then
  run pip "$PY" -m pip install xxhash numpy pillow capstone cryptography "backports.zstd; python_version < '3.14'"
fi
[ -x "$ROOT/out/glslang/StandAlone/glslangValidator" ] || run glslang bash "$ROOT/tools/mac/build_glslang.sh"
if [ ! -x "$ROOT/out/deko3d_tools/spirv-cross-build/spirv-cross" ] || [ ! -x "$ROOT/out/deko3d_tools/uam-build/uam" ]; then
  SPC="$ROOT/out/converter/SPIRV-Cross"
  if [ ! -d "$SPC/.git" ]; then
    run spirv-cross-clone git clone https://github.com/KhronosGroup/SPIRV-Cross.git "$SPC"
  fi
  run spirv-cross-checkout git -C "$SPC" checkout d72d059
  run deko3d-tools bash "$ROOT/tools/mac/deko3d_build_tools.sh" "$SPC"
fi
DXCDIR="$ROOT/app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin"
if [ ! -x "$DXCDIR/bin/arm64/dxc-macos" ] || [ ! -f "$DXCDIR/lib/arm64/libdxcompiler.dylib" ]; then
  # Our own build rather than dxc-bin/build-macos.sh: arm64 only and no tests (about half the time), it keeps the
  # source for a retry. DXC 1.8's CMake files need CMake 3 (CMake 4 removed policies they set), so a CMake 3.31 goes
  # into the project's Python environment for it alone, and newer Xcode compilers need DXC's old LLVM headers' std
  # specialisations allowed (-Wno-invalid-specialization).
  echo "   building DXC 1.8.2407 for this Mac (once; 15-40 minutes)"
  DXCSRC="$ROOT/out/converter/DirectXShaderCompiler"
  DXCBUILD="$ROOT/out/converter/dxc-build"
  if [ ! -f "$DXCSRC/.dxc-ready" ]; then
    rm -rf "$DXCSRC"
    run dxc-clone git clone -q --depth 1 -b v1.8.2407 https://github.com/microsoft/DirectXShaderCompiler.git "$DXCSRC"
    run dxc-submodules git -C "$DXCSRC" submodule update -q --init --depth 1
    touch "$DXCSRC/.dxc-ready"
  fi
  [ -x "$ROOT/out/venv/bin/cmake" ] && "$ROOT/out/venv/bin/cmake" --version | grep -q "version 3\." ||
    run cmake3 "$PY" -m pip install "cmake>=3.27,<4"
  run dxc-configure "$ROOT/out/venv/bin/cmake" -S "$DXCSRC" -B "$DXCBUILD" -G Ninja \
    -C "$DXCSRC/cmake/caches/PredefinedParams.cmake" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DSPIRV_BUILD_TESTS=OFF -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF \
    "-DCMAKE_CXX_FLAGS=-Wno-invalid-specialization -Wno-error=invalid-specialization -Wno-deprecated-declarations"
  run dxc ninja -C "$DXCBUILD" -j "$JOBS" dxc dxcompiler
  mkdir -p "$DXCDIR/bin/arm64" "$DXCDIR/lib/arm64"
  cp "$DXCBUILD/bin/dxc" "$DXCDIR/bin/arm64/dxc-macos"
  cp "$DXCBUILD/lib/libdxcompiler.dylib" "$DXCDIR/lib/arm64/libdxcompiler.dylib"
  install_name_tool -add_rpath "@executable_path/../../lib/arm64" "$DXCDIR/bin/arm64/dxc-macos" 2>/dev/null || true
  codesign --force --sign - "$DXCDIR/bin/arm64/dxc-macos" "$DXCDIR/lib/arm64/libdxcompiler.dylib" > /dev/null 2>&1 || true
  "$DXCDIR/bin/arm64/dxc-macos" --help > /dev/null 2>&1 || fail "DXC was built but does not run: see out/converter/logs/dxc.log"
fi
echo "   ready"

# ---------------------------------------------------------------------------------------------------------------------
step "Finding and extracting your game files"
if [ -f "$XBOX/game/default.xex" ] && [ -f "$XBOX/update/update.rpf" ] && [ -d "$XBOX/user" ]; then
  DATA="$XBOX"
  echo "   using the prepared folder $DATA"
else
  INSTALL_ISO=$(find "$XBOX" -iname "*.iso" -ipath "*install*" -type f | head -1)
  PLAY_ISO=$(find "$XBOX" -iname "*.iso" -ipath "*play*" -type f | head -1)
  TU=$(find "$XBOX" -iname "tu00000009_00000000" -type f | head -1)
  [ -n "$PLAY_ISO" ] || fail "no Play disc image (*Play*.iso) in $XBOX"
  [ -n "$INSTALL_ISO" ] || fail "no Install disc image (*Install*.iso) in $XBOX"
  [ -n "$TU" ] || fail "no Title Update 27 (tu00000009_00000000) in $XBOX"
  echo "   Play disc:    $(basename "$PLAY_ISO")"
  echo "   Install disc: $(basename "$INSTALL_ISO")"
  echo "   Title Update: $(basename "$TU")"
  mkdir -p "$DATA/game" "$DATA/update" "$DATA/user/0000000000000000/545408A7/00000002"
  if [ ! -f "$DATA/game/common.rpf" ]; then
    run extract-play "$PY" -I "$ROOT/tools/extract_iso.py" "$PLAY_ISO" -o "$DATA/game"
  fi
  USERDIR="$DATA/user/0000000000000000/545408A7/00000002"
  if [ ! -f "$USERDIR/545408A700000003/part3.rpf" ]; then
    run extract-install "$PY" -I "$ROOT/tools/extract_iso.py" "$INSTALL_ISO" -o "$DATA/install-disc"
    src=$(find "$DATA/install-disc" -type d -name 545408A700000000 | head -1)
    [ -n "$src" ] || fail "the Install disc has no 545408A700000000 folder: is it GTA V's Install disc?"
    for n in 0 1 2 3; do
      rm -rf "$USERDIR/545408A70000000$n"
      cp -cR "$(dirname "$src")/545408A70000000$n" "$USERDIR/" 2>/dev/null ||
        cp -R "$(dirname "$src")/545408A70000000$n" "$USERDIR/"
    done
  fi
  if [ ! -f "$DATA/update/update.rpf" ] || [ ! -f "$DATA/game/default.xexp" ]; then
    run extract-tu "$PY" -I "$ROOT/tools/stfs_extract.py" "$TU" "$DATA/tu27"
    xexp=$(find "$DATA/tu27" -name default.xexp | head -1)
    upd=$(find "$DATA/tu27" -name update.rpf | head -1)
    [ -n "$xexp" ] && [ -n "$upd" ] || fail "the title update has no default.xexp / update.rpf: is it Title Update 27?"
    cp "$xexp" "$DATA/game/default.xexp"
    cp "$upd" "$DATA/update/update.rpf"
  fi
fi
for f in game/default.xex game/default.xexp game/common.rpf game/xbox360a.rpf game/xbox360b.rpf update/update.rpf \
         user/0000000000000000/545408A7/00000002/545408A700000003/part3.rpf; do
  [ -s "$DATA/$f" ] || fail "missing $f in $DATA"
done
"$PY" -I "$ROOT/tools/extract_iso.py" --info "$DATA/game/default.xex" 2>/dev/null | grep -iE "title|version" | head -3 | sed 's/^/   /' || true
echo "   all game files found"

# ---------------------------------------------------------------------------------------------------------------------
step "Translating the game's code (once per game version)"
mkdir -p "$ROOT/app/assets"
for f in default.xex default.xexp; do
  cmp -s "$DATA/game/$f" "$ROOT/app/assets/$f" || cp "$DATA/game/$f" "$ROOT/app/assets/$f"
done
REXGLUE="$ROOT/sdk/out/mac-arm64/rexglue"
[ -x "$REXGLUE" ] || run host-tools bash "$ROOT/tools/mac/build_host.sh"
[ -x "$REXGLUE" ] || fail "the code generator was not built: see out/converter/logs/host-tools.log"
MARK="$ROOT/out/converter/codegen.done"
SIG=$(cat "$ROOT/app/assets/default.xex" "$ROOT/app/assets/default.xexp" | shasum -a 256 | cut -c1-16)  # contents only
if [ ! -f "$MARK" ] || [ "$(cat "$MARK")" != "$SIG" ] || [ ! -f "$ROOT/out/renut_image.bin" ]; then
  run codegen bash -c "cd '$ROOT/app' && REXSDK_DIR='$ROOT/sdk' REXGLUE_DUMP_IMAGE='$ROOT/out/renut_image.bin' '$REXGLUE' codegen renut_manifest.toml && cd '$ROOT' && '$PY' tools/post_codegen.py"
  # As the app build's own codegen rule does: files whose contents did not change keep their old times, so the Mac and
  # Switch builds recompile only what really changed.
  run codegen-mtimes "$PY" "$ROOT/tools/codegen_keep_mtimes.py" "$ROOT/app/generated"
  echo "$SIG" > "$MARK"
else
  echo "   already translated"
fi

# ---------------------------------------------------------------------------------------------------------------------
step "Taking the game's shaders out of its archives"
if [ ! -x "$ROOT/out/gtav_shader_dump" ]; then
  run shader-dump-tool bash -c "cd '$ROOT' &&
    clang -O2 -c sdk/thirdparty/libmspack/libmspack/mspack/lzxd.c -Isdk/thirdparty/libmspack/libmspack/mspack -o out/lzxd.o &&
    clang -O2 -c sdk/thirdparty/crypto/rijndael-alg-fst.c -Isdk/thirdparty/crypto -o out/aes.o &&
    clang++ -O2 -std=c++20 tools/gtav_shader_dump.cpp out/lzxd.o out/aes.o -Isdk/thirdparty/libmspack/libmspack/mspack \
      -Isdk/thirdparty/crypto -Isdk/thirdparty/xxHash -o out/gtav_shader_dump"
fi
if [ -z "$(ls -A "$ROOT/out/renut_shader_dump" 2>/dev/null)" ]; then
  mkdir -p "$ROOT/out/renut_shader_dump"
  run shader-dump "$ROOT/out/gtav_shader_dump" "$ROOT/out/renut_image.bin" "$ROOT/out/renut_shader_dump" \
    "$DATA/game/common.rpf" "$DATA/update/update.rpf"
fi
echo "   $(ls "$ROOT/out/renut_shader_dump" | wc -l | tr -d ' ') shaders"

# ---------------------------------------------------------------------------------------------------------------------
step "Building the Mac tools and the renderer's shaders"
run mac-build env JOBS="$JOBS" bash "$ROOT/tools/mac/build_app.sh"
echo "   built"

# ---------------------------------------------------------------------------------------------------------------------
step "Translating the shaders for the Switch"
run switch-shaders env JOBS="$JOBS" bash "$ROOT/tools/mac/switch_shaders.sh"
echo "   translated"

# ---------------------------------------------------------------------------------------------------------------------
step "Compiling the shader cache (the longest step the first time)"
CACHE="$ROOT/out/sd/switch/gtav-nx/deko3d_shaders.bin"
CMARK="$ROOT/out/converter/cache.done"
# The cache is redone only when the translated shaders changed (their contents, not their dates).
CSIG=$(cd "$ROOT/app/out/renut_switch" 2>/dev/null && find . -type f -print0 | sort -z | xargs -0 cat | shasum -a 256 | cut -c1-16)
if [ ! -s "$CACHE" ] || [ ! -f "$CMARK" ] || [ "$(cat "$CMARK")" != "$CSIG" ]; then
  run shader-cache env PYTHON="$PY" PATH="$ROOT/out/venv/bin:$PATH" bash "$ROOT/tools/gtav_shader_cache.sh"
  [ -s "$CACHE" ] || fail "the shader cache was not written: see out/converter/logs/shader-cache.log"
  echo "$CSIG" > "$CMARK"
else
  echo "   up to date"
fi

# ---------------------------------------------------------------------------------------------------------------------
step "Building the Switch program (Docker; long the first time)"
NRO="$ROOT/app/out/switch-lto/renut.nro"
run switch-build env JOBS="$JOBS" BUILD_DIR="$ROOT/app/out/switch-lto" \
  CONFIGURE_ARGS="$(cat "$ROOT/tools/mac/switch_release.args") -DBANJO_PGO=use" bash "$ROOT/tools/mac/build_switch.sh"
[ "$(head -c 20 "$NRO" | tail -c 4)" = "NRO0" ] || fail "the Switch build wrote no NRO: see out/converter/logs/switch-build.log"
echo "   $(($(stat -f %z "$NRO") / 1048576)) MB"

# ---------------------------------------------------------------------------------------------------------------------
step "Frame generation shaders from your Lossless.dll"
LSFG="$ROOT/out/converter/lsfg-cache"
if [ -n "$DLL" ]; then
  if head -c 2 "$DLL" | grep -q "MZ"; then
    rm -rf "$LSFG"
    mkdir -p "$LSFG"
    if ! node "$ROOT/tools/converter/lsfg/lsfg_prepare.mjs" "$ROOT/tools/converter/lsfg/lsfgprep-bundle.js" "$DLL" "$LSFG" \
         > "$LOGS/lsfg.log" 2>&1; then
      tail -5 "$LOGS/lsfg.log"
      if grep -q "shader_set_unknown" "$LOGS/lsfg.log"; then
        fail "this Lossless.dll has no SPIR-V shaders: use Lossless Scaling 3.2.2 or later (update it on Steam)"
      fi
      fail "LSFG preparation failed: see out/converter/logs/lsfg.log"
    fi
    sed 's/^/   /' "$LOGS/lsfg.log"
  else
    fail "$DLL is not a Windows DLL"
  fi
else
  rm -rf "$LSFG"
  echo "   no Lossless.dll chosen: the game will show its real frames only"
fi

# ---------------------------------------------------------------------------------------------------------------------
step "HOME menu icon from your prod.keys"
NSP=""
if [ -n "$KEYS" ]; then
  ICON="$ROOT/out/converter/icon256.jpg"
  if [ -f "$DATA/game/nxeart" ]; then
    rm -rf "$ROOT/out/converter/nxeart"
    "$PY" -I "$ROOT/tools/stfs_extract.py" "$DATA/game/nxeart" "$ROOT/out/converter/nxeart" > /dev/null 2>&1 || true
    "$PY" -I "$ROOT/tools/converter/make_icon.py" "$ROOT/out/converter/nxeart/nxeslot.jpg" "$ICON" > /dev/null 2>&1 ||
      rm -f "$ICON"
  fi
  icon_args=()
  [ -f "$ICON" ] && icon_args=(--icon "$ICON")
  run forwarder env PYTHON="$PY" bash "$ROOT/tools/mac/build_forwarder.sh" --keys "$KEYS" --nro "$NRO" \
    --name "Grand Theft Auto V" --publisher "Rockstar Games" --display-version "TU27" ${icon_args[@]+"${icon_args[@]}"}
  NSP="$ROOT/out/nsp/gtav-nx.nsp"
  [ -s "$NSP" ] || fail "the icon was not built: see out/converter/logs/forwarder.log"
  echo "   gtav-nx.nsp ready"
else
  echo "   no prod.keys chosen: launch the game from the Homebrew Menu (hold R while starting any game)"
fi

# ---------------------------------------------------------------------------------------------------------------------
step "Writing the SD-card folder"
DEST="$OUT/switch/gtav-nx"
mkdir -p "$DEST/data"
copy() {  # a clone on the same APFS disk (no extra space), a copy elsewhere (an SD card); later runs copy what changed
  local src="$1" dst="$2"
  if [ -d "$src" ]; then
    if [ ! -e "$dst" ]; then
      cp -cR "$src" "$dst" 2>/dev/null || { rm -rf "$dst"; cp -R "$src" "$dst"; }
      rm -rf "$dst/\$SystemUpdate"
    else
      rsync -a --delete --exclude '._*' --exclude '.DS_Store' --exclude '$SystemUpdate' "$src/" "$dst/"
    fi
  else
    cp -c "$src" "$dst" 2>/dev/null || cp "$src" "$dst"
  fi
}
cp -c "$NRO" "$DEST/gtav-nx.nro" 2>/dev/null || cp "$NRO" "$DEST/gtav-nx.nro"
copy "$CACHE" "$DEST/deko3d_shaders.bin"
for d in game update user; do
  echo "   copying $d/"
  copy "$DATA/$d" "$DEST/data/$d"
done
if [ -d "$LSFG/Performance" ]; then
  mkdir -p "$DEST/lsfg/Cache"
  copy "$LSFG/Performance" "$DEST/lsfg/Cache/Performance"
  copy "$LSFG/Quality" "$DEST/lsfg/Cache/Quality"
fi
[ -n "$NSP" ] && copy "$NSP" "$OUT/gtav-nx.nsp"
cat > "$OUT/GTAVSWITCH360 - how to install.txt" <<TXT
GTAVSWITCH360 - made $(date '+%Y-%m-%d %H:%M') from your own copy of GTA V (Xbox 360, Title Update 27)

1. Copy everything in this folder to the root of your Switch's SD card (merge the switch folder; a FAT32 card is fine,
   no file here is over 4 GB). If this folder is the SD card itself, it is already done.
2. HOME menu icon$( [ -n "$NSP" ] && echo ": install gtav-nx.nsp with DBI (Browse SD card), then start Grand Theft Auto V from the HOME menu." || echo ": none (no prod.keys was chosen). Hold R while starting any game to open the Homebrew Menu, then pick gtav-nx." )
   Do not start it from the Album: the Album gives homebrew too little memory for GTA V.
3. Frame generation: $( [ -d "$LSFG/Performance" ] && echo "on (30 real -> 60 shown). The counter in the top-left corner shows both." || echo "off (no Lossless.dll was chosen)." )
4. Settings live in switch/gtav-nx/gtav.toml (made at the first start) and the game's pause menu.

Keep this folder to yourself: it holds files from your own game, your own DLL and (in gtav-nx.nsp) a program signed
with your console's keys. None of it may be shared.
TXT
if mount | grep -q " on $(cd "$OUT" && pwd -P) (msdos\|exfat"; then
  find "$OUT" \( -name '._*' -o -name '.DS_Store' \) -type f -delete 2>/dev/null || true
fi
echo "##DONE $OUT"
