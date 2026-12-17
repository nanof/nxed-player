"""The debugging side of the harness (Nucleo.hasta, breakpoints, watches, state in the middle of a frame), on the demo.

Lo que se usa para depurar un juego en el nucleo, probado con example/demo.asm: necesita el arnes (python build.py harness) y sjasmplus.
"""
import ctypes as C
import random
import subprocess
import sys
from pathlib import Path

import pytest

RAIZ = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(RAIZ), str(RAIZ / "harness")]
import rom  # noqa: E402
from harness import Nucleo, ruta_harness  # noqa: E402

pytestmark = pytest.mark.skipif(not (ruta_harness().is_file() and rom.sjasmplus()), reason="needs the harness (python build.py harness) and sjasmplus")


@pytest.fixture(scope="module")
def demo(tmp_path_factory):
    """(.nex, simbolos) de la demo."""
    d = tmp_path_factory.mktemp("demo")
    subprocess.run([rom.sjasmplus(), "--nologo", "--msg=war", "--sym=demo.sym", str(RAIZ / "example" / "demo.asm")], cwd=d, check=True)
    sim = {}
    for linea in (d / "demo.sym").read_text().splitlines():
        nombre, _, valor = linea.partition(": EQU ")
        if valor:
            sim[nombre] = int(valor, 16)
    return d / "demo.nex", sim


def nuevo(nex, teclas: str = "") -> Nucleo:
    n = Nucleo(rom.rom())
    n.carga(nex)
    n.sin_ganchos()
    n.modo(True, True)
    n.teclas(teclas)
    return n


def ram(n: Nucleo) -> bytes:
    return C.string_at(n.d.nx_state() + n.ram_offset(), 224 * 8192)


def test_breakpoint_de_pc(demo):
    nex, s = demo
    n = nuevo(nex)
    n.bp_pc(s["mueve"])
    p = n.hasta(100)
    assert p and p.motivo == "pc" and p.pc == s["mueve"] == n.cpu.pc
    q = n.hasta(100)                                    # sigue: la vuelta siguiente del bucle, un fotograma despues
    assert q and q.pc == s["mueve"] and q.fotograma == p.fotograma + 1
    n.bp_pc(s["mueve"], on=False)
    assert n.hasta(5) is None and not n.dentro()


def test_breakpoint_con_pagina(demo):
    nex, s = demo
    n = nuevo(nex)
    n.bp_pc(s["mueve"], pagina=99)                      # $8000 es la pagina 4: no salta
    assert n.hasta(20) is None
    n.bp_pc(s["mueve"], pagina=4)
    assert n.hasta(20).pc == s["mueve"]


def test_vigila_la_escritura(demo):
    nex, s = demo
    n = nuevo(nex, "P")                                 # a la derecha: bx sube de 2 en 2
    antes = int.from_bytes(n.peek(s["bx"], 2), "little")
    n.vigila(s["bx"])
    p = n.hasta(100)
    assert p.motivo == "escritura" and p.pc == s["mueve.x"] and p.dir == s["bx"]     # .x: ld (bx),hl
    assert p.valor == (antes + 2) & 255 == n.peek(s["bx"])[0]


def test_vigila_la_lectura_y_los_puertos(demo):
    nex, s = demo
    n = nuevo(nex)
    n.vigila(s["by"], escribe=False)
    p = n.hasta(100)
    assert p.motivo == "lectura" and p.dir == s["by"]
    n.sin_ganchos()
    n.puerto(0x1F, 0xFF, 1)                             # IN del Kempston, en teclas:
    p = n.hasta(100)
    assert p.motivo == "puerto" and p.dir & 0xFF == 0x1F and p.valor == -1 and p.pc == s["teclas"]


def test_seguir_tras_parar_es_como_no_parar(demo):
    """Parar a mitad de fotograma, guardar y seguir (dos veces: tal cual y cargando lo guardado) da la misma RAM e imagen que sin parar."""
    nex, s = demo
    total = 60
    a = nuevo(nex, "P+Q")
    a.hasta(total)
    ref = (ram(a), a.huella(), a.registros())
    b = nuevo(nex, "P+Q")
    b.vigila(s["by"])
    p = b.hasta(total)
    assert p and b.dentro()
    hechos = b.n
    estado = b.guarda()
    b.sin_ganchos()
    assert b.hasta(total - hechos) is None
    assert (ram(b), b.huella(), b.registros()) == ref
    c = nuevo(nex)                                      # otro nucleo: todo sale del estado guardado
    c.carga_estado(estado)
    assert c.dentro()
    assert c.hasta(total - hechos) is None
    assert (ram(c), c.huella(), c.registros()) == ref


def test_sin_dibujar_ni_sonar_evoluciona_igual(demo):
    nex, _ = demo
    rnd = random.Random(3)
    pulsos = [rnd.choice(["", "P", "O", "Q", "A", "SPACE", "P+SPACE", "O+Q"]) for _ in range(400)]

    def juega(rapido: bool) -> tuple:
        n = nuevo(nex)
        if rapido:
            n.modo(False, False)
        for i, k in enumerate(pulsos):                  # 4000 fotogramas, teclas cada 10
            n.teclas(k)
            n.hasta(9)
            if rapido and i == len(pulsos) - 1:
                n.modo(True, False)                     # se dibuja solo el ultimo
            n.hasta(1)
        return ram(n), n.registros(), n.huella()

    lento, rapido = juega(False), juega(True)
    assert lento[:2] == rapido[:2]
    assert lento[2] == rapido[2]                        # dibujando solo el ultimo fotograma


def nex_sintetico(codigo: bytes) -> bytes:
    d = bytearray(512)
    d[:8], d[9], d[12:16], d[18 + 2] = b"NextV1.2", 1, bytes([0, 0xBF, 0, 0x80]), 1
    return bytes(d) + (codigo + b"\x18\xFE").ljust(0x4000, b"\0")


def test_halt_con_di_y_aviso_nuevo(tmp_path):
    (tmp_path / "h.nex").write_bytes(nex_sintetico(bytes([0xF3, 0x00, 0x76])))         # DI: NOP: HALT
    n = nuevo(tmp_path / "h.nex")
    n.para_en_halt_di()
    p = n.hasta(10)
    assert p.motivo == "halt_di" and p.pc == 0x8003
    (tmp_path / "a.nex").write_bytes(nex_sintetico(bytes([0x00, 0xED, 0x91, 0x15, 0x81, 0x00])))   # NEXTREG $15,$81 (LoRes)
    n = nuevo(tmp_path / "a.nex")
    n.para_en_aviso()
    p = n.hasta(10)
    assert p.motivo == "aviso" and p.pc == 0x8001 and (p.dir, p.valor) == (0x15, 0x81)


def test_poke_y_registros(demo):
    nex, s = demo
    n = nuevo(nex)
    n.hasta(5)
    n.vigila(s["by"])
    n.poke(s["by"], 0x55)                               # no salta la vigilancia
    assert n.peek(s["by"]) == b"\x55"
    n.poke_phys(4, s["bx"] - 0x8000, b"\x34\x12")       # $8000 = pagina 4
    assert n.peek(s["bx"], 2) == b"\x34\x12"
    assert n.phys(4, s["bx"] - 0x8000, 2) == n.phys(2, s["bx"] - 0x8000 + 2 * 8192, 2) == b"\x34\x12"    # por pagina o de mas atras
    assert n.registros(a=0x42)["a"] == 0x42
    assert n.paginas()[:2] == [255, 255] and n.paginas()[4] == 4
