"""The core from Python, for check.py and the dev/ scripts (build/harness.dll, .so or .dylib: `python build.py harness`).

El nucleo desde Python. NX_DLL cambia el nombre del fichero (dev/rom_compare.py usa dos copias: el estado es global).
"""
import ctypes as C
import os
import struct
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


class Nucleo:
    def __init__(self, rom: bytes | None = None):
        self.d = d = C.CDLL(str(ruta_harness()))
        for n in ("nx_pixels", "nx_audio", "nx_state", "t_rom_exec", "t_rom_read", "t_nr"):
            getattr(d, n).restype = C.c_void_p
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
        """Lo que ha pedido el juego y el nucleo no sabe hacer: (que, registro, valor, veces, PC, fotograma)."""
        return [(q, *map(int, resto)) for q, *resto in (x.split("|") for x in self.d.t_avisos().decode().splitlines())]

    def suelta(self) -> None:
        """Cierra la biblioteca (para poder borrar la copia)."""
        if sys.platform == "win32":
            k = C.windll.kernel32
            k.FreeLibrary.argtypes = [C.c_void_p]
            k.FreeLibrary(self.d._handle)
        else:
            C.CDLL(None).dlclose(C.c_void_p(self.d._handle))
        self.cpu = self.d = None

    def paleta(self, paleta: int, indice: int, valor: int) -> None:
        """Color de 9 bits (RRRGGGBBB) en una de las 8 paletas."""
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


def guarda_png(path, rgba: bytes, w: int = W, h: int = H) -> None:
    filas = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    trozo = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + trozo(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + trozo(b"IDAT", zlib.compress(filas)) + trozo(b"IEND", b""))
