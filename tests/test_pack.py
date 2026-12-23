"""pack.py: settings, NEX header checks and what goes into the .exe and the page."""
import json
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import pytest

RAIZ = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RAIZ))
import pack  # noqa: E402
import rom  # noqa: E402


def nex(bancos=(2,), extra: dict | None = None) -> bytes:
    d = bytearray(512)
    d[:8], d[9], d[12:16] = b"NextV1.2", len(bancos), bytes([0, 0xBF, 0, 0x80])
    for b in bancos:
        d[18 + b] = 1
    for k, v in (extra or {}).items():
        d[k] = v
    return bytes(d) + b"\0" * (0x4000 * len(bancos))


def test_cabecera_buena():
    assert pack.valida_nex(nex()) == []
    assert pack.valida_nex(nex((5, 2, 0, 9))) == []


@pytest.mark.parametrize("datos, texto", [
    (b"hola" * 200, "not a NEX file"),
    (nex(extra={10: 1}), "loading screen"),
    (nex()[:-1], "shorter than its banks"),
    (nex(extra={140: 0x00, 141: 0x40}), "file handle"),
    (nex(extra={4: ord("V"), 5: ord("1"), 6: ord("."), 7: ord("3"), 153: 1}), "copper block"),
    (nex() + b"\0" * (5 << 20), "up to 4 MB"),
], ids=["no-nex", "pantalla", "corto", "fichero", "copper", "grande"])
def test_cabecera_que_no_vale(datos, texto):
    assert texto in " ".join(pack.valida_nex(datos))


def test_sin_fichero_de_ajustes(tmp_path):
    cfg = pack.lee_config(tmp_path / "Mi Juego 2.nex")
    assert (cfg["id"], cfg["title"], cfg["controls"], cfg["toggle"], cfg["itch"]) == ("mi-juego-2", "Mi Juego 2", [0xFF] * 8, "Symbol Shift", None)


def test_ajustes_y_alias_en_castellano(tmp_path):
    (tmp_path / "a.toml").write_text('[game]\ntitle = "A & B"\n[controls]\nleft = "o"\nfire = "SPACE"\nstart2 = "0"\n'
                                     '[labels]\ntoggle = ""\nfire = "JUMP"\n[itch]\nurl = "https://example.itch.io/a/purchase"\n', encoding="utf-8")
    cfg = pack.lee_config(tmp_path / "a.nex")
    assert cfg["controls"] == [0x51, 0xFF, 0xFF, 0xFF, 0x70, 0xFF, 0xFF, 0x40]
    assert (cfg["title"], cfg["toggle"], cfg["buttons"][0], cfg["itch"]["minutes"]) == ("A & B", "", "JUMP", 2)
    (tmp_path / "b.toml").write_text('[mando]\nizquierda = "O"\ninicio = "ENTER"\n[textos]\ncontroles = "x"\n[itch]\nurl = "https://e.io/x"\nminutos = 8\n',
                                     encoding="utf-8")
    cfg = pack.lee_config(tmp_path / "b.nex")
    assert (cfg["controls"][0], cfg["controls"][5], cfg["help"], cfg["itch"]["minutes"]) == (0x51, 0x60, "x", 8)


@pytest.mark.parametrize("texto", ['[controls]\nleft = "F1"\n', '[controls]\nfly = "O"\n', '[itch]\nurl = "http://e.io"\n', '[game]\nid = "Mal Id"\n'])
def test_ajustes_que_no_valen(tmp_path, texto):
    (tmp_path / "a.toml").write_text(texto, encoding="utf-8")
    with pytest.raises(pack.Malo):
        pack.lee_config(tmp_path / "a.nex")


def test_pie_del_exe():
    p = pack.pie("demo", "Título largo " * 10, b"N" * 100, b"R" * 16384, [0x51, 0x50])
    assert len(p) == 256 and p.startswith(b"NXED-PACK-1\0")
    assert struct.unpack_from("<III", p, 16) == (100, 16384, zlib.crc32(b"N" * 100))
    assert p[28:33] == b"demo\0" and p[60 + 63] == 0                  # el titulo se corta con su cero
    assert list(p[124:132]) == [0x51, 0x50] + [0xFF] * 6


