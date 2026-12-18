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
(`struct Package` in `windows/main.c`, `pie()` in `pack.py`): `NXED-PACK-1`, the sizes, the CRC-32 of the `.nex`, the id, the title and
eight key codes (row × 16 + bit, `$FF` = none) for left, right, up, down, fire, start, fire 2 and start 2. The engine reads its own file
from the end.

**`.html`**: `web/page.html` with the WebAssembly, the ROM and the `.nex` compressed with zlib and in base64 inside `<script type="text/plain">`
blocks, and the settings as JSON. The page keeps about 60 ms of sound queued and runs a frame (20 ms of sound) whenever it falls short, so the sound sets the pace.

**Saved games** are a copy of the whole state of the core (`nx_state()`), with the CRC of the `.nex`, so they only load into the same game.

## Tracks

A track (`.nxr`, `harness.Track`) is a recorded game: the input of every frame from `nx_load`, which plays the same game again because
the core is deterministic. All little-endian:

| Offset | What |
|---|---|
| 0 | `NXED-TRACK-1`, padded with zeros to 16 bytes |
| 16 | CRC-32 of the `.nex` and of the 16K ROM, number of frames, number of runs (4 × u32) |
| 32 | the runs, 11 bytes each: how many frames (u16, 1-65535) and the input of those frames (9 bytes) |

The input of a frame is the 8 keyboard rows, bit set = pressed (bits 0-4; row *r* is the one read with bit 8+*r* of the port at 0, as in
`harness.ROWS`), and the Kempston byte (1 right, 2 left, 4 down, 8 up, 16 fire). The players record what `read_input()` (`readInput()` in the page) gave the core in each
frame and, when watching, put the track's input in its place just before `nx_frame()`. `player.exe --test FRAMES out.bin game.nxr`
plays a track without a window and leaves the last picture, to compare it with the harness:

```python
track = harness.Track.load("game.nxr")
track.check(nex, rom)                # ValueError if it was recorded with another .nex or ROM
core.play_track(track)               # from core.frame to the end; frames=n for a stretch, each=f to look at every frame
```

`Track.new(nex, rom)` makes an empty one: append 9-byte inputs to `frames` and `save(path)`.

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

## Debugging a game with the harness

`harness.Core` runs a `.nex` from Python with the core in the same process. Besides `load`, `keys`, `run`, `pixels`, `png`,
`warnings` and `unload` (unloads the library, so its copy can be deleted), and the module's `save_png(path, rgba)` (PNG without other
libraries) and `rom48()` (the 48K ROM for the dev scripts, see above), it has a debugging side that runs entirely in C (none of it is in `player.exe` or `core.wasm`: it is all under `NX_TRACE`):

