#!/usr/bin/env bash
set -euo pipefail

LIVE="${1:-$HOME/Documents/Amiga/PocketSNESRGB}"
REPO="${REPO:-futureretrofusion/pocksnesrgb}"
BRANCH="${BRANCH:-agent/v0.1.37-input-video-patchset-20260816}"
STAGE="${STAGE:-$HOME/Documents/GitHub/pocksnesrgb-v0137-sync}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"

fail(){ echo "ERROR: $*" >&2; exit 1; }
need(){ command -v "$1" >/dev/null 2>&1 || fail "missing required command: $1"; }

need git
need gh
need rsync
need make

[[ -d "$LIVE" ]] || fail "live source directory not found: $LIVE"
[[ -f "$LIVE/Makefile.amiga" ]] || fail "Makefile.amiga missing from live source"
[[ -f "$LIVE/sal/amiga/sal_video.c" ]] || fail "Amiga video backend missing"
[[ -f "$LIVE/sal/amiga/sal_input.c" ]] || fail "Amiga input backend missing"
[[ -f "$LIVE/menu/main.cpp" ]] || fail "frontend missing"
[[ -f "$LIVE/menu/menu.cpp" ]] || fail "menu missing"

for check in \
  'FRF_PSRGB_V0122F1_CANONICAL_BRR_VALIDATED:pocketsnes/snes9x/soundux.cpp' \
  'FRF_PSRGB_V0125_68060_CORE_PPU_FASTPATH:menu/main.cpp' \
  'FRF_PSRGB_V0134_MAME106_NATIVE_CHIPSET_CYCLE:sal/amiga/sal_video.c' \
  'FRF_PSRGB_V0135_PLAYER2_LOWLEVEL_DOUBLES:sal/amiga/sal_input.c' \
  'FRF_PSRGB_V0135_SNES_PLAYER2_WIRING:menu/main.cpp' \
  'FRF_PSRGB_V0136_DUAL_PLAYER_BINDING_ENGINE:sal/amiga/sal_input.c' \
  'FRF_PSRGB_V0137_PHYSICAL_PAD_ASSIGNMENT_ENGINE:sal/amiga/sal_input.c'
do
  marker="${check%%:*}"; file="${check#*:}"
  grep -q "$marker" "$LIVE/$file" || fail "required current marker missing: $marker in $file"
done

if grep -q 'FRF_PSRGB_V0126_DIRECT_RGB565_HANDOFF' "$LIVE/menu/main.cpp"; then
  fail "known-bad V0.1.26 direct RGB565 handoff is active; refusing to publish"
fi

grep -q -- '-fsigned-char' "$LIVE/Makefile.amiga" || fail "-fsigned-char missing"
grep -q -- '-fno-strict-aliasing' "$LIVE/Makefile.amiga" || fail "-fno-strict-aliasing missing"
grep -q -- '-fwrapv' "$LIVE/Makefile.amiga" || fail "-fwrapv missing"

echo "=== PocketSNESRGB V0.1.37 CURRENT SOURCE -> GITHUB ==="
echo "Live   : $LIVE"
echo "Stage  : $STAGE"
echo "Repo   : $REPO"
echo "Branch : $BRANCH"
echo

gh auth status >/dev/null 2>&1 || fail "GitHub CLI is not authenticated; run: gh auth login"

if [[ -d "$STAGE/.git" ]]; then
  git -C "$STAGE" remote set-url origin "https://github.com/$REPO.git"
  git -C "$STAGE" fetch origin --prune
else
  rm -rf "$STAGE"
  mkdir -p "$(dirname "$STAGE")"
  git clone "https://github.com/$REPO.git" "$STAGE"
  git -C "$STAGE" fetch origin --prune
fi

if git -C "$STAGE" show-ref --verify --quiet "refs/remotes/origin/$BRANCH"; then
  git -C "$STAGE" checkout -B "$BRANCH" "origin/$BRANCH"
else
  git -C "$STAGE" checkout -B "$BRANCH" origin/main
fi

PRESERVE_TMP="$(mktemp -d)"
trap 'rm -rf "$PRESERVE_TMP"' EXIT
if [[ -d "$STAGE/development" ]]; then
  cp -a "$STAGE/development" "$PRESERVE_TMP/"
fi