@pytest.mark.skipif(not (RAIZ / "build" / "core.wasm").is_file(), reason="no build/core.wasm (python build.py web)")
def test_pagina():
    cfg = pack.lee_config(Path("x.nex"))
    cfg["title"] = "<b>&</b>"
    html = pack.pagina(cfg, nex(), b"\0" * 16384, {"url": "https://e.io", "minutes": 2, "text": "</script>"})
    assert not re.search(r"@[A-Z]+@", html)
    assert "<title>&lt;b>&amp;&lt;/b></title>" in html
    game = json.loads(re.search(r"const GAME = (\{.*?\}), ITCH = ", html).group(1))
    assert game["controls"] == [0xFF] * 8 and game["toggle"] == "Symbol Shift"
    assert "<\\/script>" in html


@pytest.mark.skipif(not ((RAIZ / "build" / "player.exe").is_file() and rom.sjasmplus()), reason="needs build/player.exe and sjasmplus")
def test_demo_de_punta_a_punta(tmp_path):
    subprocess.run([rom.sjasmplus(), "--nologo", "--msg=war", str(RAIZ / "example" / "demo.asm")], cwd=tmp_path, check=True)
    (tmp_path / "demo.toml").write_text((RAIZ / "example" / "demo.toml").read_text(encoding="utf-8"), encoding="utf-8")
    subprocess.run([sys.executable, str(RAIZ / "pack.py"), str(tmp_path / "demo.nex"), "--no-check"], check=True)
    exe, datos = (tmp_path / "demo.exe").read_bytes(), (tmp_path / "demo.nex").read_bytes()
    assert exe[-256:-256 + 12] == b"NXED-PACK-1\0" and exe[-256 - len(datos):-256] == datos
    assert "NXED Player demo" in (tmp_path / "demo.html").read_text(encoding="utf-8")



def numeros(texto, nombre):
    return [float(x.rstrip("f")) for x in re.search(nombre + r"[^=]*= *[\[{]([^\]}]*)", texto).group(1).split(",")]


def test_filtros_iguales_en_windows_y_en_la_pagina():
    c, html = (RAIZ / "windows" / "main.c").read_text(encoding="utf-8"), (RAIZ / "web" / "page.html").read_text(encoding="utf-8")
    assert numeros(c, "filter_gain") == numeros(html, "GAIN") and numeros(c, "filter_mask") == numeros(html, "MASK")
    nombres = re.findall(r'L"([^"]+)"', re.search(r"filter_names\[FILTERS\] = \{(.*?)\};", c).group(1))
    assert nombres == re.findall(r'<option value="\d">([^<]+)</option>', html)


