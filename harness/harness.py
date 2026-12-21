"""The core from Python, for check.py and the dev/ scripts (build/harness.dll, .so or .dylib: `python build.py harness`).

NX_DLL changes the file name (dev/rom_compare.py loads two copies, because the core state is global).
"""
import ctypes as C
import os
import struct
from dataclasses import dataclass
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
LIB_NAME = {"win32": "harness.dll", "darwin": "harness.dylib"}.get(sys.platform, "harness.so")
W, H = 320, 256
ROWS = ["SHIFT Z X C V", "A S D F G", "Q W E R T", "1 2 3 4 5", "0 9 8 7 6", "P O I U Y", "ENTER L K J H", "SPACE SYMBOL M N B"]
KEYS = {k: (r, b) for r, row in enumerate(ROWS) for b, k in enumerate(row.split())}
KEYS["CAPS"] = KEYS["SHIFT"]


def rom48() -> bytes:
    """The 48K Sinclair ROM, only for the dev/ scripts that compare against it: ZX48_ROM or the copy that SkoolKit installs. Never in the repo."""
    if os.environ.get("ZX48_ROM"):
        return Path(os.environ["ZX48_ROM"]).read_bytes()
    try:
        import skoolkit
    except ImportError:
        raise SystemExit("this script needs the 48K ROM: set ZX48_ROM to its path, or pip install skoolkit") from None
    return (Path(skoolkit.__file__).parent / "resources" / "48.rom").read_bytes()


class Cpu(C.Structure):
    _fields_ = [(n, C.c_uint16) for n in "pc sp ix iy wz".split()] + [(n, C.c_uint8) for n in
                "a f b c d e h l a2 f2 b2 c2 d2 e2 h2 l2 i r r7 im iff1 iff2 halted ei_wait".split()]


def harness_path() -> Path:
    return HERE.parent / "build" / os.environ.get("NX_DLL", LIB_NAME)


REASONS = {1: "pc", 2: "write", 3: "read", 4: "port", 5: "halt_di", 6: "warning", 9: "zone"}
ZONES = {0: "none", 1: "game", 2: "port", 3: "table"}


@dataclass
class Stop:
    """Why and where Core.run_until() stopped: pc is the instruction that did it (for reason "pc", the next one to run); addr is the
    address, the port or the register of the warning; value, the value written (-1 for an IN)."""
    reason: str
    pc: int
    addr: int
    value: int
    frame: int
    t: int


