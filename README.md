# NXED Player

**Play ZX Spectrum Next games on Windows and in any browser, each one as a single file.**

[Versión en castellano](README.es.md)

NXED Player takes a `.nex` file and turns it into:

| | |
|---|---|
| `game.exe` | Windows 10 and 11 (64-bit). Double click and play: nothing to install, about 150 KB plus the game. |
| `game-windows.zip` | The same `.exe` zipped: the one to share or upload, since browsers and some antivirus programs distrust a bare `.exe`. |
| `game.html` | Any modern browser: Windows, Mac, Linux, Android, iPhone. One file, works offline, with touch controls on phones. |
| `game-itch.zip` | Optional: the page ready to upload to itch.io as an HTML game, with a download button. |

![The demo running in the player](docs/img/demo.png)

It is a small emulator written for this, in plain C with no libraries: the same code runs natively on Windows and as WebAssembly in the
browser. It does **not** contain any Sinclair ROM or code from other emulators; it comes with a ROM of its own
([rom.asm](rom.asm)) that has the handful of routines games usually call, plus its own font.

It was made to publish the [teclasdegoma](https://teclasdegoma.itch.io) *Next Edition* ports outside the Next, and is now open for anyone
who wants to do the same with their own Next games.

## What it is and what it is not

The player emulates **the part of the Next that those games use**, not the whole machine. So far it has only been tried with those
ports and the demo here. A game that is a single `.nex` and does not use the SD card or NextZXOS stands a good chance; many others will
not. You do not need to guess: before packaging, `pack.py` plays the game for a while with random keys and refuses to package it if
it touches something the player does not support, telling you what and where (see [Checking a game](#checking-a-game)).

Supported: Z80N CPU at every speed, ULA screen, Layer 2 (256×192, 320×256, 640×256), tilemap (40 and 80 columns), 128 hardware sprites
(anchors and relative sprites included), palettes, clip windows, scrolling, copper, zxnDMA in continuous mode, MMU and 128K paging,
three AY chips (TurboSound) and the beeper, keyboard and Kempston joystick. Full list in [docs/hardware.md](docs/hardware.md).

Not supported: NextZXOS and esxDOS (no files, no `RST 8`), loading screens in the `.nex`, games that load more data from the `.nex` while
playing, BASIC, the Sinclair ROM routines other than the ones in [rom.asm](rom.asm), LoRes, Timex modes, ULA+, line interrupts, the DACs,
mouse, memory contention, and DMA burst mode with prescaler.

## Quick start

You need **Python 3.11 or later**. Nothing else to package a game if you use the release kit.

1. Download the kit (`nxed-player-<version>.zip`) from the Releases page, once there is a release, and unzip it. It has the engine already built in `build/`.
   (Or build it yourself: see [Building from source](#building-from-source).)
2. Put a settings file next to your game, with the same name: `mygame.nex` → `mygame.toml` (see [Settings](#settings)).
3. Run:

   ```
   python pack.py path/to/mygame.nex
   ```

   After under a minute of checking you get `mygame.exe` and `mygame.html` in the same folder.

To try it first with the demo in [example/](example) (a ball you move over a Layer 2 sky, which beeps on the AY), assemble it with
[sjasmplus](https://github.com/z00m128/sjasmplus) and package it:

```
cd example
sjasmplus demo.asm
cd ..
python pack.py example/demo.nex
```

## Settings

Everything is optional. Without a settings file the arrows and a gamepad act only as a Kempston joystick, and the title is the file name.

```toml
[game]
title = "My Game"              # window and page title
id = "my-game"                 # file names and saved-game slot (default: from the .nex name)
icon = "mygame.ico"            # icon of the .exe (default: the NXED one); relative to this file

[controls]                     # the Spectrum key each direction and button presses
left = "O"
right = "P"
up = "Q"
down = "A"
fire = "SPACE"
fire2 = ""                     # second button (B or X on a gamepad); empty = none
start = "ENTER"                # START button
start2 = ""                    # if starting needs two keys, START presses this one right after `start`

[labels]                       # texts of the browser page
help = "Arrows or O P Q A to move, SPACE to fire"   # shown on the start screen
fire = "FIRE"                  # touch buttons
fire2 = "FIRE 2"
toggle = "Symbol Shift"        # button that presses SYMBOL SHIFT; "" hides it

[itch]                         # also make <id>-itch.zip for an itch.io page
url = "https://you.itch.io/my-game/purchase"
minutes = 2                    # after this many minutes of play, a small banner offers the download (the game does not stop)
message = "Enjoying it? Download it and support the author if you like."

[check]
toggle = ""                    # a key check.py presses every 30 seconds while testing (for games with a mode switch)
```

Keys: `SHIFT` (or `CAPS`), `Z X C V A S D F G Q W E R T 1 2 3 4 5 0 9 8 7 6 P O I U Y ENTER L K J H SPACE SYMBOL M N B`.

The arrows, the touch pad and the gamepad press the key you set **and** the Kempston joystick at the same time, so games that read either
one just work.

## Playing

| | Windows (`.exe`) | Browser (`.html`) |
|---|---|---|
| Symbol Shift | Tab, Ctrl or Y on the gamepad | Tab, Ctrl, the button or Y |
| Caps Shift / Delete | Shift / Backspace | Shift / Backspace |
| Save / load the game | F5 / F9 | buttons |
| Full screen | F11 or Alt+Enter (Esc leaves) | button |
| Fill the window without integer scaling | F8 | automatic when 2× does not fit |
| Screen filter: CRT Scanlines, CRT Soft Scanlines, CRT TV, CRT PC Monitor, Sharp (fills the screen, every pixel the same width), Scale2x (rounds the diagonals of the pixel art) | F7 or right click (kept for next time) | the menu in the bar (kept for next time) |
| Restart / pause | F12 / Pause | button / switching to another window |
| Volume / mono sound | F3 / F4, or right click (kept for next time) | the menus in the bar (kept for next time) |
| Border round the screen on / off | F6 or right click (kept for next time) | button (kept for next time) |
| The player's keys | F1 | F1 or Keys |
| Record a game from the start / stop | F2 (saved in `Documents\NXED`) | Record / Stop (downloads it) |
| Watch a recorded game (`.nxr`) | drop it on the window, or `game.exe game.nxr` | Watch, or drop it on the page |

There is one saved game per game, kept in `%LOCALAPPDATA%\NXED` or in the browser storage. It only loads into the same `.nex`: a new
version of the game starts clean.

A recorded game (`.nxr`) is the keys of every frame from the start, a few kilobytes for many minutes. Watching it plays the same game
again, on Windows, in the browser or in the [harness](docs/development.md#tracks); press any game key to take over. Like a saved game, it
only plays in the same `.nex` (and the same ROM).

The `.exe` is not signed, so the first time someone opens one they downloaded, Windows SmartScreen shows a warning ("More info" → "Run
anyway"). Signing it needs a code-signing certificate of your own. Some antivirus programs may also flag it
(a false positive: it is an unsigned program with the game appended); share the `-windows.zip` and, if it happens, report the file to
the antivirus maker as a false positive.

## Checking a game

```
python check.py path/to/mygame.nex
```

It plays two 4-minute runs with random keys (`pack.py` runs it for you) and fails if the game:

- calls a ROM routine the player's ROM does not have,
- uses a Next register, port, video mode or instruction the core does not know,
- never gets going or freezes (the picture stops changing).

It tells you what it saw, how many times, and the address and frame of the first one. Pictures of each run go to `build/check/`: look at
them, because random keys rarely get past the first screens and a game with an attract mode can look alive without having started.

What a failure means:

- *calls a ROM routine that rom.asm does not have*: the game uses the Sinclair ROM. Write that routine in [rom.asm](rom.asm) (same entry
  address, same behaviour) and add it to `ENTRADAS` in [rom.py](rom.py). See [docs/development.md](docs/development.md).
- *unsupported: ...*: teach the core that feature (in `core/`), or change the game so it does not use it.
- *never gets going*: usually the `[controls]` do not start the game; set `start`/`start2`.

`--no-check` packages anyway. On a machine where the check cannot run (no harness and no compiler to build it), `pack.py` warns and goes on.

## Building from source

```
python build.py              # builds whatever this machine can
python build.py kit          # dist/nxed-player-<version>.zip, for people without compilers
```

| Part | File | Needs |
|---|---|---|
| ROM | `build/rom.bin` | [sjasmplus](https://github.com/z00m128/sjasmplus) |
| Windows engine | `build/player.exe` | Visual Studio 2022 or Build Tools, *Desktop development with C++* |
| Browser engine | `build/core.wasm` | [LLVM](https://github.com/llvm/llvm-project/releases) clang (a recent release) with `wasm-ld` (Emscripten is not needed) |
| Check harness | `build/harness.dll` / `.so` / `.dylib` | MSVC on Windows; `cc`, `clang` or `gcc` on Linux and macOS |

Tools are found through the `SJASMPLUS`, `CLANG` and `CC` environment variables, the `PATH`, or their usual install folders.
`pack.py` itself runs anywhere Python does: on Linux or macOS it writes the same `.exe` (without an icon: Windows shows the generic one) and `.html`.

Tests: `python -m pytest tests` (some are skipped if a part is not built).

## How it works

- `core/` is the emulator: `z80.c` (Z80N), `video.c` (ULA, Layer 2, tilemap, sprites, drawn line by line so copper and mid-frame changes
  land where they should), `audio.c` (three AYs and the beeper, filtered down to 48 kHz), `next.c` (memory, ports, NextRegs, copper, DMA,
  interrupts and the `.nex` loader). No C library, so the very same code builds with MSVC and for WebAssembly.
- `windows/main.c` is the Windows front end (GDI, WASAPI, XInput). The game is appended to the `.exe`: ROM, `.nex` and a 256-byte footer
  with the title and controls.
- `web/page.html` is the browser front end: the WebAssembly, the ROM and the game go inside the page, compressed and in base64; the sound
  is scheduled with Web Audio and keeps the pace.
- `check.py` and the `dev/` scripts drive the core through `harness/`, a build of the core with tracing that Python loads with ctypes.

The code comments are in Spanish; the documentation is in English and Spanish. More in [docs/hardware.md](docs/hardware.md) and
[docs/development.md](docs/development.md).

## License

See [LICENSE](LICENSE). Games you package are yours (or their authors'): the license of the player does not cover them.
