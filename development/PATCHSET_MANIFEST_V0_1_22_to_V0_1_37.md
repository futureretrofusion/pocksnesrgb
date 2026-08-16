# PocketSNESRGB AmigaOS development patch archive — V0.1.22 to V0.1.37

This branch preserves the later Amiga development work that post-dates the current public `main` source snapshot.

## Current direction

The latest line here is V0.1.37. It adds explicit physical PAD1/PAD2 assignment so either physical controller can be mapped to either SNES player from the GUI.

Key current milestones:

- V0.1.22F1 — validated BRR signed-shift repair; known-good SNES music baseline.
- V0.1.23A — fast HAM6 plus direct Amiga joystick parser repair.
- V0.1.24 — 68060 stereo mixer specialization.
- V0.1.25 — 68060 core/PPU fast path; known-good performance baseline.
- V0.1.27A onward — Amiga save-state path and ten-slot work.
- V0.1.30/V0.1.31 — runtime colour-cycle / frameskip controls.
- V0.1.32/V0.1.34 — native GREYSCALE, RGB16, RGB32, EHB64, HAM6 and capability-gated AGA modes with OSD; RTG removed from native colour cycling.
- V0.1.33D — current-renderer input-assignment GUI repair.
- V0.1.35 — Snes9x Player 2 bridge and two-controller lowlevel path.
- V0.1.36 — separate Player 1 / Player 2 assignment banks in `pad_config[32]`.
- V0.1.37 — explicit physical `PAD1` / `PAD2` binding codes so either physical pad can drive either emulator player.

## Critical preservation rules

- **Do not apply V0.1.26 direct RGB565 handoff.** It is a known regression.
- Preserve the V0.1.22F1 BRR decoder repair when touching audio.
- Preserve `-fsigned-char -fno-strict-aliasing -fwrapv` for the old Snes9x/APU core.
- Do not reintroduce runtime `Settings.SixteenBitSound` / `so.sixteen_bit` switching where the compile-time S16 path has replaced it.
- Keep RTG16/RTG24 outside the Ctrl+F8/F9 native colour-cycle path. Plain F9 remains the separate RTG-window toggle.
- Current native cycle target: GREYSCALE -> RGB16 -> RGB32 -> EHB64 -> HAM6 -> AGA64/128/256/HAM8 when native AGA capability is available.

## Why this is an archive branch

The public `main` branch is an older source snapshot and does not contain every intermediate local development state that these patches were tested against. This is therefore a recoverable development checkpoint rather than a blind source replacement.

The authoritative next source sync should come from the current tested local working tree at:

`$HOME/Documents/Amiga/PocketSNESRGB`

and should be reviewed against this archive before merging.
