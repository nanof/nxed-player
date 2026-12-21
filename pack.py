"""Turn a ZX Spectrum Next .nex into games that run anywhere, each one a single file:

    <id>.exe        Windows 10/11, 64-bit; double click, nothing to install
    <id>-windows.zip  the same .exe zipped, to share it (browsers and some antivirus distrust a bare .exe)
    <id>.html       any modern browser (Windows, Mac, Linux, phones), also offline
    <id>-itch.zip   only with an [itch] section: index.html ready to upload as an itch.io HTML game

    python pack.py game.nex [--config game.toml] [--out folder] [--no-check] [--rom file]

The settings (title, controls, labels) go in a TOML file; by default the one next to the .nex with the same name. See README.md.
Before writing anything it plays the game with random keys (check.py, under a minute) and refuses to package it if the game uses
something the player does not support. --no-check skips that.

Needs the engine built (python build.py) or the release kit, which already has it in build/.
"""
import argparse
import base64
import ctypes
import json
import re
import struct
import subprocess
import sys
import tomllib
import zipfile
import zlib
from pathlib import Path

AQUI = Path(__file__).resolve().parent
BUILD = AQUI / "build"
sys.path.insert(0, str(AQUI))
from rom import rom as rom_propia  # noqa: E402

FILAS = ["SHIFT Z X C V", "A S D F G", "Q W E R T", "1 2 3 4 5", "0 9 8 7 6", "P O I U Y", "ENTER L K J H", "SPACE SYMBOL M N B"]
TECLAS = {k: f << 4 | b for f, fila in enumerate(FILAS) for b, k in enumerate(fila.split())}
TECLAS["CAPS"] = TECLAS["SHIFT"]
# orden del pie del .exe y de la pagina; con los nombres en castellano del formato anterior como alias
MANDO = ("left", "right", "up", "down", "fire", "start", "fire2", "start2")
ALIAS = {"izquierda": "left", "derecha": "right", "arriba": "up", "abajo": "down", "fuego": "fire", "inicio": "start", "fuego2": "fire2",
         "inicio2": "start2", "mando": "controls", "textos": "labels", "controles": "help", "minutos": "minutes"}
MAX_NEX = 4 << 20


class Malo(Exception):
    """The .nex or its settings cannot be packaged."""


def traduce(d):
    return {ALIAS.get(k, k): traduce(v) for k, v in d.items()} if isinstance(d, dict) else d


def lee_config(nex: Path, ruta: Path | None = None) -> dict:
    """Settings with defaults filled in: id, title, controls (8 key codes, $FF = none), labels, itch..."""
    ruta = ruta or nex.with_suffix(".toml")
    if ruta != nex.with_suffix(".toml") and not ruta.is_file():
        raise Malo(f"{ruta}: not found")
    datos = traduce(tomllib.loads(ruta.read_text(encoding="utf-8"))) if ruta.is_file() else {}
    juego = datos.get("game", {})
    id_ = juego.get("id") or re.sub(r"[^a-z0-9]+", "-", nex.stem.lower()).strip("-") or "game"
    if not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,30}", id_):
        raise Malo(f"{ruta.name}: id = {id_!r}: use up to 31 lowercase letters, digits, - or _")
    mando = datos.get("controls", {})
    if not mando:
        print(f"note: no [controls] in {ruta.name}: arrows and gamepad work only as a Kempston joystick")
    for k, v in mando.items():
        if k not in MANDO or not isinstance(v, str) or (v and v.upper() not in TECLAS):
            raise Malo(f"{ruta.name}: [controls] {k} = {v!r} is not valid. Keys: {', '.join(MANDO)}; values: {' '.join(TECLAS)}")
    textos = datos.get("labels", {})
    itch = datos.get("itch")
    if itch:
        if not str(itch.get("url", "")).startswith("https://") or not int(itch.get("minutes", 2)) > 0:
            raise Malo(f"{ruta.name}: [itch] needs url = \"https://...\" and minutes > 0")
        itch = {"url": itch["url"], "minutes": int(itch.get("minutes", 2)),
                "text": itch.get("message", "Enjoying it? Download it and support the author if you like.")}
    icono = (ruta.parent / juego["icon"]) if juego.get("icon") else AQUI / "windows" / "nxed.ico"
    if not icono.is_file() or icono.read_bytes()[:4] != b"\0\0\1\0":
        raise Malo(f"{ruta.name}: icon = {str(icono)!r} is not an .ico file")
    return {"id": id_, "title": juego.get("title") or nex.stem, "config": ruta if ruta.is_file() else None, "icon": icono,
            "controls": [TECLAS[mando[k].upper()] if mando.get(k) else 0xFF for k in MANDO], "mando": mando,
            "help": textos.get("help", ""), "buttons": [textos.get("fire", "FIRE"), textos.get("fire2", "FIRE 2")],
            "toggle": textos.get("toggle", "Symbol Shift"), "itch": itch, "check_toggle": datos.get("check", {}).get("toggle", "")}