@pytest.mark.skipif(not ((RAIZ / "build" / "player.exe").is_file() and rom.sjasmplus()), reason="needs build/player.exe and sjasmplus")
def test_filtros_crt_del_exe(tmp_path):
    """player.exe --look: sin filtro es el escalado de siempre; los demas oscurecen las lineas y la TV tiene las esquinas negras."""
    subprocess.run([rom.sjasmplus(), "--nologo", "--msg=war", str(RAIZ / "example" / "demo.asm")], cwd=tmp_path, check=True)
    subprocess.run([sys.executable, str(RAIZ / "pack.py"), str(tmp_path / "demo.nex"), "--no-check"], check=True)
    exe = str(tmp_path / "demo.exe")
    subprocess.run([exe, "--test", "50", str(tmp_path / "t.bin")], check=True, timeout=60)
    orig = (tmp_path / "t.bin").read_bytes()[:320 * 256 * 4]
    vistas = []
    for f in range(7):
        subprocess.run([exe, "--look", "50", str(f), "640", "512", str(tmp_path / "l.bin")], check=True, timeout=60)
        d = (tmp_path / "l.bin").read_bytes()
        assert len(d) == 640 * 512 * 4 + 8
        vistas.append(d[:-8])
    rgb = lambda b, x, y, w: b[(y * w + x) * 4:(y * w + x) * 4 + 3]
    assert all(rgb(vistas[0], x, y, 640) == rgb(orig, x // 2, y // 2, 320) for y in range(0, 512, 7) for x in range(0, 640, 5))
    luz = lambda b, y: sum(b[y * 640 * 4:(y + 1) * 640 * 4])
    for f in (1, 2, 3, 4):
        assert sum(luz(vistas[f], y) for y in range(0, 512, 2)) > sum(luz(vistas[f], y) for y in range(1, 512, 2))
    sin_alfa = lambda b: bytes(v for i, v in enumerate(b) if i % 4 != 3)
    assert sin_alfa(vistas[5]) == sin_alfa(vistas[0])  # Sharp a escala entera: el escalado de siempre (el alfa no se ve)
    w, h = 1792, 1434                                   # Sharp a 5,6x: cada punto entre los cuatro pixeles de origen que lo rodean
    subprocess.run([exe, "--look", "50", "5", str(w), str(h), str(tmp_path / "l.bin")], check=True, timeout=60)
    sh = (tmp_path / "l.bin").read_bytes()
    for y in range(0, h, 13):
        for x in range(0, w, 7):
            sx, sy = (x + .5) * 320 / w - .5, (y + .5) * 256 / h - .5
            vec = [rgb(orig, min(max(int(sx) + i, 0), 319), min(max(int(sy) + j, 0), 255), 320) for i in (0, 1) for j in (0, 1)]
            assert all(min(v[c] for v in vec) - 1 <= rgb(sh, x, y, w)[c] <= max(v[c] for v in vec) + 1 for c in range(3)), (x, y)
    px = lambda x, y: rgb(orig, min(max(x, 0), 319), min(max(y, 0), 255), 320)     # Scale2x a 2x: EPX tal cual
    for y in range(0, 256, 3):
        for x in range(0, 320, 2):
            e, b, h_, d, f = px(x, y), px(x, y - 1), px(x, y + 1), px(x - 1, y), px(x + 1, y)
            quiere = [d if d == b != f and d != h_ else e, f if b == f != d and f != h_ else e,
                      d if d == h_ != b and h_ != f else e, f if h_ == f != d and b != f else e]
            assert [rgb(vistas[6], 2 * x + i, 2 * y + j, 640) for j in (0, 1) for i in (0, 1)] == quiere, (x, y)
    subprocess.run([exe, "--look", "50", "3", "1280", "1024", str(tmp_path / "l.bin")], check=True, timeout=60)      # curva desde 2x
    tv = (tmp_path / "l.bin").read_bytes()
    assert rgb(tv, 0, 0, 1280) == b"\0\0\0" and rgb(tv, 1279, 1023, 1280) == b"\0\0\0"
    for f in (0, 5):                                    # sin borde: solo los 256x192 de dentro, a 2x
        subprocess.run([exe, "--look", "50", str(f), "512", "384", str(tmp_path / "l.bin"), "noborder"], check=True, timeout=60)
        nb = (tmp_path / "l.bin").read_bytes()
        assert len(nb) == 512 * 384 * 4 + 8
        assert all(rgb(nb, x, y, 512) == rgb(orig, 32 + x // 2, 32 + y // 2, 320) for y in range(0, 384, 5) for x in range(0, 512, 3)), f


def test_zip_del_exe(tmp_path):
    import zipfile
    e = tmp_path / "demo.exe"
    e.write_bytes(b"MZ" + bytes(range(256)) * 40)
    zp = pack.comprime(e)
    assert zp.name == "demo-windows.zip"
    with zipfile.ZipFile(zp) as z:
        assert z.namelist() == ["demo.exe"] and z.read("demo.exe") == e.read_bytes()
