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


def test_historial(tmp_path, demo):
    (tmp_path / "h.nex").write_bytes(nex_sintetico(bytes([0x06, 0x03, 0x10, 0xFE])))     # LD B,3: DJNZ $: JR $
    n = nuevo(tmp_path / "h.nex")
    n.historia()
    n.hasta(1)
    pcs = [pc for pc, _, _, _ in n.historial(65536)[:6]]    # desde el principio: luego todo es el JR $
    assert pcs == [0x8000, 0x8002, 0x8002, 0x8002, 0x8004, 0x8004]
    assert n.historial(1)[0][1] == 4                    # la pagina de 8K en ese slot
    estado = n.guarda()
    n.carga_estado(estado)
    assert n.historial(10) == []                        # cargar un estado lo borra
    n.historia(False)
    n.hasta(1)
    assert n.historial(10) == []
    nex, _ = demo                                       # la demo tiene interrupciones: se apuntan con el PC interrumpido
    n = nuevo(nex)
    n.hasta(60)                                         # pasado el arranque, que va con DI
    n.historia()
    n.hasta(3)
    h = n.historial(65536)
    i = next(k for k, e in enumerate(h) if e[2])
    assert h[i + 1][0] != (h[i][0] + 1) & 0xFFFF and not h[i + 1][2]


def test_breakpoint_con_condicion_y_cuenta(tmp_path):
    (tmp_path / "h.nex").write_bytes(nex_sintetico(bytes([0x06, 0x03, 0x10, 0xFE])))
    n = nuevo(tmp_path / "h.nex")
    n.bp_si(0x8002, "b", "=", 1)
    assert n.hasta(1).pc == 0x8002 and n.registros()["b"] == 1
    n = nuevo(tmp_path / "h.nex")
    n.bp_si(0x8002, veces=2)                            # la segunda vez que pasa
    assert n.hasta(1).pc == 0x8002 and n.registros()["b"] == 2
    n = nuevo(tmp_path / "h.nex")
    n.bp_si(0x8002, "b", ">", 5)                        # nunca se cumple
    assert n.hasta(2) is None
    n = nuevo(tmp_path / "h.nex")
    n.poke(0x9000, 7)
    n.bp_si(0x8002, "byte", "=", 7, mem=0x9000, veces=3)
    assert n.hasta(1).pc == 0x8002 and n.registros()["b"] == 1


def test_estado_de_la_next(demo):
    nex, _ = demo
    n = nuevo(nex)
    n.hasta(60)
    n.paleta(2, 5, 0x1C7)
    assert n.paletas()[2][5] == 0x1C7
    assert n.ram()[4 * 8192:4 * 8192 + 64] == n.phys(4, 0, 64)
    assert len(n.sprites()) == 640 and len(n.patrones()) == 16384 and len(n.copper()) == 2048 and len(n.recortes()) == 16
    assert n.varios()["lineas"] in (311, 312, 320)
    n.capas(0)                                          # sin capas solo queda el color de fondo
    n.hasta(1)
    assert len(set(n.pixeles()[i:i + 4] for i in range(0, 320 * 256 * 4, 4))) == 1
    n.capas()
    n.hasta(1)
    assert len(set(n.pixeles()[i:i + 4] for i in range(0, 320 * 256 * 4, 4))) > 1


def test_zonas(tmp_path):
    # $8000: LD HL,$9000: LD (HL),1: LD SP,$9002: PUSH HL: LD A,$22: LD ($9010),A: LD ($9010),A: JR $
    codigo = bytes([0x21, 0x00, 0x90, 0x36, 0x01, 0x31, 0x02, 0x90, 0xE5, 0x3E, 0x22, 0x32, 0x10, 0x90, 0x32, 0x10, 0x90, 0x18, 0xFE])
    (tmp_path / "z.nex").write_bytes(nex_sintetico(codigo))
    clases = bytearray(224 * 8192)
    clases[4 * 8192:4 * 8192 + 0x20] = b"\1" * 0x20         # $8000-$801F: codigo del juego (pagina 4)
    clases[4 * 8192 + 0x1000:4 * 8192 + 0x1004] = b"\1" * 4  # $9000-$9003: tambien codigo del juego
    clases[4 * 8192 + 0x1010] = 3                            # $9010: tabla fija
    n = nuevo(tmp_path / "z.nex")
    n.zonas(bytes(clases))
    n.vigila_zonas()
    p = n.hasta(5)                                           # LD (HL),1: el juego en su codigo, no para; PUSH HL, si
    assert p.motivo == "zona" and p.pc == 0x8008 and p.dir == 0x9001
    assert n.zona_info() == {"pagina": 4, "desde": 0x1001, "clase": "juego", "quien": "juego", "pila": True, "sp": 0x9001, "pagina_pc": 4}
    n.zona_pon(4, 0x1000, 4, 0)
    p = n.hasta(5)
    assert p.motivo == "zona" and p.pc == 0x800B and p.dir == 0x9010 and p.valor == 0x22 and n.zona_info()["clase"] == "tabla"
    assert n.hasta(5) is None                                # la segunda deja el mismo byte: no pisa nada
    n.vigila_zonas(False)


def test_quien_escribe_la_paleta(tmp_path):
    # NEXTREG $43,$10: NEXTREG $40,5: LD A,$E0: NEXTREG $41,A: CALL $8020 ... $8020: NEXTREG $41,$1C: RET
    codigo = bytes([0xED, 0x91, 0x43, 0x10, 0xED, 0x91, 0x40, 0x05, 0x3E, 0xE0, 0xED, 0x92, 0x41, 0xCD, 0x20, 0x80, 0x18, 0xFE])
    codigo = codigo.ljust(0x20, b"\0") + bytes([0xED, 0x91, 0x41, 0x1C, 0xC9])
    (tmp_path / "p.nex").write_bytes(nex_sintetico(codigo))
    n = nuevo(tmp_path / "p.nex")
    n.paleta_quien()
    n.hasta(2)
    q = n.paleta_quienes()
    assert q[(1, 5)] == [(0x800A, 4, q[(1, 5)][0][2], 1)]    # Layer 2 (seleccion 1), entrada 5
    assert q[(1, 6)][0][:3] == (0x8020, 4, 0x8010)            # la entrada siguiente, desde la rutina: vuelve a $8010
    assert n.paletas()[1][6] >> 1 == 0x1C
