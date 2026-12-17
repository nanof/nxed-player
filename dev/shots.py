"""Runs a .nex in the core and saves pictures at the frames asked for, with the player's own ROM (--rom48: the Sinclair one).

    python dev/shots.py game.nex folder 100 300 [KEY@from-to ...] [--rom48]
"""
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import Nucleo, rom48  # noqa: E402
from rom import rom  # noqa: E402



def main() -> None:
    args = [a for a in sys.argv[1:] if a != "--rom48"]
    nex, dest, resto = args[0], Path(args[1]), args[2:]
    fotos = sorted(int(a) for a in resto if a.isdigit())
    teclas = []
    for a in resto:
        if "@" in a:
            k, r = a.split("@")
            teclas.append((k, *map(int, r.split("-"))))
    n = Nucleo(rom48() if "--rom48" in sys.argv else rom())
    n.carga(nex)
    for f in range(fotos[-1] + 1):
        n.teclas("+".join(k for k, a, b in teclas if a <= f < b))
        n.corre()
        if f in fotos:
            n.png(dest / f"{Path(nex).stem}-{f}.png")
    print(f"PC ${n.cpu.pc:04X} SP ${n.cpu.sp:04X} avisos: {n.avisos()}")


if __name__ == "__main__":
    main()
