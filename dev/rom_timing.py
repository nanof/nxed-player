"""Lo que tarda cada rutina de la ROM propia y lo que tarda la del Spectrum (ciclos de 3,5 MHz), con las mismas entradas.

Para BEEPER y BEEP, ademas, los cambios del altavoz: cuantos y cada cuanto.   python dev/rom_timing.py
"""
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import Core, rom48  # noqa: E402
from rom import rom  # noqa: E402

FIN = 0xFF00
N = Core()


def base(r: bytes) -> bytearray:
    m = bytearray(65536)
    m[:16384] = r
    v = {0x5C36: 0x3C00, 0x5C3B: 0x00, 0x5C3C: 0, 0x5C48: 0x07, 0x5C65: 0x6000, 0x5C78: 0x1234, 0x5C7B: 0xFF58, 0x5C84: 0x4000, 0x5C88: 0x1821,
         0x5C8D: 0x0047, 0x5C8F: 0x0047, 0x5C4F: 0x5CB6, 0x5C51: 0x5CB6, 0x5C10: 1, 0x5C16: 1, 0x5C5D: 0x6100, 0x5C68: 0x5C92, 0x5C63: 0x6000, 0x5C09: 0x0523}
    for a, w in v.items():
        m[a] = w & 255
        m[a + 1] = w >> 8
    m[0x5CB6:0x5CB6 + 21] = r[0x15AF:0x15AF + 21]
    for k in range(7):                                  # flujos -3 a 3: S en el -2 y el 2, K en el resto
        m[0x5C10 + 2 * k:0x5C12 + 2 * k] = bytes((6 if k in (1, 5) else 1, 0))
    m[0x5C6B] = 2
    m[0x5C3B + 0x30] = 2
    m[0x5C00:0x5C08] = b"\xFF\0\0\0\xFF\0\0\0"
    return m


def corre(r: bytes, dir_: int, a=0, hl=0, de=0, bc=0, pila=b"", teclas="", antes=()):
    """Ejecuta una entrada; devuelve ciclos, cambios del altavoz, memoria y registros. `antes`: caracteres escritos primero con RST $10."""
    m = base(r)
    m[0x6000:0x6000 + len(pila)] = pila
    n = N
    n.d.nx_reset()
    n.keys(teclas)
    if pila:
        s = 0x6000 + len(pila)
        m[0x5C65], m[0x5C66] = s & 255, s >> 8
    n.d.t_flat(bytes(m))
    c = n.cpu
    c.iy = 0x5C3A
    c.im, c.i = 1, 0x3F
    t = 0
    for dd, aa in (*((0x10, x) for x in antes), (dir_, a)):
        c.sp, c.pc, c.a = 0xFE00, dd, aa
        c.h, c.l, c.d, c.e, c.b, c.c = hl >> 8, hl & 255, de >> 8, de & 255, bc >> 8, bc & 255
        n.d.t_read64k(BUF)
        m = bytearray(BUF.raw)
        m[0xFE00], m[0xFE01] = FIN & 255, FIN >> 8
        n.d.t_flat(bytes(m))
        t, bordes, ant = 0, [], None
        while c.pc != FIN and t < 3_000_000:
            c.iff1 = c.iff2 = 0
            op = n.d.t_peek(c.pc) == 0xD3
            if op:
                v = c.a >> 4 & 1
                if v != ant:
                    bordes.append(t + 11)
                    ant = v
            t0 = n.d.t_t()
            n.d.nx_step()
            t += n.d.t_t() - t0
    n.d.t_read64k(BUF)
    cabe = not c.f & 1
    regs = (c.h << 8 | c.l if cabe else "no cabe", c.d << 8 | c.e, c.b << 8 | c.c)
    return t, bordes, BUF.raw, c, regs


import ctypes  # noqa: E402

BUF = ctypes.create_string_buffer(65536)


def fp(v: int) -> bytes:
    return bytes((0, 0 if v >= 0 else 0xFF, v & 255, v >> 8 & 255, 0))