| Method | What |
|---|---|
| `mode(draw, sound)` | without drawing or sound it runs 5-10 times faster and the game evolves the same; it applies from the next frame. Draw just the last frame to look at it |
| `run_until(frames)` | runs until those frames end (returns `None`) or something armed fires (returns a `Stop`: `reason`, `pc`, `addr`, `value`, `frame`, `t`). It stops after a whole instruction, also in the middle of a frame, and the next call goes on from there |
| `break_pc(addr, page=None)` | stop before running the instruction at `addr`; with `page`, only when that 8K page is mapped there. Never fires while the CPU is halted |
| `watch(addr, write=True)` | stop after the instruction that writes (or reads, also as an opcode) that byte; `pc` is that instruction |
| `watch_port(port, mask, direction)` | stop after an `IN` (1), an `OUT` (2) or both (3) to a matching port |
| `stop_on_halt_di()`, `stop_on_warning()` | stop on `HALT` with interrupts off (once), or when the core meets something it does not support |
| `clear_breaks()` | remove every breakpoint and watch |
| `mid_frame()` | whether `run_until` left it in the middle of a frame (a stop after an instruction) or at the end of one |
| `peek`, `phys`, `poke`, `poke_phys`, `registers(**changes)`, `pages()` | read and write memory (CPU view or 8K page) and registers; `poke` does not fire the watches |
| `save_state()`, `load_state(bytes)`, `ram_offset()` | the whole state, also in the middle of a frame (image and sound of that frame included); the 224 RAM pages start at `ram_offset()` inside it |
| `image_crc()` | CRC-32 of the image, to compare pictures without writing PNG |
| `set_input(input)`, `play_track(track, frames, sound, each)`, `fps()` | put one frame's input (9 bytes, see [Tracks](#tracks)); play a track from `frame`; the frame rate the game has set (50 or 60 Hz, slightly off) |
| `break_if(addr, what, op, value, mem, times, page)` | a PC breakpoint that stops only when a register (`a`...`l`, `bc`...`iy`) or the byte or word at `mem` compares true (`= != < > <= >=`, or `&` for bits in common), and only on the `times`-th time; checked in C |
| `record_history(on)`, `history(n)` | a ring of the last 65536 instructions: `(pc, page, interrupt, frame)`, oldest first; an interrupt entry carries the interrupted PC. Loading a state clears it |
| `ram()`, `palettes()`, `sprites()`, `patterns()`, `copper()`, `clip_windows()`, `misc()` | one copy of the 224 RAM pages, the 8 palettes (9-bit colour, bit 15 the Layer 2 priority), sprite attributes and patterns, the copper program, the clip windows, and the copper state, ports and frame timing |
| `set_palette(palette, index, value)` | set one 9-bit colour (`RRRGGGBBB`) in one of the 8 palettes, to try a colour without rebuilding |
| `layers(mask)` | draw only some layers from the next frame on (1 ULA, 2 Layer 2, 4 sprites, 8 tilemap): to look at each one on its own |
| `zones(classes)`, `set_zone(page, offset, n, zone)`, `watch_zones(on)`, `zone_info()` | a class for each byte of the 224 pages (0 none, 1 game code, 2 port code, 3 fixed table) and a guard that stops (`reason` `zone`) on a write the classes rule out: game code written by the port or by the stack, port code written by anything but port code or by the stack, any table. Writes that leave the byte as it was and writes through the Layer 2 window of port `$123B` do not count. `zone_info()` says page, offset, class, the writer's class, whether it was the stack, SP and the writer's page; `set_zone` silences a range |
| `record_page_reads(on)`, `page_reads()` | the 8K RAM pages read (as data or code, through the MMU) while `run_until` runs: to show that some pages are never used |
| `record_palette_writers(on)`, `palette_writers()` | for each palette entry, up to 4 writers: the instruction (PC and page), the word on top of the stack (the likely return of the routine that called it) and how many times |

The cost: with nothing armed the core checks one flag after each instruction (`nx_hooks`), which does not show in the speed. The history adds a call per instruction while it is on (about 30 % slower). The C side
is in `harness/harness.c` (`t_run`, `t_break_pc`, `t_watch_write`, `t_watch_read`, `t_watch_port`, `t_stop_info`, `t_save`, `t_load`, `t_image_crc`...); in the core
the hooks are a handful of `#ifdef NX_TRACE` lines in `next.c` (`nx_on_access`, `nx_on_pal`, `nx_wr_l2`), `z80.c` (`nx_on_int`), `video.c` (`nx_layers`) and `audio.c`, and `nx_frame` keeps what it carries from one
stretch to the next in `nx_loop` so it can stop and go on. `tests/test_harness.py` shows each one on the demo.

## Releasing

1. `python -m pytest tests` with everything built.
2. Bump `VERSION` in `build.py`, then `python build.py` and `python build.py kit`.
3. Package the demo from the unzipped kit on a machine without compilers, and play the `.exe` and the `.html`.
4. Publish the kit zip as a release.

The GitHub Actions workflow in `.github/workflows/build.yml` builds the engine and the kit on Windows and runs the tests.
