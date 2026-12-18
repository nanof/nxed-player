"""Does this game use something the player does not support? Plays it with random keys and exits with 1 if it finds anything.

    python check.py game.nex [--config game.toml] [--frames 12000] [--seeds 1,2] [--rom file]

pack.py runs it before writing anything. It fails if the game:
- calls a ROM routine that rom.asm does not have;
- uses a Next register, port, mode or instruction the core does not know (the nx_warn calls in core/), except what ALLOWED lists;
- never gets going, or freezes (the picture stops changing).

Keys: the [controls] of the settings file. `start` and `start2` are pressed every now and then in case the game goes back to its menu, and
[check] toggle, if set, is pressed every 1500 frames (the teclasdegoma ports use SYMBOL to switch between the original and the Next look).
It only sees what the game gets to run: anything that only happens on a screen it never reaches slips through. It does not see what the
core knows but does wrong either. With random keys it seldom gets past the first screens: look at how far it got in build/check/.
Exit codes: 0 fine, 1 problems found, 2 could not check (no harness and no compiler to build it).
"""
import argparse
import ctypes as C
import random
import sys
from pathlib import Path

AQUI = Path(__file__).resolve().parent
sys.path[:0] = [str(AQUI), str(AQUI / "harness")]
from harness import Core, harness_path  # noqa: E402
from rom import CODIGO, ENTRADAS, FIN_RUTINAS, rom  # noqa: E402

SIN_CONFIG = {"left": "O", "right": "P", "up": "Q", "down": "A", "fire": "SPACE", "start": "ENTER", "start2": "0"}
MENU = 900                  # fotogramas del principio en que solo se intenta empezar
MODO = 1500                 # cada cuantos se pulsa [check] toggle
FOTO = 25                   # cada cuantos se mira la imagen
CAMBIA = 0.4                # parte de las imagenes miradas, en cada cuarto de la partida, que tienen que ser distintas

# los avisos del nucleo (nx_warn), en ingles para el informe
EN = {"DMA con preescala": "DMA with prescaler", "DMA no continua": "DMA not in continuous mode", "LoRes": "LoRes mode", "ULA+": "ULA+",
      "desbloqueo de $7FFD": "unlocking $7FFD", "escribe NextReg": "writes NextReg", "escribe puerto": "writes port", "instruccion ED": "ED instruction",
      "interrupcion de linea": "line interrupt", "lee NextReg": "reads NextReg", "lee choques de sprites": "reads sprite collisions",
      "lee puerto": "reads port", "mezcla de capas": "layer blending mode", "modo Timex": "Timex mode", "apaga puertos internos": "switches internal ports off", "orden de DMA": "DMA command",
      "pagina fuera de la RAM": "page beyond the RAM", "paginacion especial de +3": "+3 special paging", "scroll de medio pixel": "half-pixel scroll"}

# (aviso, registro, bits que se miran, valor que tienen que tener, por que no importa)
ALLOWED = [
    ("lee NextReg", 0x05, 0, 0, "read to set 50 Hz"),
    ("escribe NextReg", 0x05, 0x04, 0x00, "50 Hz, which is how the core runs"),
    ("escribe NextReg", 0x0A, 0, 0, "DivMMC automap and mouse type: if the game used them, their ports would show up"),
]


def permitido(que: str, reg: int, valor: int) -> str:
    return next((motivo for q, r, bits, v, motivo in ALLOWED if (q, r) == (que, reg) and valor & bits == v), "")


def cambio(imagenes: list[int]) -> float:
    """El peor cuarto de la partida: imagenes distintas entre las miradas."""
    n = len(imagenes) // 4
    return min(len(set(imagenes[k * n:(k + 1) * n])) / n for k in range(4)) if n else 0.0


def problemas(avisos: list[tuple], saltos: list[tuple[int, int]], imagenes: list[int], rom_propia: bool = True) -> list[str]:
    """Lo que impide dar el juego por bueno. Primero la ROM: un salto a donde no hay nada suele ser la causa de los demas avisos."""
    out = []
    if rom_propia:
        # dentro del codigo de rom.asm es la vuelta de una interrupcion
        out += [f"calls a ROM routine that rom.asm does not have: ${a:04X}, from ${b:04X}" for a, b in saltos
                if a not in ENTRADAS and not CODIGO <= a < FIN_RUTINAS]
    for que, r, v, veces, pc, f in avisos:
        if not permitido(que, r, v):
            valor = "" if que in ("instruccion ED", "lee puerto", "escribe puerto", "lee choques de sprites") else f" = ${v:02X}"
            out.append(f"unsupported: {EN.get(que, que)} ${r:02X}{valor}: {veces} times, first at ${pc:04X}, frame {f}")
    if (c := cambio(imagenes)) < CAMBIA:
        out.append(f"never gets going, or freezes: in a quarter of the run only {c:.0%} of the pictures change (check [controls])")
    return out


