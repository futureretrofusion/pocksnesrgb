# PocketSNESRGB Amiga 68k — V0.1 integration status

## Implemented

- Native AmigaOS 3.x SAL replacement for PocketSNES.
- 320×240 RGB565 render buffer allocated in Fast/public RAM.
- 65,536-entry RGB565-to-32-colour lookup table.
- Fixed 4R × 4G × 2B native palette for deterministic low-overhead conversion.
- MAME106-derived exact five-plane chunky-to-planar converter.
- Correct C ABI wrapper around the MAME register ABI.
- Two native `ScreenBuffer` objects with safe-message tracking.
- Frame is dropped **before** RGB lookup/C2P when the back buffer is unsafe.
- No `WaitTOF()` in the running presentation path.
- Immediate keyboard and lowlevel.library joystick/CD32 polling.
- Input remains independent from displayed-frame skipping.
- PAL 239-line and NTSC 224-line centring inside a 320×256 screen.
- Portable C C2P fallback and host round-trip test.

## Deliberately deferred

- AHI audio output. V0.1 advances and discards mixed samples so SPC/DSP state remains active.
- Dynamic 32-colour palette selection.
- RTG 16-bit direct output.
- 6-plane EHB mode.
- Runtime mode-selection UI.
- On-Amiga compile and hardware validation; the current execution environment has no m68k-amigaos toolchain.

## First hardware acceptance test

1. Build for 68060 with `make -f Makefile.amiga -j2`.
2. Launch a legal homebrew/test ROM from Workbench or Shell.
3. Confirm keyboard and CD32-pad controls update every emulated frame.
4. Confirm no tearing/colour-plane separation while moving.
5. Compare responsiveness with the current CaffeineOS NuPocketSNES executable.
6. Record FPS, busy-frame drops and audio-disabled CPU headroom.

The next milestone should add AHI only after the native display/input path is stable.
