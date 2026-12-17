"""Que usa cada port de la ROM del Spectrum: rutinas a las que salta y bytes que lee, jugando con teclas al azar.

    python dev/rom_usage.py juego.nex|carpeta ... [--frames 4000]
"""
import ctypes as C
import random
import subprocess
import sys
import time
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import TECLAS, Nucleo, rom48  # noqa: E402


def tramos(vals) -> str:
    out, v = [], sorted(vals)
    while v:
        a = b = v.pop(0)
        while v and v[0] <= b + 8:
            b = v.pop(0)
        out.append(f"{a:04X}-{b:04X}" if b > a else f"{a:04X}")
    return " ".join(out[:24]) + (" ..." if len(out) > 24 else "")


def uno(nex: Path, total: int) -> None:
    rnd, n = random.Random(5), Nucleo(rom48())
    n.carga(nex)
    n.d.t_limpia()
    n.d.t_mira(1)
    t0, f, keys = time.time(), 0, [k for k in TECLAS if k != "CAPS"]
    n.corre(150)
    while f < total:
        k = rnd.choice(["ENTER", "SPACE", "1", "0", "S", "2", "3", "4", "5"] if rnd.random() < .5 else keys)
        n.teclas(k if rnd.random() < .8 else k + "+" + rnd.choice(keys))
        d = rnd.randrange(4, 40)
        n.corre(d)
        n.teclas()
        n.corre(6)
        f += d + 6
    n.png(Path(__file__).resolve().parents[1] / "build" / "rom_usage" / f"{nex.stem}.png")
    p = C.POINTER(C.c_uint16)()
    k = n.d.t_saltos(C.byref(p))
    sal = sorted((p[2 * i], p[2 * i + 1]) for i in range(k))
    ex, rd = (C.string_at(getattr(n.d, x)(), 16384) for x in ("t_rom_exec", "t_rom_read"))
    print(f"== {nex.stem}  {total / (time.time() - t0):.0f} fps  PC ${n.cpu.pc:04X} IM{n.cpu.im} halt{n.cpu.halted}/{n.cpu.iff1}")
    print("   saltos:", " ".join(f"{a:04X}<{b:04X}" for a, b in sal[:30]))
    print("   lee:", tramos(i for i in range(16384) if rd[i] and not ex[i]))
    if av := n.avisos():
        print("   avisos:", av)


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("rutas", nargs="+", type=Path)
    ap.add_argument("--frames", type=int, default=4000)
    a = ap.parse_args()
    total, nexs = a.frames, [q for r in a.rutas for q in (sorted(r.glob("*.nex")) if r.is_dir() else [r])]
    if len(nexs) == 1:
        uno(nexs[0], total)
    else:
        ps = []
        for q in nexs:             # cada juego en su proceso: un fallo del nucleo no para el resto
            ps.append(subprocess.Popen([sys.executable, __file__, str(q), "--frames", str(total)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True))
            if len(ps) == 8:
                print(ps.pop(0).communicate()[0], end="")
        for q in ps:
            print(q.communicate()[0], end="")
