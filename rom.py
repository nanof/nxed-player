"""The player's own 16K ROM: the routines in rom.asm plus a font drawn for it. Nothing in it comes from the Sinclair ROM.

    python rom.py            # builds build/rom.bin and prints the font

Many games only read the font ($3D00) or nothing at all. Others call ROM services: `python dev/rom_usage.py` tells which ones, and ENTRADAS
lists the ones written here. A game that calls any other address gets lost, and check.py reports it.
"""
import os
import random
import shutil
import subprocess
import tempfile
from functools import lru_cache
from pathlib import Path

AQUI = Path(__file__).resolve().parent
BIN = AQUI / "build" / "rom.bin"


class SinEnsamblador(Exception):
    pass


def sjasmplus() -> str | None:
    return os.environ.get("SJASMPLUS") or shutil.which("sjasmplus")

ENTRADAS = {0x0010: "PRINT-A", 0x0038: "interrupcion", 0x028E: "KEY-SCAN", 0x03B5: "BEEPER", 0x03F8: "BEEP", 0x0D6B: "CLS", 0x0E44: "CL-LINE", 0x15F2: "PRINT-A-2", 0x1601: "CHAN-OPEN", 0x203C: "PR-STRING",
            0x229B: "BORDER", 0x22B0: "PIXEL-ADD+6", 0x2D2B: "STACK-BC", 0x30A9: "HL-HL*DE", 0x3828: "RET (ghosts-n-goblins)"}
CODIGO, FIN_RUTINAS = 0x0400, 0x0D6B      # donde rom.asm tiene el codigo
FIN_CODIGO = 0x386E         # desde aqui hasta las letras, $FF: hay juegos que ponen ahi la tabla de IM 2

# 7 filas por letra (la de arriba va vacia), en hexadecimal. Trazo de un pixel: ghosts-n-goblins las engorda el mismo
LETRAS = """
20 00000000000000  21 08080808080008  22 24240000000000  23 24247E247E2424  24 083E483C0A7C08  25 62640408102646  26 304848304A443A
27 08081000000000  28 04081010100804  29 20100808081020  2A 00082A1C2A0800  2B 0008083E080800  2C 00000000080810  2D 0000003E000000
2E 00000000001818  2F 02040408101020  30 3C42465A62423C  31 0818280808083E  32 3C42020C30407E  33 3C42021C02423C  34 040C14247E0404
35 7E407C0202423C  36 1C20407C42423C  37 7E020408101010  38 3C42423C42423C  39 3C42423E020438  3A 00181800181800  3B 00181800180810
3C 04081020100804  3D 00003E003E0000  3E 20100804081020  3F 3C42020C100010  40 3C425A565E403C  41 182442427E4242  42 7C42427C42427C
43 3E40404040403E  44 78444242424478  45 7E40407C40407E  46 7E40407C404040  47 3E40404E42423E  48 4242427E424242  49 3E08080808083E
4A 1E02020202423C  4B 42444870484442  4C 4040404040407E  4D 42665A5A424242  4E 4262524A464242  4F 3C42424242423C  50 7C42427C404040
51 3C4242424A443A  52 7C42427C484442  53 3E40403C02027C  54 7F080808080808  55 4242424242423C  56 42424242242418  57 4242425A5A6642
58 42422418244242  59 41221408080808  5A 7E02041820407E  5B 1E10101010101E  5C 20101008040402  5D 78080808080878  5E 081C2A08080808
5F 000000000000FF  60 1C22207820207E  61 00003C023E423E  62 40407C4242427C  63 00003E4040403E  64 02023E4242423E  65 00003C427E403E
66 0E103C10101010  67 003E42423E023C  68 40407C42424242  69 0800180808081C  6A 04000C04044438  6B 40404448704844  6C 1808080808081C
6D 00007649494949  6E 00007C42424242  6F 00003C4242423C  70 007C42427C4040  71 003E42423E0202  72 00005E60404040  73 00003E403C027C
74 10103C1010100E  75 0000424242423E  76 00004242242418  77 00004149494936  78 00004224182442  79 004242423E023C  7A 00007E0418207E
7B 0E10106010100E  7C 08080808080808  7D 70080806080870  7E 0000324C000000  7F 3C4299A199423C
"""


# Sir Fred saca sus numeros al azar leyendo la ROM byte a byte ($7AB8 y $6FE8), y con un relleno constante se cuelga en $6FF9. Lo libre va
# con ruido fijo; el reparto (% por cada medio byte, medido en la del Spectrum) mantiene las probabilidades con las que se hizo el juego.
ALTO = [14, 8, 12, 8, 5, 7, 3, 5, 2, 1, 2, 2, 12, 5, 7, 7]
BAJO = [9, 8, 5, 6, 4, 6, 5, 5, 7, 6, 4, 7, 5, 10, 7, 6]


def _ensambla(relleno: int) -> bytes:
    tool = sjasmplus()
    if not tool:
        raise SinEnsamblador("sjasmplus (https://github.com/z00m128/sjasmplus), in the PATH or in the SJASMPLUS environment variable")
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "todo.asm").write_text(f"""        device noslot64k
        org 0
        block ${FIN_CODIGO:X}, {relleno}
        include "{(AQUI / 'rom.asm').as_posix()}"
        savebin "rom.bin", 0, ${FIN_CODIGO:X}
""", encoding="utf-8")
        p = subprocess.run([tool, "--nologo", "--msg=war", "todo.asm"], cwd=d, capture_output=True, text=True)
        if p.returncode or not (Path(d) / "rom.bin").is_file():
            raise SystemExit("rom.asm does not assemble:\n" + p.stdout + p.stderr)
        return (Path(d) / "rom.bin").read_bytes()


def ensambla() -> bytes:
    rnd = random.Random(1982)
    r = bytearray(a if a == b else rnd.choices(range(16), ALTO)[0] << 4 | rnd.choices(range(16), BAJO)[0] for a, b in zip(_ensambla(0), _ensambla(255)))
    r += b"\xFF" * (16384 - len(r))
    t = LETRAS.split()
    for cod, filas in zip(t[::2], t[1::2]):
        o = 0x3C00 + int(cod, 16) * 8
        r[o:o + 8] = b"\0" + bytes.fromhex(filas.ljust(14, "0"))
    return bytes(r)


def construye() -> Path:
    BIN.parent.mkdir(exist_ok=True)
    BIN.write_bytes(ensambla())
    return BIN


@lru_cache
def rom() -> bytes:
    """build/rom.bin; se vuelve a ensamblar si falta o si rom.asm o rom.py son mas nuevos y hay sjasmplus."""
    viejo = not BIN.is_file() or BIN.stat().st_mtime < max((AQUI / "rom.asm").stat().st_mtime, Path(__file__).stat().st_mtime)
    if viejo and (sjasmplus() or not BIN.is_file()):
        try:
            construye()
        except SinEnsamblador as e:
            raise SystemExit(f"build/rom.bin is missing and building it needs {e}") from None
    return BIN.read_bytes()


if __name__ == "__main__":
    print(construye())
    d = BIN.read_bytes()
    for base in range(0x20, 0x80, 16):              # hoja de muestra en la consola
        for y in range(8):
            print("".join(f"{d[0x3C00 + c * 8 + y]:08b}".replace("0", " ").replace("1", "#") for c in range(base, base + 16)))