rsync -a --delete \
  --exclude='.git/' \
  --exclude='development/' \
  --exclude='PocketSNESRGB' \
  --exclude='PocketSNESRGB.debug' \
  --exclude='*.o' --exclude='*.obj' --exclude='*.d' --exclude='*.a' \
  --exclude='build/' --exclude='dist/' --exclude='tmp/' --exclude='temp/' \
  --exclude='KNOWN_GOOD_BACKUPS/' \
  --exclude='PSRGB_*_BACKUP_*/' --exclude='PSRGB_*_PREPATCH_*/' \
  --exclude='PSRGB_*_PRE_RECOVERY_*/' --exclude='PSRGB_*_BROKEN_STATE_*/' \
  --exclude='*.bak' --exclude='*.bak.*' --exclude='*.orig' --exclude='*.rej' \
  --exclude='*.before' --exclude='*.before_*' --exclude='*_before_*' \
  --exclude='*.log' --exclude='core' --exclude='core.*' \
  --exclude='*.raw' \
  --exclude='rom/' --exclude='roms/' --exclude='ROM/' --exclude='ROMs/' \
  --exclude='*.sfc' --exclude='*.smc' --exclude='*.fig' --exclude='*.swc' \
  --exclude='*.bs' --exclude='*.rom' --exclude='*.srm' --exclude='*.sav' \
  --exclude='*.frz' --exclude='*.sv0' --exclude='*.sv1' --exclude='*.sv2' \
  --exclude='*.sv3' --exclude='*.sv4' --exclude='*.sv5' --exclude='*.sv6' \
  --exclude='*.sv7' --exclude='*.sv8' --exclude='*.sv9' \
  --exclude='*.zip' --exclude='*.7z' --exclude='*.rar' --exclude='*.lha' \
  --exclude='*.lzh' --exclude='*.lzx' --exclude='*.tar' --exclude='*.tgz' \
  --exclude='*.tar.gz' --exclude='*.tar.xz' \
  "$LIVE/" "$STAGE/"

if [[ -d "$PRESERVE_TMP/development" ]]; then
  mkdir -p "$STAGE/development"
  cp -a "$PRESERVE_TMP/development/." "$STAGE/development/"
fi

if find "$STAGE" -type f \( \
     -iname '*.sfc' -o -iname '*.smc' -o -iname '*.rom' -o -iname '*.srm' \
     -o -iname '*.sav' -o -iname '*.sv0' -o -iname '*.sv1' -o -iname '*.sv2' \
     -o -iname '*.sv3' -o -iname '*.sv4' -o -iname '*.sv5' -o -iname '*.sv6' \
     -o -iname '*.sv7' -o -iname '*.sv8' -o -iname '*.sv9' -o -iname '*.raw' \
   \) -print -quit | grep -q .; then
  fail "ROM/save/raw file reached Git staging tree"
fi

echo "[build] Compiling staged source..."
rm -f "$STAGE/PocketSNESRGB" || true
make -C "$STAGE" -f Makefile.amiga -j"$JOBS"
[[ -s "$STAGE/PocketSNESRGB" ]] || fail "staged source did not produce PocketSNESRGB"

find "$STAGE" -type f \( -name '*.o' -o -name '*.obj' -o -name '*.d' \) -delete
rm -f "$STAGE/PocketSNESRGB" "$STAGE/PocketSNESRGB.debug"

cat > "$STAGE/docs/CURRENT_DEVELOPMENT_V0_1_37.md" <<'EOF'
# PocketSNESRGB current Amiga development state — V0.1.37

This source sync represents the working AmigaOS 68k development line through V0.1.37.

Key retained work includes:
- known-good V0.1.22F1 BRR/music repair
- 68060 stereo mixer and core/PPU fast paths
- native GREYSCALE, RGB16, RGB32, EHB64 and HAM6 output
- optional native AGA64 / AGA128 / AGA256 / HAM8 cycle when supported
- RTG modes kept separate from the native colour-depth cycle
- screen-mode OSD
- MAME-style input assignments
- real Snes9x Player 2 wiring
- independent P1 and P2 assignment banks
- physical PAD1/PAD2 bindings, allowing either physical controller to drive either SNES player

Preservation rules:
- Do not reintroduce the V0.1.26 direct RGB565 framebuffer handoff regression.
- Keep `-fsigned-char -fno-strict-aliasing -fwrapv` for the old Snes9x/APU core.
- Keep the V0.1.22F1 BRR decoder algorithm unless a replacement is validated against known-good music output.
EOF

git -C "$STAGE" status -sb
printf '\n--- DIFF STAT ---\n'
git -C "$STAGE" diff --stat
printf '\n--- CHANGED PATHS ---\n'
git -C "$STAGE" status --short

git -C "$STAGE" add -A

if git -C "$STAGE" diff --cached --quiet; then
  echo "No source changes to commit; remote branch already matches the sanitized live source."
else
  git -C "$STAGE" commit -m "Sync PocketSNESRGB V0.1.37 Amiga source"
  git -C "$STAGE" push -u origin "$BRANCH"
fi

echo
printf 'Branch head: '
git -C "$STAGE" rev-parse HEAD
printf 'Draft PR   : '
gh pr view 1 --repo "$REPO" --json url --jq .url 2>/dev/null || true

echo "DONE: current source was synced from the live tree through a disposable staging clone."
