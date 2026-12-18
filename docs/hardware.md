# What the player emulates

NXED Player emulates the parts of the ZX Spectrum Next that its games use. This page lists them. The definitive list of NextRegs is
`nr_known()` in [core/next.c](../core/next.c); anything outside it makes `check.py` fail.

## Machine

- **CPU:** Z80 with the Z80N extensions, at 3.5, 7, 14 and 28 MHz (NextReg `$07`). Undocumented flags included; checked instruction by
  instruction against the SkoolKit simulator (`dev/cpu.py`).
- **Frame:** 50 Hz only. A game that asks for 60 Hz (NextReg `$05`) is reported.
- **Interrupts:** the ULA frame interrupt in IM 1 and IM 2, and the Next hardware IM 2 mode (NextReg `$C0`). Line interrupts are not
  emulated.
- **Memory:** 1.75 MB of RAM (224 pages of 8K), MMU (NextRegs `$50`-`$57`), 128K paging through `$7FFD` and `$DFFD`, and the normal `$1FFD`
  paging. The +3 special (all-RAM) paging is not supported. Memory contention is not emulated, so code that depends on exact 3.5 MHz timing
  may run a little fast.
- **ROM:** the player's own 16K ROM ([rom.asm](../rom.asm)), not Sinclair's. It has the font at `$3D00` and these entry points:
  `$0010` print a character, `$0038` the interrupt (frame counter and keyboard), `$028E` KEY-SCAN, `$03B5` BEEPER, `$03F8` BEEP, `$0D6B` CLS,
  `$1601` CHAN-OPEN, `$229B` BORDER and `$2D2B` STACK-BC. The text that a game prints through the ROM looks slightly different, because the
  font is not Sinclair's.

## Video

- **ULA:** the standard screen with border, ULA scroll (`$26`, `$27`) and the ULA palette. Not supported: LoRes, Timex hi-res and hi-colour,
  ULA+, half-pixel scroll. Port `$FF` can be switched off with bit 0 of NextReg `$82`, so the Timex writes of a game that does it
  are not reported; switching off any other internal port (the other bits of `$82`) is reported.
- **Layer 2:** 256×192 (8 bits), 320×256 (8 bits) and 640×256 (4 bits), with scroll, palette offset, clip window and banks set by
  `$12`/`$13` and port `$123B`.
- **Tilemap:** 40×32 and 80×32, 8×8 tiles in 4 bits, with or without attributes, scroll, transparency and clip window.
- **Sprites:** 128 sprites, 8-bit and 4-bit patterns, mirroring, rotation, scaling, anchors with relative sprites, clip window, attribute
  writes through port `$57` and NextRegs `$34`-`$39` / `$75`-`$79`. Reading sprite collisions (port `$303B`) is not supported.
- **Layers:** the six priority orders of NextReg `$15` (the two colour-blending modes are reported), global transparency `$14`, fallback
  colour `$4A`.
- **Palettes:** all eight palettes, 8 and 9-bit writes (NextRegs `$40`-`$44`).
- **Copper:** 1K instructions, the three run modes, WAIT and MOVE; changes land on the right line because the picture is drawn in stretches
  as the beam goes.
- **Output:** 320×256 pixels (the 256×192 screen plus 32 pixels of border on each side).

## Sound

- Three AY-3-8910 chips (TurboSound, selected through `$FFFD`), with stereo panning, and the beeper (port `$FE`). Mixed and filtered down to
  48 kHz stereo.
- Not supported: the DACs (SpecDrum, Covox, SoundDrive) and the NextReg `$2D` DAC.

## DMA

zxnDMA, memory to memory and memory to port, in continuous mode, with the usual load, enable and continue commands. Burst mode with
prescaler and the other commands are reported.

## Input

- Keyboard: the 40 keys of the Spectrum matrix (port `$FE`). The extended Next keys are not.
- Kempston joystick on ports `$1F` and `$37`: right, left, down, up and fire.
- Not supported: mouse, the second joystick and the Sinclair joystick ports except through the keys you map.

## The .nex file

- Versions 1.0 to 1.2, and 1.3 without a copper block in the header.
- The banks, the entry point, the stack, the border colour and the bank mapped at `$C000` are used.
- Refused by `pack.py`: a loading screen, a file handle kept open for the game (it loads more data from the `.nex` while playing), a file
  shorter than its banks, or more than 4 MB.
- The NextZXOS state the game starts in: 28 MHz, IM 1, the ROM paged in at `$0000`, banks 5, 2 and 0 at `$4000`-`$FFFF`, Layer 2 in bank 8,
  and colour 24 of the ULA palette left black (on a real Next NextZXOS leaves it at `$E3`, transparent).

## Not there at all

NextZXOS and esxDOS (`RST 8`, files, the SD card), BASIC, the Sinclair ROM routines not listed above, Pi accelerator, UART, Wi-Fi, RTC and
the multiface.
