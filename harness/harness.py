"""The core from Python, for check.py and the dev/ scripts (build/harness.dll, .so or .dylib: `python build.py harness`).

El nucleo desde Python. NX_DLL cambia el nombre del fichero (dev/rom_compare.py usa dos copias: el estado es global).
"""
import ctypes as C
import os
import struct
from dataclasses import dataclass
import sys
import zlib
from pathlib import Path

AQUI = Path(__file__).resolve().parent
NOMBRE = {"win32": "harness.dll", "darwin": "harness.dylib"}.get(sys.platform, "harness.so")
W, H = 320, 256
FILAS = ["SHIFT Z X C V", "A S D F G", "Q W E R T", "1 2 3 4 5", "0 9 8 7 6", "P O I U Y", "ENTER L K J H", "SPACE SYMBOL M N B"]
TECLAS = {k: (f, b) for f, fila in enumerate(FILAS) for b, k in enumerate(fila.split())}
TECLAS["CAPS"] = TECLAS["SHIFT"]


def rom48() -> bytes:
    """The 48K Sinclair ROM, only for the dev/ scripts that compare against it: ZX48_ROM or the copy that SkoolKit installs. Never in the repo."""
    import os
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


def ruta_harness() -> Path:
    return AQUI.parent / "build" / os.environ.get("NX_DLL", NOMBRE)


MOTIVOS = {1: "pc", 2: "escritura", 3: "lectura", 4: "puerto", 5: "halt_di", 6: "aviso", 9: "zona"}
ZONAS = {0: "nada", 1: "juego", 2: "port", 3: "tabla"}


@dataclass
class Parada:
    """Why and where Nucleo.hasta() stopped: pc is the instruction that did it (for motivo "pc", the next one to run); dir is the
    address, the port or the register of the warning; valor, the value written (-1 for an IN)."""
    motivo: str
    pc: int
    dir: int
    valor: int
    fotograma: int
    t: int


