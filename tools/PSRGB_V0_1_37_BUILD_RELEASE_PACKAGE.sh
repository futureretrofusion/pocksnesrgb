#!/usr/bin/env bash
set -euo pipefail

ROOT="${1:-$HOME/Documents/Amiga/PocketSNESRGB}"
VERSION="${VERSION:-0.1.37}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
OUTDIR="${OUTDIR:-$HOME/Downloads}"
KEEP_SYMBOLS="${KEEP_SYMBOLS:-0}"
NAME="PocketSNESRGB_V${VERSION}_AmigaOS68k"
WORK="$OUTDIR/$NAME"
ARCHIVE_LHA="$OUTDIR/$NAME.lha"
ARCHIVE_ZIP="$OUTDIR/$NAME.zip"

fail(){ echo "ERROR: $*" >&2; exit 1; }
need(){ command -v "$1" >/dev/null 2>&1 || fail "missing required command: $1"; }

need make
need sha256sum
need file
need zip

[[ -d "$ROOT" ]] || fail "source tree not found: $ROOT"
[[ -f "$ROOT/Makefile.amiga" ]] || fail "Makefile.amiga missing"

for check in \
  'FRF_PSRGB_V0122F1_CANONICAL_BRR_VALIDATED:pocketsnes/snes9x/soundux.cpp' \
  'FRF_PSRGB_V0134_MAME106_NATIVE_CHIPSET_CYCLE:sal/amiga/sal_video.c' \
  'FRF_PSRGB_V0135_SNES_PLAYER2_WIRING:menu/main.cpp' \
  'FRF_PSRGB_V0137_PHYSICAL_PAD_ASSIGNMENT_ENGINE:sal/amiga/sal_input.c'
do
  marker="${check%%:*}"; src="${check#*:}"
  grep -q "$marker" "$ROOT/$src" || fail "release marker missing: $marker"
done

if grep -q 'FRF_PSRGB_V0126_DIRECT_RGB565_HANDOFF' "$ROOT/menu/main.cpp"; then
  fail "known-bad V0.1.26 framebuffer regression is active"
fi

grep -q -- '-fsigned-char' "$ROOT/Makefile.amiga" || fail "-fsigned-char missing"
grep -q -- '-fno-strict-aliasing' "$ROOT/Makefile.amiga" || fail "-fno-strict-aliasing missing"
grep -q -- '-fwrapv' "$ROOT/Makefile.amiga" || fail "-fwrapv missing"

echo "=== PocketSNESRGB V$VERSION RELEASE PACKAGE ==="
echo "Source : $ROOT"
echo "Output : $OUTDIR"
echo

rm -f "$ROOT/PocketSNESRGB"
make -C "$ROOT" -f Makefile.amiga -j"$JOBS"
BIN="$ROOT/PocketSNESRGB"
[[ -s "$BIN" ]] || fail "build did not produce PocketSNESRGB"

mkdir -p "$OUTDIR"
rm -rf "$WORK"
rm -f "$ARCHIVE_LHA" "$ARCHIVE_ZIP"
mkdir -p "$WORK/LICENSES" "$WORK/docs"

cp -a "$BIN" "$WORK/PocketSNESRGB"

if [[ "$KEEP_SYMBOLS" != "1" ]] && command -v m68k-amigaos-strip >/dev/null 2>&1; then
  cp -a "$WORK/PocketSNESRGB" "$WORK/PocketSNESRGB.unstripped.tmp"
  if m68k-amigaos-strip "$WORK/PocketSNESRGB" 2>/dev/null && [[ -s "$WORK/PocketSNESRGB" ]]; then
    rm -f "$WORK/PocketSNESRGB.unstripped.tmp"
    echo "  stripped release copy"
  else
    mv -f "$WORK/PocketSNESRGB.unstripped.tmp" "$WORK/PocketSNESRGB"
    echo "  WARNING: strip failed; keeping unstripped release copy"
  fi
fi

[[ -f "$ROOT/LICENSE" ]] && cp -a "$ROOT/LICENSE" "$WORK/"
[[ -d "$ROOT/LICENSES" ]] && cp -a "$ROOT/LICENSES/." "$WORK/LICENSES/"
[[ -f "$ROOT/README.md" ]] && cp -a "$ROOT/README.md" "$WORK/"
[[ -f "$ROOT/POCKETSNESRGB_AMIGA_STATUS.md" ]] && cp -a "$ROOT/POCKETSNESRGB_AMIGA_STATUS.md" "$WORK/"
for doc in \
  "$ROOT/docs/CORE_POCKSNESRGB_MODIFICATIONS.md" \
  "$ROOT/docs/CURRENT_DEVELOPMENT_V0_1_37.md"