def valida_nex(d: bytes) -> list[str]:
    """What in the NEX header the player cannot handle; empty if it can load it."""
    if len(d) < 512 or d[:4] != b"Next":
        return ["not a NEX file"]
    if len(d) > MAX_NEX:
        return [f"{len(d) // 1024} KB: the player takes up to {MAX_NEX >> 20} MB"]
    malo = []
    if d[10]:
        malo.append("it has a loading screen: build it without one (no SAVENEX SCREEN)")
    if 512 + sum(1 for b in d[18:130] if b) * 16384 > len(d):
        malo.append("the file is shorter than its banks say")
    if d[140] | d[141]:
        malo.append("it keeps the .nex open to load more data while playing (file handle, bytes 140-141): there is no file system here")
    if d[4:8] >= b"V1.3" and d[153]:
        malo.append("it has a copper block in the header (NEX 1.3): load the copper from the game code instead")
    return malo


def recursos(exe: Path, ico: Path) -> None:
    """Mete el icono en el .exe (antes de pegarle el juego: UpdateResource tira lo que haya detras)."""
    d = ico.read_bytes()
    n = struct.unpack_from("<H", d, 4)[0]
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.BeginUpdateResourceW.restype = ctypes.c_void_p
    k.UpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint16, ctypes.c_char_p, ctypes.c_uint32]
    k.EndUpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_int]
    h = k.BeginUpdateResourceW(str(exe), False)
    grupo = d[:6]
    ok = bool(h)
    for i in range(n):
        ent = d[6 + i * 16:22 + i * 16]
        tam, off = struct.unpack_from("<II", ent, 8)
        ok = ok and k.UpdateResourceW(h, 3, i + 1, 0, d[off:off + tam], tam)
        grupo += ent[:12] + struct.pack("<H", i + 1)
    ok = ok and k.UpdateResourceW(h, 14, 1, 0, grupo, len(grupo))
    if not ok or not k.EndUpdateResourceW(h, 0):
        raise SystemExit(f"cannot set the icon ({ctypes.get_last_error()})")


def pie(id_: str, titulo: str, nex: bytes, rom: bytes, mando: list[int]) -> bytes:
    """The 256 bytes at the end of the .exe (windows/main.c, struct Package)."""
    corta = lambda t, n: t.encode("utf-8")[:n - 1].decode("utf-8", "ignore").encode("utf-8").ljust(n, b"\0")     # sin partir una letra
    p = b"NXED-PACK-1".ljust(16, b"\0") + struct.pack("<III", len(nex), len(rom), zlib.crc32(nex)) + corta(id_, 32) + corta(titulo, 64)
    return (p + bytes(mando + [0xFF] * (8 - len(mando)))).ljust(256, b"\0")


def exe(cfg: dict, nex: bytes, rom: bytes, out: Path) -> Path | None:
    motor = BUILD / "player.exe"
    if not motor.is_file():
        return None
    destino = out / f"{cfg['id']}.exe"
    destino.write_bytes(motor.read_bytes())
    if sys.platform == "win32":         # en otro sistema sale sin icono
        recursos(destino, cfg["icon"])
    with destino.open("ab") as f:
        f.write(rom + nex + pie(cfg["id"], cfg["title"], nex, rom, cfg["controls"]))
    return destino


