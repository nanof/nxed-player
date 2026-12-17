"""El nucleo en WebAssembly (con node) contra el de referencia: misma imagen, mismo sonido y mismo estado tras N fotogramas con teclas.

    python dev/web.py juego.nex [fotogramas]
"""
import hashlib
import subprocess
import sys
import time
from pathlib import Path

AQUI = Path(__file__).resolve().parent
sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import Nucleo  # noqa: E402
from rom import rom  # noqa: E402

JS = """
const fs = require('fs'), [,, w, r, n, N] = process.argv, rom = fs.readFileSync(r), nex = fs.readFileSync(n), h = require('crypto').createHash('md5');
WebAssembly.instantiate(fs.readFileSync(w)).then(({instance: {exports: X}}) => {
  const a = X.memory.buffer.byteLength; X.memory.grow(Math.ceil((rom.length + nex.length) / 65536));
  const M = new Uint8Array(X.memory.buffer); M.set(rom, a); M.set(nex, a + rom.length);
  X.nx_set_rom(a); if (X.nx_load(a + rom.length, nex.length)) throw 'no carga';
  const t = process.hrtime.bigint();
  for (let f = 0; f < N; f++) {
    X.nx_keys_clear(); if (f % 150 < 8) X.nx_key(6, 0, 1); if (f % 97 > 60) X.nx_key(5, 0, 1); if (f % 211 < 5) X.nx_key(7, 1, 1);
    X.nx_frame(); h.update(M.subarray(X.nx_pixels(), X.nx_pixels() + 327680)); h.update(M.subarray(X.nx_audio(), X.nx_audio() + X.nx_audio_count() * 4));
  }
  console.log(h.digest('hex'), Number(process.hrtime.bigint() - t) / 1e6 / N);
});
"""


def main() -> None:
    nex, n = Path(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 1500
    tmp = AQUI.parent / "build"
    rom()                   # deja build/rom.bin al dia
    (tmp / "web.js").write_text(JS, encoding="utf-8")
    web, ms = subprocess.run(["node", tmp / "web.js", tmp / "core.wasm", tmp / "rom.bin", nex, str(n)], check=True, capture_output=True, text=True).stdout.split()
    c = Nucleo(rom())
    c.carga(nex)
    h = hashlib.md5()
    for f in range(n):
        c.teclas("+".join(k for k, si in (("ENTER", f % 150 < 8), ("P", f % 97 > 60), ("SYMBOL", f % 211 < 5)) if si))
        c.sonido.clear()
        c.corre(sonido=True)
        h.update(c.pixeles())
        h.update(c.sonido)
    print(f"{nex.stem}: {'iguales' if web == h.hexdigest() else 'DISTINTOS'} en {n} fotogramas; el wasm tarda {float(ms):.2f} ms por fotograma")


if __name__ == "__main__":
    main()