class Core:
    def __init__(self, rom: bytes | None = None):
        self.d = d = C.CDLL(str(harness_path()))
        for n in ("nx_pixels", "nx_audio", "nx_state", "t_rom_exec", "t_rom_read", "t_nr", "t_mmu", "t_ram", "t_palettes", "t_sprites",
                  "t_patterns", "t_copper", "t_clips", "t_palette_writers", "t_page_reads"):
            getattr(d, n).restype = C.c_void_p
        d.t_image_crc.restype = d.t_state_size.restype = d.nx_state_size.restype = d.t_int_count.restype = C.c_uint32
        d.t_warnings.restype = C.c_char_p
        d.t_cpu.restype = C.POINTER(Cpu)
        d.nx_fps.restype = C.c_double
        d.t_peek.restype = d.t_phys.restype = C.c_uint8
        d.nx_reset()
        if rom:
            d.nx_set_rom(rom)
        self.cpu = d.t_cpu().contents
        self.sound = bytearray()
        self.frame = 0

    def load(self, path) -> None:
        data = Path(path).read_bytes()
        self.d.t_clear()
        e = self.d.nx_load(data, len(data))
        if e:
            raise SystemExit(f"{path}: cannot load it ({e})")

    def warnings(self) -> list[tuple]:
        """What the game asked for and the core cannot do: (what, register, value, times, PC, frame)."""
        return [(w, *map(int, rest)) for w, *rest in (x.split("|") for x in self.d.t_warnings().decode().splitlines())]

    def unload(self) -> None:
        """Unloads the library (so the copy of it can be deleted)."""
        if sys.platform == "win32":
            k = C.windll.kernel32
            k.FreeLibrary.argtypes = [C.c_void_p]
            k.FreeLibrary(self.d._handle)
        else:
            C.CDLL(None).dlclose(C.c_void_p(self.d._handle))
        self.cpu = self.d = None

    def set_palette(self, palette: int, index: int, value: int) -> None:
        """Sets a 9-bit colour (RRRGGGBBB) in one of the 8 palettes."""
        self.d.t_set_palette(palette, index, value)

    def keys(self, text: str = "") -> None:
        """Holds these keys down from now on, joined by + ("P+SPACE"); no keys releases them all."""
        self.d.nx_keys_clear()
        for k in filter(None, text.split("+")):
            self.d.nx_key(*KEYS[k.upper()], 1)

    def set_input(self, state: bytes) -> None:
        """Sets the 8 keyboard rows and the Kempston joystick at once, as a Track keeps them (see Track)."""
        self.d.nx_keys_clear()
        for row in range(8):
            for bit in range(5):
                if state[row] >> bit & 1:
                    self.d.nx_key(row, bit, 1)
        self.d.nx_joy(state[8])

    def play_track(self, track: "Track", frames: int | None = None, sound: bool = False, each=None) -> None:
        """Runs the track from where it is (self.frame is the track frame), like the player does: the input of each frame, then the
        frame. Stops at the end of the track or after `frames`; each(core) is called after every frame. Load the .nex first."""
        end = len(track.frames) if frames is None else min(len(track.frames), self.frame + frames)
        while self.frame < end:
            self.set_input(track.frames[self.frame])
            self.run(1, sound)
            if each:
                each(self)

    def fps(self) -> float:
        """Frames per second of the machine as the game set it up (50 Hz or 60 Hz timing)."""
        return self.d.nx_fps()

    def run(self, frames: int = 1, sound: bool = False) -> None:
        """Runs whole frames; with sound, appends the samples to self.sound."""
        for _ in range(frames):
            self.d.nx_frame()
            self.frame += 1
            if sound:
                self.sound += C.string_at(self.d.nx_audio(), self.d.nx_audio_count() * 4)

    def pixels(self) -> bytes:
        """The last picture, 320 x 256 RGBA."""
        return C.string_at(self.d.nx_pixels(), W * H * 4)

    def png(self, path) -> None:
        save_png(path, self.pixels())

    # --- debugging (all of it runs in C; see docs/development.md) ---
    def mode(self, draw: bool = True, sound: bool = True) -> None:
        """Without drawing or sound it runs many times faster and the game evolves the same; it applies from the next frame."""
        self.d.t_mode(int(draw), int(sound))

    def run_until(self, frames: int) -> Stop | None:
        """Runs until `frames` frames end or something armed fires (None: they ended). It can stop in the middle of a frame;
        the next call goes on from there, and that frame counts when it ends."""
        m = self.d.t_run(frames)
        self.frame += self.d.t_frames_done()
        if not m:
            return None
        r = (C.c_int * 6)()
        self.d.t_stop_info(r)
        return Stop(REASONS[r[0]], r[1], r[2], r[3], r[4], r[5])

    def mid_frame(self) -> bool:
        """True if it is stopped in the middle of a frame."""
        return bool(self.d.t_mid_frame())

    def break_pc(self, addr: int, page: int | None = None, on: bool = True) -> None:
        """Stop before running the instruction at `addr` (only if 8K page `page` is mapped there, when given)."""
        self.d.t_break_pc(addr, -1 if page is None else page, int(on))

    def watch(self, addr: int, write: bool = True, on: bool = True) -> None:
        """Stop after the instruction that writes (or reads, also as code) the byte at `addr`."""
        (self.d.t_watch_write if write else self.d.t_watch_read)(addr, int(on))

    def watch_port(self, port: int, mask: int = 0xFFFF, direction: int = 3) -> None:
        """Stop after an IN (direction 1), an OUT (2) or both (3) to a port that matches `port` under `mask`; 0 removes it."""
        self.d.t_watch_port(port, mask, direction)

    def stop_on_halt_di(self, on: bool = True) -> None:
        """Stop on a HALT with interrupts off (once, until the CPU leaves it)."""
        self.d.t_halt_di(int(on))

    def stop_on_warning(self, on: bool = True) -> None:
        """Stop when the core meets something it does not support (a new line in warnings())."""
        self.d.t_stop_on_warning(int(on))

    def clear_breaks(self) -> None:
        """Removes every breakpoint and watch."""
        self.d.t_clear_breaks()

    def peek(self, addr: int, n: int = 1) -> bytes:
        """Reads as the CPU would, with what is mapped now (without firing the watches)."""
        return bytes(self.d.t_peek((addr + i) & 0xFFFF) for i in range(n))

    def phys(self, page: int, offset: int, n: int = 1) -> bytes:
        """RAM by 8K page, whatever is mapped; `offset` can go past the page (the pages are consecutive)."""
        return C.string_at(self.d.nx_state() + self.ram_offset() + page * 8192 + offset, n)

    def pages(self) -> list[int]:
        """The 8K page mapped in each of the 8 slots (255 = ROM)."""
        return list(C.string_at(self.d.t_mmu(), 8))

    def ram_offset(self) -> int:
        """Where the 224 RAM pages start inside a state from save_state()."""
        return self.d.nx_state_size() - 224 * 8192

    def poke(self, addr: int, data: bytes | int) -> None:
        """Writes as the CPU would (without firing the watches)."""
        for i, v in enumerate(bytes([data]) if isinstance(data, int) else data):
            self.d.t_poke((addr + i) & 0xFFFF, v)

    def poke_phys(self, page: int, offset: int, data: bytes | int) -> None:
        for i, v in enumerate(bytes([data]) if isinstance(data, int) else data):
            self.d.t_poke_phys(page + (offset + i) // 8192, (offset + i) & 8191, v)

    def registers(self, **changes) -> dict:
        """The CPU registers as a dict; with arguments (pc=0x8000, a=1...) it changes them first."""
        for k, v in changes.items():
            setattr(self.cpu, k, v)
        return {k: getattr(self.cpu, k) for k, _ in Cpu._fields_}

    def save_state(self) -> bytes:
        """The whole state, also in the middle of a frame (image and sound of the current frame included)."""
        b = C.create_string_buffer(self.d.t_state_size())
        self.d.t_save(b)
        return b.raw

    def load_state(self, data: bytes) -> None:
        if len(data) != self.d.t_state_size():
            raise ValueError("state of another core build")
        self.d.t_load(data)

    def image_crc(self) -> int:
        """CRC-32 of the last image: to compare pictures without writing PNG."""
        return self.d.t_image_crc()

    # --- more debugging: history, conditional breakpoints, the Next state (docs/development.md) ---
    def record_history(self, on: bool = True) -> None:
        """Records the last 65536 instructions (PC and the 8K page in its slot) and the interrupt entries; loading a state clears it.
        Off, it costs nothing."""
        self.d.t_history(int(on))

    def history(self, n: int = 64) -> list[tuple[int, int, bool, int]]:
        """The last `n` entries, oldest first: (pc, page, interrupt, frame). For an interrupt, pc is the interrupted instruction."""
        b = C.create_string_buffer(8 * n)
        k = self.d.t_history_read(b, n)
        return [(pc, page, bool(kind), f) for pc, page, kind, f in struct.iter_unpack("<HBBI", b.raw[:8 * k])]

    REGISTERS = {r: i for i, r in enumerate("a f b c d e h l bc de hl sp ix iy byte word".split())}
    OPERATORS = {"=": 0, "==": 0, "!=": 1, "<": 2, ">": 3, "<=": 4, ">=": 5, "&": 6}

    def break_if(self, addr: int, what: str | None = None, op: str = "=", value: int = 0, mem: int = 0, times: int = 1,
                 page: int | None = None) -> None:
        """A PC breakpoint that stops only when the condition holds for the `times`-th time. `what`: a register (a, f, b, c, d, e, h,
        l, bc, de, hl, sp, ix, iy), "byte" or "word" at `mem`, or None to just count passes. `op`: = != < > <= >= or & (bits in common)."""
        w = -1 if what is None else self.REGISTERS[what.lower()]
        if not self.d.t_break_if(addr, -1 if page is None else page, w, self.OPERATORS[op], mem, value, times):
            raise ValueError("too many conditional breakpoints (32)")

    def ram(self) -> bytes:
        """All the RAM, 224 pages of 8K, in one copy."""
        return C.string_at(self.d.t_ram(), 224 * 8192)

    def palettes(self) -> list[list[int]]:
        """The 8 palettes of 256 colours: ULA, Layer 2, sprites, tilemap (first set), then the same for the second set.
        Each colour is RRRGGGBBB in bits 8-0; bit 15 is the Layer 2 priority."""
        v = struct.unpack("<2048H", C.string_at(self.d.t_palettes(), 4096))
        return [list(v[i * 256:(i + 1) * 256]) for i in range(8)]

    def sprites(self) -> bytes:
        """128 sprites x 5 attribute bytes."""
        return C.string_at(self.d.t_sprites(), 640)

    def patterns(self) -> bytes:
        """The 16K of sprite patterns."""
        return C.string_at(self.d.t_patterns(), 16384)

    def copper(self) -> bytes:
        """The 1024 copper instructions, two bytes each, high byte first."""
        return C.string_at(self.d.t_copper(), 2048)

    def clip_windows(self) -> bytes:
        """Clip windows (x1, x2, y1, y2) of Layer 2, sprites, ULA and tilemap."""
        return C.string_at(self.d.t_clips(), 16)

    def misc(self) -> dict:
        """The copper state (mode, write index, PC), ports $123B, $7FFD, $1FFD and $FE, lines and cycles per line, frame, CPU multiplier."""
        r = (C.c_int * 11)()
        self.d.t_misc(r)
        return dict(zip("copper_mode copper_write copper_pc l2port p7ffd p1ffd border lines line_cycles frame cpu_mult".split(), r))

    # --- guards: who writes where it should not, who writes each palette entry ---
    def zones(self, classes: bytes) -> None:
        """One class per physical byte (224 x 8192): 0 not watched, 1 game code, 2 port code, 3 fixed table. With watch_zones(),
        the run stops (reason "zone") on a write to game code from port code or by the stack, to port code from the game or by the
        stack, or to a fixed table at all. Self-modifying code (the game on its code, the port on its own) does not stop."""
        if len(classes) != 224 * 8192:
            raise ValueError("zones: 224 x 8192 bytes")
        self.d.t_zones(classes)

    def set_zone(self, page: int, offset: int, n: int, zone: int = 0) -> None:
        """Change the class of n bytes of an 8K page (0 to stop watching them, e.g. after reporting a write)."""
        self.d.t_set_zone(page, offset, n, zone)

    def watch_zones(self, on: bool = True) -> None:
        self.d.t_watch_zones(int(on))

    def zone_info(self) -> dict:
        """About the last "zone" stop: the page and offset written, its class, the writer's class, whether it was the stack."""
        r = (C.c_int * 7)()
        self.d.t_zone_info(r)
        return {"page": r[0], "offset": r[1], "zone": ZONES[r[2]], "writer": ZONES[r[3]], "stack": bool(r[4]), "sp": r[5],
                "pc_page": r[6]}

    def nmi(self, every: int = 4) -> None:
        """Leave what the NextZXOS NMI menu leaves on return (measured in JNext): DI (IFF1 = IFF2 = 0) and the Next interrupt
        controller giving the IM 2 interrupt (NR $C0 bit 0) only every `every` frames, 255 none, until NR $C0 is written again;
        0, only the DI. The ULA pulse (NR $C0 bit 0 = 0) is not touched."""
        self.d.t_nmi(int(every))

    def interrupts(self) -> int:
        """Interrupts the CPU has taken so far (a running count: subtract two readings)."""
        return self.d.t_int_count()

    def record_page_reads(self, on: bool = True) -> None:
        """Mark each 8K RAM page read from now on, as data or as code, through the MMU (clears what was marked). Reads through the
        Layer 2 window (port $123B) are not marked. Like the watches, only while run_until() runs."""
        self.d.t_page_reads_on(int(on))

    def page_reads(self) -> list[int]:
        """The RAM pages read since record_page_reads()."""
        return [i for i, b in enumerate(C.string_at(self.d.t_page_reads(), 224)) if b]

    def record_palette_writers(self, on: bool = True) -> None:
        """Record who writes each palette entry (clears what was recorded)."""
        self.d.t_palette_writers_on(int(on))

    def palette_writers(self) -> dict[tuple[int, int], list[tuple[int, int, int, int]]]:
        """(palette 0-7, entry) -> up to 4 writers (pc, page, word on top of the stack, times): the word is the probable return
        address of the CALL, to tell apart callers of a shared routine."""
        raw, out = C.string_at(self.d.t_palette_writers(), 8 * 256 * 4 * 8), {}
        for i, (pc, ret, page, used, times) in enumerate(struct.iter_unpack("<HHBBH", raw)):
            if used:
                out.setdefault((i // 1024, i // 4 % 256), []).append((pc, page, ret, times))
        return out

    def layers(self, mask: int = 15) -> None:
        """Layers drawn from now on: 1 ULA, 2 Layer 2, 4 sprites, 8 tilemap (15, all). The picture is made as the frame runs."""
        self.d.t_layers(mask)


TRACK_MAGIC = b"NXED-TRACK-1".ljust(16, b"\0")
NO_INPUT = bytes(9)


@dataclass
class Track:
    """A recorded game: the input of every frame from the moment the .nex is loaded, which replays exactly the same game, because the
    core is deterministic. Each frame is 9 bytes: the 8 keyboard rows (as in ROWS; bit set = key down, bits 0-4) and the Kempston
    joystick (1 right, 2 left, 4 down, 8 up, 16 fire). The player records them (.nxr) and plays them back.

    File: "NXED-TRACK-1" padded to 16 bytes; then, little endian, u32 CRC-32 of the .nex, u32 CRC-32 of the ROM, u32 frames, u32 runs;
    then the runs, 11 bytes each: u16 frames (1-65535) and the 9 bytes of input they keep."""
    nex_crc: int
    rom_crc: int
    frames: list

    @classmethod
    def new(cls, nex: bytes, rom: bytes) -> "Track":
        return cls(zlib.crc32(nex), zlib.crc32(rom), [])

    def save(self, path) -> None:
        runs = []
        for f in self.frames:
            f = bytes(f)
            if len(f) != 9:
                raise ValueError("a track frame is 9 bytes")
            if runs and runs[-1][1] == f and runs[-1][0] < 65535:
                runs[-1][0] += 1
            else:
                runs.append([1, f])
        body = b"".join(struct.pack("<H", n) + f for n, f in runs)
        Path(path).write_bytes(TRACK_MAGIC + struct.pack("<IIII", self.nex_crc, self.rom_crc, len(self.frames), len(runs)) + body)

    @classmethod
    def load(cls, path) -> "Track":
        data = Path(path).read_bytes()
        if data[:16] != TRACK_MAGIC or len(data) < 32:
            raise ValueError(f"{path}: not an NXED track")
        nex_crc, rom_crc, total, n = struct.unpack_from("<IIII", data, 16)
        frames, at = [], 32
        for _ in range(n):
            k = struct.unpack_from("<H", data, at)[0]
            frames += [data[at + 2:at + 11]] * k
            at += 11
        if len(frames) != total:
            raise ValueError(f"{path}: damaged track ({len(frames)} frames, the header says {total})")
        return cls(nex_crc, rom_crc, frames)

    def check(self, nex: bytes, rom: bytes) -> None:
        """Raises ValueError if the track was recorded with another .nex or another ROM: it would not replay the same game."""
        if zlib.crc32(nex) != self.nex_crc:
            raise ValueError("the track was recorded with another version of the game")
        if zlib.crc32(rom) != self.rom_crc:
            raise ValueError("the track was recorded with another ROM")


def save_png(path, rgba: bytes, w: int = W, h: int = H) -> None:
    """Writes RGBA pixels (as pixels() gives them) to a PNG, with no other library."""
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
