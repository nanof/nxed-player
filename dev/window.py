"""Abre el .exe al fondo (sin foco y en silencio), le manda teclas solo a su ventana y captura solo su contenido.

    python dev/window.py juego.exe carpeta 5 ENTER@1 ENTER@3 RIGHT@6-8 F5@7 ...
                                                            (segundos de la captura final; TECLA@desde[-hasta], en segundos)
"""
import ctypes as C
import subprocess
import sys
import time
from ctypes import wintypes as T
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parents[1] / "harness")]
from harness import save_png  # noqa: E402

u, g = C.WinDLL("user32"), C.WinDLL("gdi32")
u.SetProcessDpiAwarenessContext(C.c_void_p(-4))
for f, r, a in ((u.GetDC, T.HDC, [T.HWND]), (g.CreateCompatibleDC, T.HDC, [T.HDC]), (g.CreateCompatibleBitmap, T.HBITMAP, [T.HDC, C.c_int, C.c_int]),
                (g.SelectObject, T.HGDIOBJ, [T.HDC, T.HGDIOBJ]), (u.PrintWindow, T.BOOL, [T.HWND, T.HDC, T.UINT]),
                (g.GetDIBits, C.c_int, [T.HDC, T.HBITMAP, T.UINT, T.UINT, C.c_void_p, C.c_void_p, T.UINT]), (g.DeleteObject, T.BOOL, [T.HGDIOBJ]),
                (g.DeleteDC, T.BOOL, [T.HDC]), (u.ReleaseDC, C.c_int, [T.HWND, T.HDC]), (u.PostMessageW, T.BOOL, [T.HWND, T.UINT, T.WPARAM, T.LPARAM])):
    f.restype, f.argtypes = r, a
VK = {"ENTER": 13, "SPACE": 32, "LEFT": 37, "UP": 38, "RIGHT": 39, "DOWN": 40, "TAB": 9, "ESC": 27, "PAUSE": 19, **{f"F{i}": 111 + i for i in range(1, 13)}}


def ventana_de(pid: int) -> int:
    hallada = []

    @C.WINFUNCTYPE(T.BOOL, T.HWND, T.LPARAM)
    def mira(h, _):
        p = T.DWORD()
        u.GetWindowThreadProcessId(h, C.byref(p))
        if p.value == pid and u.IsWindowVisible(h):
            hallada.append(h)
        return True
    for _ in range(100):
        u.EnumWindows(mira, 0)
        if hallada:
            return hallada[0]
        time.sleep(.05)
    raise SystemExit("no sale la ventana")


def captura(h: int, path: Path) -> tuple[int, int]:
    r = T.RECT()
    u.GetClientRect(h, C.byref(r))
    w, a = r.right, r.bottom
    dc = u.GetDC(h)
    m = g.CreateCompatibleDC(dc)
    b = g.CreateCompatibleBitmap(dc, w, a)
    g.SelectObject(m, b)
    u.PrintWindow(h, m, 3)          # solo el contenido de esa ventana, este o no tapada
    cab = (C.c_uint32 * 10)(40, w, -a & 0xFFFFFFFF, 1 | 32 << 16)
    px = C.create_string_buffer(w * a * 4)
    g.GetDIBits(m, b, 0, a, px, cab, 0)
    g.DeleteDC(m)
    g.DeleteObject(b)
    u.ReleaseDC(h, dc)
    d = bytearray(px.raw)
    d[0::4], d[2::4] = d[2::4], d[0::4]
    d[3::4] = b"\xff" * (w * a)
    save_png(path, bytes(d), w, a)
    return w, a


def main() -> None:
    exe, out, dura = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]), float(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    cosas = []
    for t in sys.argv[4:]:
        k, _, cuando = t.partition("@")
        a, _, b = cuando.partition("-")
        if k == "FOTO":
            cosas.append((float(a), "foto", a))
        else:
            v = VK.get(k) or ord(k)
            cosas += [(float(a), 0x100, v), (float(b) if b else float(a) + .15, 0x101, v)]
    delante = u.GetForegroundWindow()
    p = subprocess.Popen([exe, "--background"])
    try:
        h, t0 = ventana_de(p.pid), time.time()
        for t, m, v in sorted(cosas + [(dura, "foto", "final")], key=lambda c: c[0]):
            time.sleep(max(0, t0 + t - time.time()))
            if m == "foto":
                print(v, captura(h, out / f"{v}.png"))
            else:
                u.PostMessageW(h, m, v, 1 if m == 0x100 else 0xC0000001)
        print("foco intacto" if u.GetForegroundWindow() != h and delante != h else "HA ROBADO EL FOCO")
        u.PostMessageW(h, 0x10, 0, 0)
        print("sale con", p.wait(5))
    finally:
        if p.poll() is None:
            p.kill()


if __name__ == "__main__":
    main()
