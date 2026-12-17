"""La CPU del nucleo contra la de SkoolKit: cada instruccion del Z80 con registros y memoria al azar.

    python dev/cpu.py [repeticiones]
"""
import ctypes as C
import random
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import Nucleo  # noqa: E402
from skoolkit.simulator import Simulator  # noqa: E402

REG = {"a": 0, "f": 1, "b": 2, "c": 3, "d": 4, "e": 5, "h": 6, "l": 7, "sp": 12, "i": 14, "r": 15,
       "a2": 16, "f2": 17, "b2": 18, "c2": 19, "d2": 20, "e2": 21, "h2": 22, "l2": 23}


def casos():
    for op in range(256):
        if op not in (0xCB, 0xDD, 0xED, 0xFD, 0x76, 0xDB, 0xD3):
            yield (op,)
    for op in range(256):
        yield 0xCB, op
    # las ED documentadas; las de E/S se prueban jugando
    for op in (0x42, 0x43, 0x44, 0x47, 0x4A, 0x4B, 0x4F, 0x52, 0x53, 0x57, 0x5A, 0x5B, 0x5F, 0x62, 0x67, 0x6A, 0x6F, 0x72, 0x73, 0x7A, 0x7B,
               0xA0, 0xA1, 0xA8, 0xA9, 0xB0, 0xB1, 0xB8, 0xB9):
        yield 0xED, op
    for p in (0xDD, 0xFD):
        for op in range(256):
            if op not in (0xCB, 0xDD, 0xED, 0xFD, 0x76, 0xDB, 0xD3):
                yield p, op
            yield p, 0xCB, None, op


def main() -> int:
    veces, rnd = int(sys.argv[1]) if len(sys.argv) > 1 else 30, random.Random(1)
    n, fallos = Nucleo(), {}
    total = 0
    for caso in casos():
        for _ in range(veces):
            mem = bytearray(rnd.randbytes(65536))
            pc = rnd.randrange(0x5000, 0xF000)
            for i, b in enumerate(caso):
                if b is not None:
                    mem[pc + i] = b
            n.d.nx_reset()
            n.d.t_plano(bytes(mem))
            m2 = list(mem)
            s = Simulator(m2, config={"frame_duration": 10 ** 9, "int_active": 0})
            c = n.cpu
            for k, i in REG.items():
                v = rnd.randrange(0x5000, 0xF000) if k == "sp" else rnd.randrange(256)
                if k == "r":
                    c.r7 = v & 0x80
                setattr(c, k, v)
                s.registers[i] = v
            for k, i in (("ix", 8), ("iy", 10)):
                v = rnd.randrange(65536)
                setattr(c, k, v)
                s.registers[i], s.registers[i + 1] = v >> 8, v & 255
            c.pc = s.registers[24] = pc
            s.registers[25] = 0
            s.registers[26] = c.iff1 = c.iff2 = rnd.randrange(2)
            s.opcodes[m2[pc]]()
            if caso[0] in (0xDD, 0xFD) and s.registers[24] == pc + 1:      # SkoolKit cuenta un prefijo inutil como otra instruccion
                s.opcodes[m2[pc + 1]]()
            n.d.nx_step()
            total += 1
            mal = [k for k, i in REG.items() if (getattr(c, k) if k != "r" else (c.r & 127) | c.r7) != s.registers[i]]
            mal += [k for k, i in (("ix", 8), ("iy", 10)) if getattr(c, k) != s.registers[i] << 8 | s.registers[i + 1]]
            if c.pc != s.registers[24]:
                mal.append("pc")
            if n.d.t_t() != s.registers[25]:
                mal.append(f"T {n.d.t_t()} != {s.registers[25]}")
            buf = C.create_string_buffer(65536)
            n.d.t_lee(buf)
            if buf.raw != bytes(m2):
                # SkoolKit protege la ROM: solo cuenta lo que cambie por encima de $4000
                if buf.raw[0x4000:] != bytes(m2)[0x4000:]:
                    mal.append("memoria")
            if mal:
                fallos.setdefault(" ".join("--" if b is None else f"{b:02X}" for b in caso), set()).update(
                    m if m != "f" else f"f^{c.f ^ s.registers[1]:02X}" for m in mal)
    print(f"{total} instrucciones, {len(fallos)} codigos con diferencias")
    for k, v in list(fallos.items())[:60]:
        print(" ", k, sorted(v)[:8])
    return bool(fallos)


if __name__ == "__main__":
    sys.exit(main())
