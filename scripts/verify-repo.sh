#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
fail(){ echo "VERIFY FAILED: $*" >&2; exit 1; }

echo "=== PocketSNESRGB repository verification ==="

for dir in menu pocketsnes pocketsnes/snes9x sal sal/amiga data; do
    [ -d "$dir" ] || fail "missing source directory: $dir"
done

for marker in \
    FRF_PSRGB_V0129_TEN_SLOT_SAVESTATE_MENU \
    FRF_PSRGB_V0127A_AMIGA_SAVESTATES \
    FRF_PSRGB_V0127A_NATIVE_SNAPSHOT_IO \
    FRF_PSRGB_V0125_68060_CORE_PPU_FASTPATH \
    FRF_PSRGB_V0124_MIXSTEREO_ROUTE_CACHE \
    FRF_PSRGB_V0122F1_CANONICAL_BRR_VALIDATED \
    FRF_PSRGB_V0122_RELEASE_EXACT_NUSDL_AUDIO
do
    grep -R -q --exclude-dir=.git -- "$marker" . || fail "missing source marker: $marker"
    echo "OK marker: $marker"
done

BAD="$(find . -type f \( -iname '*.sfc' -o -iname '*.smc' -o -iname '*.fig' -o -iname '*.swc' -o -iname '*.bs' -o -iname '*.rom' -o -iname '*.srm' -o -iname '*.sav' -o -iname '*.frz' -o -iname '*.sv0' -o -iname '*.sv1' -o -iname '*.sv2' -o -iname '*.sv3' -o -iname '*.sv4' -o -iname '*.sv5' -o -iname '*.sv6' -o -iname '*.sv7' -o -iname '*.sv8' -o -iname '*.sv9' \) ! -path './.git/*' -print)"
[ -z "$BAD" ] || { echo "$BAD"; fail "ROM/save material found"; }

BAD="$(find . -type f \( -iname '*.zip' -o -iname '*.7z' -o -iname '*.rar' -o -iname '*.lha' -o -iname '*.lzh' -o -iname '*.lzx' -o -iname '*.tar' -o -iname '*.tgz' -o -iname '*.tar.gz' -o -iname '*.tar.xz' \) ! -path './.git/*' -print)"
[ -z "$BAD" ] || { echo "$BAD"; fail "archive found"; }

BAD="$(find . -type f \( -name '*.o' -o -name '*.obj' -o -name '*.o.d' -o -name '*.obj.d' -o -name '*.d' -o -name 'PocketSNESRGB' -o -name 'PocketSNESRGB.debug' \) ! -path './.git/*' -print)"
[ -z "$BAD" ] || { echo "$BAD"; fail "generated build material found"; }

PERSONAL_HOME="/home/${USER}/"

if grep -RIn \
    --exclude-dir=.git \
    --exclude='verify-repo.sh' \
    -- "$PERSONAL_HOME" \
    .
then
    fail "personal filesystem path found"
fi

BIG="$(find . -type f ! -path './.git/*' -size +90M -print)"
[ -z "$BIG" ] || { echo "$BIG"; fail "file above 90 MiB found"; }

[ -s LICENSE ] || fail "LICENSE missing"
[ -s LICENSES/SNES9X-LICENSE.txt ] || fail "Snes9x licence missing"
[ -s LICENSES/README.md ] || fail "licensing overview missing"

echo
echo "Verification PASS."
