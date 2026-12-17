"""La ROM propia contra la del Spectrum (la de SkoolKit, solo en esta prueba): mismas teclas y se comparan las pantallas.

python dev/rom_compare.py juego.nex carpeta 100 300 [TECLA@desde-hasta ...]
Las dos copias no van clavadas (las rutinas no tardan lo mismo): se busca la imagen igual hasta 6 fotogramas antes o despues.
"""
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
import os  # noqa: E402
import shutil  # noqa: E402

from harness import Nucleo, guarda_png, rom48, ruta_harness  # noqa: E402
from rom import rom  # noqa: E402

MARGEN = 6


def copia(data: bytes, nex: str, n: int) -> Nucleo:
    """Cada nucleo necesita su DLL: el estado es global."""
    base = ruta_harness()
    otra = base.with_name(f"rom{n}-{os.getpid()}.dll")
    shutil.copy(base, otra)
    viejo = os.environ.get("NX_DLL")
    os.environ["NX_DLL"] = otra.name
    k = Nucleo(data)
    os.environ.pop("NX_DLL") if viejo is None else os.environ.__setitem__("NX_DLL", viejo)
    k.carga(nex)
    k.ruta = otra
    return k


def main() -> None:
    nex, dest, resto = sys.argv[1], Path(sys.argv[2]), sys.argv[3:]
    fotos = sorted(int(a) for a in resto if a.isdigit())
    teclas = [(k, *map(int, r.split("-"))) for k, r in (a.split("@") for a in resto if "@" in a)]
    ks = [copia(rom48(), nex, 0), copia(rom(), nex, 1)]
    mal, guarda = 0, [{}, {}]
    for f in range(fotos[-1] + MARGEN + 1):
        for i, k in enumerate(ks):
            k.teclas("+".join(t for t, a, b in teclas if a <= f < b))
            k.corre()
            if any(abs(f - x) <= MARGEN for x in fotos):
                guarda[i][f] = k.pixeles()
    for x in fotos:
        real, peor = guarda[0][x], None
        for d in sorted(range(-MARGEN, MARGEN + 1), key=abs):
            otra = guarda[1].get(x + d)
            if otra is None:
                continue
            n = sum(real[i:i + 4] != otra[i:i + 4] for i in range(0, len(real), 4)) if real != otra else 0
            if peor is None or n < peor[0]:
                peor = (n, d, otra)
        print(f"{x:6}: {peor[0]} pixeles distintos (desfase {peor[1]})")
        mal += peor[0] > 0
        guarda_png(dest / f"{x}-real.png", real)
        guarda_png(dest / f"{x}-propia.png", peor[2])
    print("PC", *(f"${k.cpu.pc:04X}" for k in ks))
    for k in ks:
        k.suelta()
        k.ruta.unlink(missing_ok=True)
    sys.exit(bool(mal))


if __name__ == "__main__":
    main()
