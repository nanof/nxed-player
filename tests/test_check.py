"""check.py: what counts as a problem and what does not, and that the core reports what it does not support."""
import sys
from pathlib import Path

import pytest

RAIZ = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(RAIZ), str(RAIZ / "harness")]
import check  # noqa: E402
from harness import ruta_harness  # noqa: E402

MUEVE = list(range(400))            # 400 imagenes distintas


def test_lo_permitido_depende_del_valor():
    assert check.problemas([("escribe NextReg", 5, 0x00, 1, 0x13, 1), ("lee NextReg", 5, 0, 1, 0xF, 1), ("escribe NextReg", 0x0A, 1, 1, 0x74DE, 1)], [], MUEVE) == []
    (uno,) = check.problemas([("escribe NextReg", 5, 0x04, 1, 0x13, 1)], [], MUEVE)            # 60 Hz
    assert uno.startswith("unsupported: writes NextReg $05 = $04: 1 times")


def test_rutina_de_rom_que_falta():
    saltos = [(0x0010, 0x8000), (check.CODIGO + 5, 0x8100), (0x0E44, 0x9000)]
    assert check.problemas([], saltos, MUEVE) == ["calls a ROM routine that rom.asm does not have: $0E44, from $9000"]
    assert check.problemas([], saltos, MUEVE, rom_propia=False) == []


def test_parado_o_sin_empezar():
    assert "never gets going" in check.problemas([], [], [1] * 400)[0]
    assert "never gets going" in check.problemas([], [], MUEVE[:300] + [7] * 100)[0]           # se cuelga al final
    assert "never gets going" in check.problemas([], [], [])[0]


def test_todos_los_avisos_tienen_traduccion():
    import re
    del_nucleo = set(re.findall(r'nx_warn\("([^"]+)"', "".join(p.read_text(encoding="utf-8") for p in (RAIZ / "core").glob("*.c"))))
    assert del_nucleo and del_nucleo <= set(check.EN)


def nex(codigo: bytes) -> bytes:
    """Un .nex con `codigo` en $8000 y luego parado."""
    d = bytearray(512)
    d[:8], d[9], d[12:16], d[18 + 2] = b"NextV1.2", 1, bytes([0, 0xBF, 0, 0x80]), 1
    return bytes(d) + (codigo + b"\x18\xFE").ljust(0x4000, b"\0")


def salida(puerto: int, v: int) -> bytes:
    return bytes([0x01, puerto & 255, puerto >> 8, 0x3E, v, 0xED, 0x79])      # LD BC,puerto: LD A,v: OUT (C),A


@pytest.mark.skipif(not ruta_harness().is_file(), reason="no harness (python build.py harness)")
@pytest.mark.parametrize("codigo, aviso", [
    (bytes([0xED, 0x91, 0x15, 0x81]), ("LoRes", 0x15, 0x81)),
    (bytes([0xED, 0x91, 0x22, 0x02]), ("interrupcion de linea", 0x22, 2)),
    (bytes([0xED, 0x91, 0x68, 0x04]), ("scroll de medio pixel", 0x68, 4)),
    (bytes([0xED, 0x91, 0x05, 0x04]), ("escribe NextReg", 0x05, 4)),
    (bytes([0xED, 0x91, 0x2D, 0x80]), ("escribe NextReg", 0x2D, 0x80)),       # DAC por NextReg
    (bytes([0xED, 0x91, 0x57, 230]), ("pagina fuera de la RAM", 0x57, 230)),
    (bytes([0x3E, 1, 0xD3, 0xFF]), ("modo Timex", 0xFF, 1)),
    (bytes([0xDB, 0xE3]), ("lee puerto", 0xE3, 0)),                           # DivMMC
    (bytes([0xED, 0x00]), ("instruccion ED", 0x00, 0)),
    (salida(0x00DF, 0x80), ("escribe puerto", 0xDF, 0)),                      # DAC por puerto
    (salida(0x006B, 0xCD), ("DMA no continua", 0x6B, 0xCD)),
    (salida(0x1FFD, 0x01), ("paginacion especial de +3", 0x1FFD, 1)),
    (b"", None),
])
def test_el_nucleo_avisa(tmp_path, codigo, aviso):
    from harness import Nucleo
    (tmp_path / "x.nex").write_bytes(nex(codigo))
    n = Nucleo(b"\xC9" * 16384)
    n.carga(tmp_path / "x.nex")
    n.corre(2)
    assert [a[:3] for a in n.avisos()] == ([aviso] if aviso else [])