def comprime(exe_: Path) -> Path:
    """<id>-windows.zip con el .exe dentro: un .exe suelto descargado asusta a navegadores y antivirus."""
    zp = exe_.with_name(exe_.stem + "-windows.zip")
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        z.write(exe_, exe_.name)
    return zp


def pagina(cfg: dict, nex: bytes, rom: bytes, itch: dict | None) -> str:
    b64 = lambda d: base64.b64encode(zlib.compress(d, 9)).decode()
    js = lambda v: json.dumps(v, ensure_ascii=False).replace("</", "<\\/")
    game = {"id": cfg["id"], "title": cfg["title"], "controls": cfg["controls"], "help": cfg["help"], "buttons": cfg["buttons"],
            "toggle": cfg["toggle"], "crc": zlib.crc32(nex)}
    html = (AQUI / "web" / "page.html").read_text(encoding="utf-8")
    escapa = cfg["title"].replace("&", "&amp;").replace("<", "&lt;")
    for k, v in (("@TITLE@", escapa), ("@GAME@", js(game)), ("@ITCH@", js(itch) if itch else "null"),
                 ("@WASM@", b64((BUILD / "core.wasm").read_bytes())), ("@ROM@", b64(rom)), ("@NEX@", b64(nex))):
        html = html.replace(k, v)
    return html


def revisa(cfg: dict, nex: Path, rom: str | None) -> None:
    """En otro proceso: si el juego tumba el nucleo, tambien es un no."""
    cmd = [sys.executable, str(AQUI / "check.py"), str(nex), *(["--config", str(cfg["config"])] if cfg["config"] else []), *(["--rom", rom] if rom else [])]
    r = subprocess.run(cmd).returncode
    if r == 2:
        print("WARNING: the game was NOT checked: it may use something the player does not support. Play it before sharing it.")
    elif r:
        raise SystemExit(f"{nex.name}: not packaged (use --no-check to package it anyway)")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nex", type=Path)
    ap.add_argument("--config", type=Path, help="settings file (default: the .toml next to the .nex)")
    ap.add_argument("--out", type=Path, help="output folder (default: the folder of the .nex)")
    ap.add_argument("--no-check", action="store_true", help="do not check first whether the game uses something the player does not support")
    ap.add_argument("--rom", help="a 16K ROM instead of the player's own (for testing only)")
    a = ap.parse_args()
    try:
        nex = a.nex.read_bytes()
        if malo := valida_nex(nex):
            raise Malo(f"{a.nex.name}: " + "; ".join(malo))
        cfg = lee_config(a.nex, a.config)
    except (Malo, OSError, tomllib.TOMLDecodeError) as e:
        raise SystemExit(f"error: {e}") from None
    if not (BUILD / "player.exe").is_file() and not (BUILD / "core.wasm").is_file():
        raise SystemExit("error: the engine is not built: run python build.py (or use the release kit)")
    rom = Path(a.rom).read_bytes() if a.rom else rom_propia()
    if not a.no_check:
        revisa(cfg, a.nex, a.rom)
    out = a.out or a.nex.resolve().parent
    out.mkdir(parents=True, exist_ok=True)
    hechos = [exe(cfg, nex, rom, out)]
    if hechos[0]:
        hechos.append(comprime(hechos[0]))
    if (BUILD / "core.wasm").is_file():
        web = out / f"{cfg['id']}.html"
        web.write_text(pagina(cfg, nex, rom, None), encoding="utf-8", newline="\n")
        hechos.append(web)
        if cfg["itch"]:             # itch.io pide un zip con index.html; el .html suelto no lleva el aviso de descarga
            zp = out / f"{cfg['id']}-itch.zip"
            with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("index.html", pagina(cfg, nex, rom, cfg["itch"]))
            hechos.append(zp)
    for p in filter(None, hechos):
        print(f"{p}  {p.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