def main() -> None:
    mia = rom()
    real = rom48()[:0x3D00] + mia[0x3D00:]          # las mismas letras, para comparar la pantalla
    casos = [("KEY-SCAN, nada", 0x28E, {}), ("KEY-SCAN, Q", 0x28E, dict(teclas="Q")), ("interrupcion, nada", 0x38, {}),
             ("interrupcion, Q", 0x38, dict(teclas="Q")), ("CLS", 0xD6B, {}), ("CHAN-OPEN 2", 0x1601, dict(a=2)), ("BORDER", 0x229B, dict(a=0)),
             ("STACK-BC", 0x2D2B, dict(bc=300)), ("letra A", 0x10, dict(a=65)), ("espacio", 0x10, dict(a=32)), ("letra col 31", 0x10, dict(a=65, antes=(22, 3, 31))),
             ("letra tras col 31", 0x10, dict(a=65, antes=(22, 3, 31, 66))), ("UDG", 0x10, dict(a=144)), ("bloque", 0x10, dict(a=131)),
             ("INK (orden)", 0x10, dict(a=16)), ("INK (valor)", 0x10, dict(a=5, antes=(16,))), ("AT (orden)", 0x10, dict(a=22)), ("AT fila", 0x10, dict(a=5, antes=(22,))),
             ("AT columna", 0x10, dict(a=9, antes=(22, 5))), ("intro", 0x10, dict(a=13)),
             ("letra A, $15F2", 0x15F2, dict(a=65))]
    for nombre, d, kw in casos:
        a, b = corre(real, d, **kw), corre(mia, d, **kw)
        dif = [x for x in range(0x4000, 0x5B00) if a[2][x] != b[2][x]]
        print(f"{nombre:20} real {a[0]:7}  propia {b[0]:7}  pantalla {'igual' if not dif else f'{len(dif)} bytes distintos: ${dif[0]:04X} {a[2][dif[0]]:02X} {b[2][dif[0]]:02X}'}")
    for hl, de in ((0xC0, 0), (0xC0, 40), (0xC0, 255), (0x20, 90), (511, 12), (31, 8), (255, 257), (0, 9), (256, 256), (65535, 2)):
        a, b = corre(real, 0x30A9, hl=hl, de=de, bc=0x1234), corre(mia, 0x30A9, hl=hl, de=de, bc=0x1234)
        print(f"HL*DE {hl} * {de}: total {a[0]}/{b[0]}, {a[4]} / {b[4]} {'igual' if a[4] == b[4] else 'DISTINTO'}")
    peor, mal = (0, 0), 0
    for y in range(192):
        for x in (0, 1, 7, 8, 100, 255):
            a, b = corre(real, 0x22B0, a=y, bc=x), corre(mia, 0x22B0, a=y, bc=x)
            peor, mal = (a[0], b[0]), mal + ((a[4], a[3].a) != (b[4], b[3].a))
    print(f"PIXEL-ADD+6, 1152 puntos: total {peor[0]}/{peor[1]}, {mal} distintos")
    for hl, de in ((0x9B, 5), (0x1388, 1), (3, 10), (0, 10), (1, 10), (2, 7), (255, 4), (256, 4), (1000, 20)):
        a, b = corre(real, 0x3B5, hl=hl, de=de), corre(mia, 0x3B5, hl=hl, de=de)
        d = [[y - x for x, y in zip(r[1], r[1][1:])] for r in (a, b)]
        print(f"BEEPER HL={hl} DE={de}: total {a[0]}/{b[0]}, cambios {len(a[1])}/{len(b[1])}, semiciclos {d[0][:3]} / {d[1][:3]}")
    for dur, tono in ((0x7C, 0), (0x7D, 12), (0x7B, -12), (0x7A, 24), (0x7C, 7), (0x7E, -20), (0x79, 40)):
        p = bytes((dur, 0, 0, 0, 0)) + fp(tono)
        a, b = corre(real, 0x3F8, pila=p), corre(mia, 0x3F8, pila=p)
        d = [[y - x for x, y in zip(r[1], r[1][1:])] for r in (a, b)]
        print(f"BEEP 2^{dur - 0x81} tono {tono}: total {a[0]}/{b[0]}, cambios {len(a[1])}/{len(b[1])}, semiciclos {d[0][:2]} / {d[1][:2]}")


if __name__ == "__main__":
    main()
