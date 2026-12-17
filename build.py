"""Build the NXED Player engine. Nothing is downloaded: it uses the compilers already on this machine.

    python build.py              # everything this machine can build
    python build.py rom          # build/rom.bin      (sjasmplus)
    python build.py windows      # build/player.exe   (Visual Studio 2022 or Build Tools, C++ workload)
    python build.py web          # build/core.wasm    (LLVM clang with the wasm32 target and wasm-ld)
    python build.py harness      # build/harness.dll|.so|.dylib, used by check.py (MSVC on Windows, cc elsewhere)
    python build.py kit          # dist/nxed-player-<version>.zip: sources plus the built engine, for people without compilers

Tools are looked up in this order: the SJASMPLUS / CLANG / CC environment variables, then the PATH, then the usual install folders.
"""
import glob
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

VERSION = "0.1.0"
AQUI = Path(__file__).resolve().parent
BUILD = AQUI / "build"
CORE = AQUI / "core" / "core.c"
HARNESS = {"win32": "harness.dll", "darwin": "harness.dylib"}.get(sys.platform, "harness.so")
# funciones que el WebAssembly ofrece a la pagina
EXPORTS = "nx_set_rom nx_load nx_key nx_keys_clear nx_joy nx_frame nx_pixels nx_audio nx_audio_count nx_state nx_state_size nx_fps".split()
CLANGS = [r"C:\Program Files\LLVM\bin\clang.exe", "/opt/homebrew/opt/llvm/bin/clang", "/usr/local/opt/llvm/bin/clang",
          r"C:\Program Files\Unity\Hub\Editor\*\Editor\Data\PlaybackEngines\WebGLSupport\BuildTools\Emscripten\llvm\clang.exe"]


class Falta(Exception):
    """A tool this step needs is not installed."""


def run(cmd, **kw) -> None:
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, errors="replace", **kw)
    if r.returncode:
        raise SystemExit(f"failed: {Path(str(cmd[0])).name}\n{r.stdout}{r.stderr}")
    avisos = [x for x in (r.stdout + r.stderr).splitlines() if "warning" in x]
    if avisos:
        print("\n".join(avisos))


def busca(env: str, nombres: list[str], rutas: list[str] = ()) -> str | None:
    """Variable de entorno, PATH y, por ultimo, carpetas habituales (con comodines)."""
    if os.environ.get(env):
        return os.environ[env]
    for n in nombres:
        if exe := shutil.which(n):
            return exe
    for patron in rutas:
        if cand := sorted(glob.glob(patron)):
            return cand[-1]
    return None


def entorno_msvc() -> dict:
    pf = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    vswhere = Path(pf) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if sys.platform != "win32" or not vswhere.is_file():
        raise Falta("Visual Studio 2022 or Build Tools with the C++ workload")
    raiz = subprocess.run([str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                           "-property", "installationPath"], capture_output=True, text=True).stdout.strip()
    if not raiz:
        raise Falta("the C++ workload of Visual Studio (MSVC x64)")
    bat = Path(raiz) / "VC/Auxiliary/Build/vcvars64.bat"
    out = subprocess.run(f'"{bat}" >nul && set', shell=True, capture_output=True, text=True, errors="replace", check=True).stdout
    return dict(linea.split("=", 1) for linea in out.splitlines() if "=" in linea)


def cl(salida: Path, extra, env) -> None:
    obj = BUILD / "obj" / salida.stem
    obj.mkdir(parents=True, exist_ok=True)
    exe = shutil.which("cl", path=env.get("Path") or env.get("PATH"))
    run([exe, "/nologo", "/O2", "/W3", "/wd4244", "/wd4146", "/D_CRT_SECURE_NO_WARNINGS", "/utf-8", f"/Fo{obj}\\", f"/Fe{salida}", *extra], env=env, cwd=AQUI)


def rom() -> Path:
    import rom as R
    try:
        return R.construye()
    except R.SinEnsamblador as e:
        raise Falta(str(e)) from None


def windows() -> Path:
    exe = BUILD / "player.exe"
    cl(exe, ["/MT", "/GL", CORE, AQUI / "windows" / "main.c", "/link", "/LTCG", "/SUBSYSTEM:WINDOWS", "user32.lib", "gdi32.lib", "shell32.lib",
             "ole32.lib", "winmm.lib"], entorno_msvc())
    return exe


def web() -> Path:
    clang = busca("CLANG", ["clang"], CLANGS)
    if not clang:
        raise Falta("LLVM clang with WebAssembly support and wasm-ld (https://github.com/llvm/llvm-project/releases)")
    wasm = BUILD / "core.wasm"
    run([clang, "--target=wasm32", "-O3", "-ffreestanding", "-nostdlib", "-mbulk-memory", "-Wall", "-Wno-unused-function", "-Wl,--no-entry",
         "-Wl,--export=__heap_base", *(f"-Wl,--export={f}" for f in EXPORTS), "-o", wasm, CORE])
    return wasm


def harness() -> Path:
    """The core with NX_TRACE and a back door for Python (harness/harness.py), used by check.py and the dev/ scripts."""
    dll = BUILD / os.environ.get("NX_DLL", HARNESS)
    fuentes = [CORE, AQUI / "harness" / "harness.c"]
    if sys.platform == "win32":
        cl(dll, ["/LD", "/DNX_TRACE", *fuentes, "/link", f"/DEF:{AQUI / 'harness' / 'harness.def'}"], entorno_msvc())
    else:
        cc = busca("CC", ["cc", "clang", "gcc"])
        if not cc:
            raise Falta("a C compiler (cc, clang or gcc)")
        run([cc, "-O2", "-shared", "-fPIC", "-DNX_TRACE", "-o", dll, *fuentes])
    return dll


def kit() -> Path:
    """Sources (as git tracks them) plus build/: unzip it and pack.py works with nothing but Python."""
    hechos = [BUILD / n for n in ("player.exe", "core.wasm", "rom.bin", "harness.dll")]
    faltan = [p.name for p in hechos if not p.is_file()]
    if faltan:
        raise SystemExit(f"build these first: {', '.join(faltan)} (python build.py)")
    fuentes = subprocess.run(["git", "ls-files"], cwd=AQUI, capture_output=True, text=True, check=True).stdout.split()
    zp = AQUI / "dist" / f"nxed-player-{VERSION}.zip"
    zp.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
        for f in fuentes:
            z.write(AQUI / f, f"nxed-player-{VERSION}/{f}")
        for p in hechos:
            z.write(p, f"nxed-player-{VERSION}/build/{p.name}")
    return zp


PASOS = {"rom": rom, "windows": windows, "web": web, "harness": harness, "kit": kit}

if __name__ == "__main__":
    BUILD.mkdir(exist_ok=True)
    pedido = sys.argv[1:] or ["all"]
    if any(p not in PASOS and p != "all" for p in pedido):
        raise SystemExit(__doc__)
    todos = "all" in pedido
    for nombre in ("rom", "windows", "web", "harness") if todos else pedido:
        try:
            p = PASOS[nombre]()
            print(f"{nombre:8} {p.relative_to(AQUI)}  {p.stat().st_size // 1024} KB")
        except Falta as e:
            if not todos:
                raise SystemExit(f"{nombre}: needs {e}")
            print(f"{nombre:8} skipped: needs {e}")