class Nucleo:
    def __init__(self, rom: bytes | None = None):
        self.d = d = C.CDLL(str(ruta_harness()))
        for n in ("nx_pixels", "nx_audio", "nx_state", "t_rom_exec", "t_rom_read", "t_nr", "t_mmu", "t_ram", "t_paletas", "t_sprites", "t_patrones", "t_copper", "t_recortes", "t_paleta_quienes"):
            getattr(d, n).restype = C.c_void_p
        d.t_huella.restype = d.t_estado_tam.restype = d.nx_state_size.restype = C.c_uint32
        d.t_avisos.restype = C.c_char_p
        d.t_cpu.restype = C.POINTER(Cpu)
        d.t_peek.restype = d.t_phys.restype = C.c_uint8
        d.nx_reset()
        if rom:
            d.nx_set_rom(rom)
        self.cpu = d.t_cpu().contents
        self.sonido = bytearray()
        self.n = 0

    def carga(self, path) -> None:
        data = Path(path).read_bytes()
        self.d.t_limpia()
        e = self.d.nx_load(data, len(data))
        if e:
            raise SystemExit(f"{path}: cannot load it ({e})")

    def avisos(self) -> list[tuple]:
        """What the game asked for and the core cannot do: (what, register, value, times, PC, frame)."""
        return [(q, *map(int, resto)) for q, *resto in (x.split("|") for x in self.d.t_avisos().decode().splitlines())]

    def suelta(self) -> None:
        """Unloads the library (so the copy of it can be deleted)."""
        if sys.platform == "win32":
            k = C.windll.kernel32
            k.FreeLibrary.argtypes = [C.c_void_p]
            k.FreeLibrary(self.d._handle)
        else:
            C.CDLL(None).dlclose(C.c_void_p(self.d._handle))
        self.cpu = self.d = None

    def paleta(self, paleta: int, indice: int, valor: int) -> None:
        """Sets a 9-bit colour (RRRGGGBBB) in one of the 8 palettes."""
        self.d.t_pal(paleta, indice, valor)

    def teclas(self, texto: str = "") -> None:
        self.d.nx_keys_clear()
        for k in filter(None, texto.split("+")):
            self.d.nx_key(*TECLAS[k.upper()], 1)

    def corre(self, n: int = 1, sonido: bool = False) -> None:
        for _ in range(n):
            self.d.nx_frame()
            self.n += 1
            if sonido:
                self.sonido += C.string_at(self.d.nx_audio(), self.d.nx_audio_count() * 4)

    def pixeles(self) -> bytes:
        return C.string_at(self.d.nx_pixels(), W * H * 4)

    def png(self, path, escala: int = 1) -> None:
        guarda_png(path, self.pixeles())

    # --- debugging (all of it runs in C; see docs/development.md) ---
    def modo(self, dibuja: bool = True, suena: bool = True) -> None:
        """Without drawing or sound it runs many times faster and the game evolves the same; it applies from the next frame."""
        self.d.t_modo(int(dibuja), int(suena))

    def hasta(self, fotogramas: int) -> Parada | None:
        """Runs until `fotogramas` frames end or something armed fires (None: they ended). It can stop in the middle of a frame;
        the next call goes on from there, and that frame counts when it ends."""
        m = self.d.t_corre(fotogramas)
        self.n += self.d.t_hechos()
        if not m:
            return None
        r = (C.c_int * 6)()
        self.d.t_motivo(r)
        return Parada(MOTIVOS[r[0]], r[1], r[2], r[3], r[4], r[5])

    def dentro(self) -> bool:
        """True if it is stopped in the middle of a frame."""
        return bool(self.d.t_dentro())

    def bp_pc(self, dir: int, pagina: int | None = None, on: bool = True) -> None:
        """Stop before running the instruction at `dir` (only if 8K page `pagina` is mapped there, when given)."""
        self.d.t_pc(dir, -1 if pagina is None else pagina, int(on))

    def vigila(self, dir: int, escribe: bool = True, on: bool = True) -> None:
        """Stop after the instruction that writes (or reads, also as code) the byte at `dir`."""
        (self.d.t_escribe if escribe else self.d.t_lee_bp)(dir, int(on))

    def puerto(self, p: int, mascara: int = 0xFFFF, dir: int = 3) -> None:
        """Stop after an IN (dir 1), an OUT (2) or both (3) to a port that matches `p` under `mascara`; dir 0 removes it."""
        self.d.t_puerto(p, mascara, dir)

    def para_en_halt_di(self, on: bool = True) -> None:
        self.d.t_halt_di(int(on))

    def para_en_aviso(self, on: bool = True) -> None:
        """Stop when the core meets something it does not support (a new line in avisos())."""
        self.d.t_para_aviso(int(on))

    def sin_ganchos(self) -> None:
        """Removes every breakpoint and watch."""
        self.d.t_sin_ganchos()

    def peek(self, dir: int, n: int = 1) -> bytes:
        return bytes(self.d.t_peek((dir + i) & 0xFFFF) for i in range(n))

    def phys(self, pagina: int, dir: int, n: int = 1) -> bytes:
        """RAM by 8K page, whatever is mapped; `dir` can go past the page (the pages are consecutive)."""
        return C.string_at(self.d.nx_state() + self.ram_offset() + pagina * 8192 + dir, n)

    def paginas(self) -> list[int]:
        """The 8K page mapped in each of the 8 slots (255 = ROM)."""
        return list(C.string_at(self.d.t_mmu(), 8))

    def ram_offset(self) -> int:
        """Where the 224 RAM pages start inside a state from guarda()."""
        return self.d.nx_state_size() - 224 * 8192

    def poke(self, dir: int, datos: bytes | int) -> None:
        """Writes as the CPU would (without firing the watches)."""
        for i, v in enumerate(bytes([datos]) if isinstance(datos, int) else datos):
            self.d.t_poke((dir + i) & 0xFFFF, v)

    def poke_phys(self, pagina: int, dir: int, datos: bytes | int) -> None:
        for i, v in enumerate(bytes([datos]) if isinstance(datos, int) else datos):
            self.d.t_poke_phys(pagina + (dir + i) // 8192, (dir + i) & 8191, v)

    def registros(self, **cambios) -> dict:
        """The CPU registers as a dict; with arguments (pc=0x8000, a=1...) it changes them first."""
        for k, v in cambios.items():
            setattr(self.cpu, k, v)
        return {k: getattr(self.cpu, k) for k, _ in Cpu._fields_}

    def guarda(self) -> bytes:
        """The whole state, also in the middle of a frame (image and sound of the current frame included)."""
        b = C.create_string_buffer(self.d.t_estado_tam())
        self.d.t_guarda(b)
        return b.raw

    def carga_estado(self, datos: bytes) -> None:
        if len(datos) != self.d.t_estado_tam():
            raise ValueError("state of another core build")
        self.d.t_carga(datos)

    def huella(self) -> int:
        """CRC-32 of the last image: to compare pictures without writing PNG."""
        return self.d.t_huella()

    # --- more debugging: history, conditional breakpoints, the Next state (docs/development.md) ---
    def historia(self, on: bool = True) -> None:
        """Records the last 65536 instructions (PC and the 8K page in its slot) and the interrupt entries; loading a state clears it.
        Off, it costs nothing."""
        self.d.t_historia(int(on))

    def historial(self, n: int = 64) -> list[tuple[int, int, bool, int]]:
        """The last `n` entries, oldest first: (pc, page, interrupt, frame). For an interrupt, pc is the interrupted instruction."""
        b = C.create_string_buffer(8 * n)
        k = self.d.t_historia_lee(b, n)
        return [(pc, pag, bool(tipo), f) for pc, pag, tipo, f in struct.iter_unpack("<HBBI", b.raw[:8 * k])]

    REGISTROS = {r: i for i, r in enumerate("a f b c d e h l bc de hl sp ix iy byte word".split())}
    OPERADORES = {"=": 0, "==": 0, "!=": 1, "<": 2, ">": 3, "<=": 4, ">=": 5, "&": 6}

    def bp_si(self, dir: int, que: str | None = None, op: str = "=", valor: int = 0, mem: int = 0, veces: int = 1,
              pagina: int | None = None) -> None:
        """A PC breakpoint that stops only when the condition holds for the `veces`-th time. `que`: a register (a, f, b, c, d, e, h, l,
        bc, de, hl, sp, ix, iy), "byte" or "word" at `mem`, or None to just count passes. `op`: = != < > <= >= or & (bits in common)."""
        q = -1 if que is None else self.REGISTROS[que.lower()]
        if not self.d.t_pc_cond(dir, -1 if pagina is None else pagina, q, self.OPERADORES[op], mem, valor, veces):
            raise ValueError("too many conditional breakpoints (32)")

    def ram(self) -> bytes:
        """All the RAM, 224 pages of 8K, in one copy."""
        return C.string_at(self.d.t_ram(), 224 * 8192)

    def paletas(self) -> list[list[int]]:
        """The 8 palettes of 256 colours: ULA, Layer 2, sprites, tilemap (first set), then the same for the second set.
        Each colour is RRRGGGBBB in bits 8-0; bit 15 is the Layer 2 priority."""
        v = struct.unpack("<2048H", C.string_at(self.d.t_paletas(), 4096))
        return [list(v[i * 256:(i + 1) * 256]) for i in range(8)]

    def sprites(self) -> bytes:
        """128 sprites x 5 attribute bytes."""
        return C.string_at(self.d.t_sprites(), 640)

    def patrones(self) -> bytes:
        """The 16K of sprite patterns."""
        return C.string_at(self.d.t_patrones(), 16384)

    def copper(self) -> bytes:
        """The 1024 copper instructions, two bytes each, high byte first."""
        return C.string_at(self.d.t_copper(), 2048)

    def recortes(self) -> bytes:
        """Clip windows (x1, x2, y1, y2) of Layer 2, sprites, ULA and tilemap."""
        return C.string_at(self.d.t_recortes(), 16)

    def varios(self) -> dict:
        r = (C.c_int * 11)()
        self.d.t_varios(r)
        return dict(zip("cop_modo cop_escribe cop_pc l2port p7ffd p1ffd borde lineas ciclos_linea fotograma mult".split(), r))

    # --- guards: who writes where it should not, who writes each palette entry ---
    def zonas(self, clases: bytes) -> None:
        """One class per physical byte (224 x 8192): 0 not watched, 1 game code, 2 port code, 3 fixed table. With vigila_zonas(),
        the run stops (motivo "zona") on a write to game code from port code or by the stack, to port code from the game or by the
        stack, or to a fixed table at all. Self-modifying code (the game on its code, the port on its own) does not stop."""
        if len(clases) != 224 * 8192:
            raise ValueError("zonas: 224 x 8192 bytes")
        self.d.t_zonas(clases)

    def zona_pon(self, pagina: int, desde: int, n: int, clase: int = 0) -> None:
        """Change the class of n bytes of an 8K page (0 to stop watching them, e.g. after reporting a write)."""
        self.d.t_zona_pon(pagina, desde, n, clase)

    def vigila_zonas(self, on: bool = True) -> None:
        self.d.t_vigila_zonas(int(on))

    def zona_info(self) -> dict:
        """About the last "zona" stop: the page and offset written, its class, the writer's class, whether it was the stack."""
        r = (C.c_int * 7)()
        self.d.t_zona_info(r)
        return {"pagina": r[0], "desde": r[1], "clase": ZONAS[r[2]], "quien": ZONAS[r[3]], "pila": bool(r[4]), "sp": r[5],
                "pagina_pc": r[6]}

    def paleta_quien(self, on: bool = True) -> None:
        """Record who writes each palette entry (clears what was recorded)."""
        self.d.t_paleta_quien(int(on))

    def paleta_quienes(self) -> dict[tuple[int, int], list[tuple[int, int, int, int]]]:
        """(palette 0-7, entry) -> up to 4 writers (pc, page, word on top of the stack, times): the word is the probable return
        address of the CALL, to tell apart callers of a shared routine."""
        raw, out = C.string_at(self.d.t_paleta_quienes(), 8 * 256 * 4 * 8), {}
        for i, (pc, ret, pag, usado, veces) in enumerate(struct.iter_unpack("<HHBBH", raw)):
            if usado:
                out.setdefault((i // 1024, i // 4 % 256), []).append((pc, pag, ret, veces))
        return out

    def capas(self, m: int = 15) -> None:
        """Layers drawn from now on: 1 ULA, 2 Layer 2, 4 sprites, 8 tilemap (15, all). The picture is made as the frame runs."""
        self.d.t_capas(m)


def guarda_png(path, rgba: bytes, w: int = W, h: int = H) -> None:
    """Writes RGBA pixels (as pixeles() gives them) to a PNG, with no other library."""
    filas = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    trozo = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + trozo(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + trozo(b"IDAT", zlib.compress(filas)) + trozo(b"IEND", b""))