def juega(nex: Path, mando: dict, total: int, semilla: int, datos_rom: bytes, alterna: str = "",
          fotos: Path | None = None) -> tuple[list[tuple], list[tuple[int, int]], list[int]]:
    n, rnd = Core(datos_rom), random.Random(semilla)
    n.load(nex)
    n.d.t_trace_rom(1)
    ini, ini2 = mando.get("start", ""), mando.get("start2", "")
    direcciones = [mando[k] for k in ("left", "right", "up", "down") if mando.get(k)]
    fuego = [mando[k] for k in ("fire", "fire2") if mando.get(k)]
    tecla, hasta, imagenes = "", 0, []
    for f in range(total):
        ciclo = f % 100 if f < MENU else f % 600            # 45: hay menus que solo miran la tecla entre nota y nota
        if alterna and f >= MENU and f % MODO < 6:
            tecla, hasta = alterna, f + 1
        elif f >= 100 and ciclo < 45:
            tecla, hasta = ini, f + 1
        elif f >= 100 and 55 <= ciclo < 70:
            tecla, hasta = ini2, f + 1
        elif f < MENU:
            tecla, hasta = "", f + 1
        elif f >= hasta:
            teclas = ([rnd.choice(direcciones)] if direcciones and rnd.random() < .75 else []) + ([rnd.choice(fuego)] if fuego and rnd.random() < .4 else [])
            tecla, hasta = "+".join(dict.fromkeys(teclas)), f + rnd.randrange(4, 45)
        n.keys(tecla)
        n.run()
        if f >= MENU and f % FOTO == 0:
            imagenes.append(hash(n.pixels()))
        if fotos and f >= MENU and f % MODO == MODO // 2:              # una por tramo
            n.png(fotos / f"{nex.stem}-{semilla}-{f}.png")
    p = C.POINTER(C.c_uint16)()
    k = n.d.t_rom_jumps(C.byref(p))
    return n.warnings(), sorted((p[2 * i], p[2 * i + 1]) for i in range(k)), imagenes


def prepara_harness() -> bool:
    """El harness tiene que ser el de este nucleo: si falta o es mas viejo, se compila. False si no hay ni harness ni compilador."""
    import build
    dll = harness_path()
    fuentes = [*(AQUI / "core").iterdir(), *(AQUI / "harness").glob("harness.*")]
    if dll.is_file() and dll.stat().st_mtime >= max(p.stat().st_mtime for p in fuentes):
        return True
    try:
        build.BUILD.mkdir(exist_ok=True)
        build.harness()
        return True
    except build.Falta as e:
        if dll.is_file():
            print(f"note: {dll.name} may be older than core/ and it cannot be rebuilt here (needs {e}): using it anyway")
            return True
        print(f"cannot check: {dll.name} is missing and building it needs {e}")
        return False


def main() -> None:
    import pack
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nex", type=Path)
    ap.add_argument("--config", type=Path)
    ap.add_argument("--frames", type=int, default=12000)
    ap.add_argument("--seeds", default="1,2")
    ap.add_argument("--rom", help="a 16K ROM instead of the player's own")
    a = ap.parse_args()
    if sys.platform == "win32":
        C.windll.kernel32.SetPriorityClass(C.c_void_p(-1), 0x4000)      # prioridad baja: se puede seguir usando el PC
    try:
        cfg = pack.lee_config(a.nex, a.config)
    except pack.Malo as e:
        raise SystemExit(f"error: {e}") from None
    if not prepara_harness():
        raise SystemExit(2)
    mando = cfg["mando"] or SIN_CONFIG
    datos_rom = Path(a.rom).read_bytes() if a.rom else rom()
    fotos = AQUI / "build" / "check"
    vistos: dict[str, None] = {}
    for s in map(int, a.seeds.split(",")):
        avisos, saltos, imagenes = juega(a.nex, mando, a.frames, s, datos_rom, cfg["check_toggle"], fotos)
        malo = problemas(avisos, saltos, imagenes, not a.rom)
        print(f"{cfg['id']}, run {s}: {a.frames} frames, {cambio(imagenes):.0%} of the pictures change, {len(malo)} problems", flush=True)
        vistos |= dict.fromkeys(malo)
    for m in vistos:
        print("  " + m)
    print(f"{'FAIL' if vistos else 'PASS'} {cfg['id']}: " + ("uses something the player does not support, or cannot be played" if vistos
                                                           else f"nothing unsupported in what was played (pictures in {fotos})"))
    raise SystemExit(bool(vistos))


if __name__ == "__main__":
    main()