do
  [[ -f "$doc" ]] && cp -a "$doc" "$WORK/docs/"
done

GIT_SHA="unknown"
if [[ -d "$ROOT/.git" ]]; then
  GIT_SHA="$(git -C "$ROOT" rev-parse HEAD 2>/dev/null || echo unknown)"
fi

FILE_INFO="$(file "$WORK/PocketSNESRGB")"
BIN_SHA="$(sha256sum "$WORK/PocketSNESRGB" | awk '{print $1}')"
BIN_SIZE="$(wc -c < "$WORK/PocketSNESRGB")"
BUILD_UTC="$(date -u '+%Y-%m-%dT%H:%M:%SZ')"

cat > "$WORK/README_RELEASE.txt" <<EOF
PocketSNESRGB V$VERSION — AmigaOS 3.x / m68k release
=====================================================

Executable
----------
PocketSNESRGB

Build
-----
Built: $BUILD_UTC
Source commit: $GIT_SHA
Binary bytes: $BIN_SIZE
Binary SHA-256: $BIN_SHA
file(1): $FILE_INFO

Current release highlights
--------------------------
- AmigaOS 68k / 68060-oriented PocketSNES port
- known-good signed BRR/music decoding repair
- AHI stereo sound architecture
- native GREYSCALE / 16-colour / 32-colour / EHB64 / HAM6 modes
- optional AGA native modes when available
- separate RTG support
- runtime screen-mode cycle with OSD
- MAME-style input assignment GUI
- independent Player 1 and Player 2 SNES controller paths
- keyboard bindings for either player
- explicit PAD1 and PAD2 physical assignments; either physical pad can drive either player

Controls
--------
Open Input Assignments in the emulator menu for Player 1 / Player 2 mappings.
Ctrl+F9 cycles native colour modes forward.
Ctrl+F8 cycles native colour modes backward.
Plain F9 retains the separate native/RTG Workbench-window toggle.
Ctrl+F7 toggles AUTO versus fixed frameskip 1.

Important
---------
ROM images are NOT included.
No save states, SRAM, development backups, object files, logs or raw audio probes are included.

Source
------
https://github.com/futureretrofusion/pocksnesrgb

Licensing
---------
See LICENSE and LICENSES/ in this package. PocketSNESRGB contains code derived from PocketSNES and Snes9x; upstream notices are preserved.
EOF

if find "$WORK" -type f \( \
   -iname '*.sfc' -o -iname '*.smc' -o -iname '*.rom' -o -iname '*.srm' \
   -o -iname '*.sav' -o -iname '*.frz' -o -iname '*.sv0' -o -iname '*.sv1' \
   -o -iname '*.sv2' -o -iname '*.sv3' -o -iname '*.sv4' -o -iname '*.sv5' \
   -o -iname '*.sv6' -o -iname '*.sv7' -o -iname '*.sv8' -o -iname '*.sv9' \
   -o -iname '*.o' -o -iname '*.obj' -o -iname '*.log' -o -iname '*.raw' \
   \) -print -quit | grep -q .; then
  fail "forbidden ROM/save/build/debug data found in release staging directory"
fi

(
  cd "$WORK"
  find . -type f ! -name CHECKSUMS.sha256 -print0 | sort -z | xargs -0 sha256sum > CHECKSUMS.sha256
)

(
  cd "$OUTDIR"
  zip -9 -r "$ARCHIVE_ZIP" "$NAME" >/dev/null
)

if command -v lha >/dev/null 2>&1; then
  (
    cd "$OUTDIR"
    lha -a "$ARCHIVE_LHA" "$NAME" >/dev/null
  )
elif command -v lhasa >/dev/null 2>&1; then
  echo "NOTE: lhasa is usually extraction-only; ZIP created. Install 'lha' to also make an Amiga-native .lha archive."
else
  echo "NOTE: 'lha' not installed; ZIP created. Install an LHA archiver to also produce $NAME.lha."
fi

CHECKFILE="$OUTDIR/${NAME}_ARCHIVE_SHA256.txt"
: > "$CHECKFILE"
sha256sum "$ARCHIVE_ZIP" >> "$CHECKFILE"
[[ -f "$ARCHIVE_LHA" ]] && sha256sum "$ARCHIVE_LHA" >> "$CHECKFILE"

echo
echo "=== RELEASE PACKAGE COMPLETE ==="
echo "Directory : $WORK"
echo "ZIP       : $ARCHIVE_ZIP"
[[ -f "$ARCHIVE_LHA" ]] && echo "LHA       : $ARCHIVE_LHA"
echo "Checksums : $CHECKFILE"
echo
cat "$CHECKFILE"
