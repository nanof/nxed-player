# Development

How the parts fit, how to make a game work that does not yet, and the scripts used to test the core. The code comments are in Spanish.

## Layout

| Path | What |
|---|---|
| `core/` | the emulator, plain C without the C library; `core.c` includes the rest as a single compilation unit |
| `windows/main.c` | Windows front end: window (GDI), sound (WASAPI), keyboard and gamepad (XInput), saved games |
| `web/page.html` | browser front end; `pack.py` fills in the `@...@` placeholders |
| `rom.asm`, `rom.py` | the player's own ROM: routines in assembler, and the font and the filler in Python |
| `build.py`, `pack.py`, `check.py` | build the engine, package a game, check a game |
| `harness/` | the core built with `NX_TRACE` plus a back door for Python (`harness.py`, ctypes) |
| `dev/` | test scripts, below |
| `tests/` | pytest |
| `example/` | the demo game |

## The packaged files

**`.exe`**: `build/player.exe` with the icon written into its resources, then the 16K ROM, the `.nex` and a 256-byte footer
(`struct Paquete` in `windows/main.c`, `pie()` in `pack.py`): `NXED-PACK-1`, the sizes, the CRC-32 of the `.nex`, the id, the title and
eight key codes (row × 16 + bit, `$FF` = none) for left, right, up, down, fire, start, fire 2 and start 2. The engine reads its own file
from the end.

**`.html`**: `web/page.html` with the WebAssembly, the ROM and the `.nex` compressed with zlib and in base64 inside `<script type="text/plain">`
blocks, and the settings as JSON. The page keeps about 60 ms of sound queued and runs a frame (20 ms of sound) whenever it falls short, so the sound sets the pace.

**Saved games** are a copy of the whole state of the core (`nx_state()`), with the CRC of the `.nex`, so they only load into the same game.

## When a game does not work

1. Run `python check.py game.nex` and read the first problem: the others are often a consequence of it.
2. **A ROM routine is missing.** `python dev/rom_usage.py game.nex` (or a folder of them) lists the ROM addresses each game jumps to and the bytes it
   reads (it needs the 48K ROM, see below). Write the routine in `rom.asm` at the same address, doing what the Sinclair one does for the
   inputs the game gives it, add the address to `ENTRADAS` in `rom.py`, and compare it with the original using `dev/rom_timing.py` (time
   and screen) and `dev/rom_compare.py` (the same game with both ROMs). Keep `rom.asm` free of Sinclair code: write it from the
   documented behaviour.
3. **A register, port or mode is not supported.** Teach it to the core (`next.c` for registers and ports, `video.c` for anything that
   draws), then add the register to `nr_known()` in `next.c` so the check stops reporting it, and add a case to `tests/test_check.py`.
   If something is known to be harmless with a given value, add it to `ALLOWED` in `check.py` with the reason.
4. **It runs but looks or sounds wrong.** That is the core doing something wrongly, which the check cannot see. Compare with a real Next or
   another emulator, picture by picture, with `dev/shots.py`.

## The 48K ROM in the dev scripts

A few scripts compare against the Sinclair 48K ROM. It is never in this repository: they take it from the `ZX48_ROM` environment variable
or from the copy that SkoolKit installs (`pip install skoolkit`).

## Scripts in dev/

Build the harness first (`python build.py harness`).

| Script | What it checks |
|---|---|
| `cpu.py [n]` | every Z80 instruction with random registers and memory, against the SkoolKit simulator (needs `skoolkit`) |
| `shots.py game.nex folder 100 300 [KEY@from-to ...] [--rom48]` | pictures at those frames, pressing those keys |
| `web.py game.nex [frames]` | the WebAssembly (run with Node) against the native core: same picture, sound and state after N frames |
| `sound.py game.nex out.wav [frames] [KEY@from-to ...]` | that the tones the game asks of the AY are in the output; leaves the `.wav` (needs `numpy`) |
| `window.py game.exe folder 5 ENTER@1 RIGHT@6-8 F5@7 ...` | the real `.exe`, in the background, without focus and muted; pictures and keys (Windows) |
| `browser.py game.html folder` | the `.html` opened as a file in Edge or Chrome without a window: touch buttons, and a game saved and loaded across two sessions (Node 22+) |
| `rom_usage.py game.nex\|folder ... [--frames N]` | what each `.nex` executes or reads from the ROM, with random keys (48K ROM) |
| `rom_timing.py` | every routine of `rom.asm` against the 48K one: screen, tones and time taken (48K ROM) |
| `rom_compare.py game.nex folder 100 300 [KEY@from-to ...]` | the same game with the player's ROM and with the 48K one, picture by picture (48K ROM) |

## Releasing

1. `python -m pytest tests` with everything built.
2. Bump `VERSION` in `build.py`, then `python build.py` and `python build.py kit`.
3. Package the demo from the unzipped kit on a machine without compilers, and play the `.exe` and the `.html`.
4. Publish the kit zip as a release.

The GitHub Actions workflow in `.github/workflows/build.yml` builds the engine and the kit on Windows and runs the tests.
