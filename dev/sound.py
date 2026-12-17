"""Comprueba el sonido midiendo lo que sale: en cada tramo de notas quietas, los tonos que pide el juego al AY tienen que estar entre
los picos del espectro. Escribe tambien el .wav, para oirlo. Necesita numpy.

    python dev/sound.py juego.nex salida.wav [fotogramas] [TECLA@desde-hasta...]
"""
import sys
import wave
from pathlib import Path

import numpy as np

AQUI = Path(__file__).resolve().parent
sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import Nucleo  # noqa: E402
from rom import rom  # noqa: E402


def main() -> None:
    nex, wav, total = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 1500
    teclas = [(k, *map(int, r.split("-"))) for k, _, r in (t.partition("@") for t in sys.argv[4:])]
    n = Nucleo(rom())
    n.carga(nex)
    regs, cortes = [], [0]
    for f in range(total):
        n.teclas("+".join(k for k, a, b in teclas if a <= f < b))
        n.corre(sonido=True)
        regs.append(tuple(tuple(n.d.t_ay(k, r) for r in range(14)) for k in range(3)))
        cortes.append(len(n.sonido) // 4)
    with wave.open(wav, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(n.sonido)
    s = np.frombuffer(bytes(n.sonido), "<i2").reshape(-1, 2).astype(float)
    print(f"{len(s) / 48000:.2f} s, pico {np.abs(s).max():.0f}, medio {np.sqrt((s ** 2).mean()):.0f}, recortadas {(np.abs(s) >= 32767).sum()}")
    tonos = lambda r: tuple(sorted({p[2 * c] | (p[2 * c + 1] & 15) << 8 for p in r for c in range(3) if not p[7] >> c & 1 and p[8 + c] & 31}))
    bien = mal = 0
    f = 0
    while f < total:
        g = f
        while g < total and tonos(regs[g]) == tonos(regs[f]):
            g += 1
        ts = [t for t in tonos(regs[f]) if 20 < t < 2000]
        if g - f >= 6 and ts:
            x = s[cortes[f + 1]:cortes[g - 1]].sum(axis=1)
            e = np.abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 18))
            hz = np.fft.rfftfreq(1 << 18, 1 / 48000)
            for t in ts:
                v = 1750000 / 16 / t
                cerca = (hz > v * .96) & (hz < v * 1.04)
                pico = hz[cerca][e[cerca].argmax()]
                ok = abs(pico / v - 1) < .012 and e[cerca].max() > 20 * np.median(e)
                bien, mal = bien + ok, mal + (not ok)
                if not ok and mal < 8:
                    print(f"  fotograma {f}-{g}: pedido {v:.1f} Hz, hay {pico:.1f} Hz")
        f = g
    print(f"tonos del AY comprobados: {bien} bien, {mal} mal")


if __name__ == "__main__":
    main()
