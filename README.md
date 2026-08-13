# PocketSNESRGB

**PocketSNESRGB** is a Future Retro Fusion AmigaOS 68k development branch derived from PocketSNES and the Snes9x SNES emulation core.

The project focuses on native Amiga graphics output, CyberGraphX RTG, AHI audio, native input and 68060 / PiStorm / Emu68-era performance work.

## Future Retro Fusion Amiga work

- HAM6 output
- EHB64 output
- RGB native output
- CyberGraphX RTG16 / RTG24 output
- RTG Workbench window support
- RTG fullscreen support
- runtime native/RTG display switching
- 44.1 kHz signed-16 stereo AHI audio
- native Amiga keyboard handling
- Mame106RGB-derived frame scheduling
- Amiga save-state integration
- ten-slot save-state browser
- 68060-oriented CPU / PPU / mixer optimisation

## Building

Use `Makefile.amiga` and override local toolchain paths as required.

## ROMs and game data

No commercial SNES ROM images, SRAM, save states or copyrighted game archives are included.

## Upstream and licensing

PocketSNESRGB contains upstream PocketSNES and Snes9x source. Future Retro Fusion does not claim authorship of those upstream projects. Existing copyright and licence notices are retained.

See `LICENSE`, `LICENSES/`, `data/manual-en.txt`, and embedded source-file notices.
