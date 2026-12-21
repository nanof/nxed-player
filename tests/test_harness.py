"""The debugging side of the harness (Core.run_until, breakpoints, watches, state in the middle of a frame), on the demo.

What is used to debug a game on the core, tried on example/demo.asm: it needs the harness (python build.py harness) and sjasmplus.
"""
import ctypes as C
import random
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "harness")]
import rom  # noqa: E402
from harness import Core, Track, harness_path  # noqa: E402

pytestmark = pytest.mark.skipif(not (harness_path().is_file() and rom.sjasmplus()), reason="needs the harness (python build.py harness) and sjasmplus")


@pytest.fixture(scope="module")
def demo(tmp_path_factory):
    """(.nex, symbols) of the demo."""
    d = tmp_path_factory.mktemp("demo")
    subprocess.run([rom.sjasmplus(), "--nologo", "--msg=war", "--sym=demo.sym", str(ROOT / "example" / "demo.asm")], cwd=d, check=True)
    syms = {}
    for line in (d / "demo.sym").read_text().splitlines():
        name, _, value = line.partition(": EQU ")
        if value:
            syms[name] = int(value, 16)
    return d / "demo.nex", syms


def fresh(nex, keys: str = "") -> Core:
    n = Core(rom.rom())
    n.load(nex)
    n.clear_breaks()
    n.mode(True, True)
    n.keys(keys)
    return n


def ram(n: Core) -> bytes:
    return C.string_at(n.d.nx_state() + n.ram_offset(), 224 * 8192)


def test_pc_breakpoint(demo):
    nex, s = demo
    n = fresh(nex)
    n.break_pc(s["mueve"])
    p = n.run_until(100)
    assert p and p.reason == "pc" and p.pc == s["mueve"] == n.cpu.pc
    q = n.run_until(100)                                # goes on: the next turn of the loop, one frame later
    assert q and q.pc == s["mueve"] and q.frame == p.frame + 1
    n.break_pc(s["mueve"], on=False)
    assert n.run_until(5) is None and not n.mid_frame()


def test_breakpoint_with_page(demo):
    nex, s = demo
    n = fresh(nex)
    n.break_pc(s["mueve"], page=99)                     # $8000 is page 4: it does not fire
    assert n.run_until(20) is None
    n.break_pc(s["mueve"], page=4)
    assert n.run_until(20).pc == s["mueve"]


def test_watch_a_write(demo):
    nex, s = demo
    n = fresh(nex, "P")                                 # to the right: bx goes up 2 at a time
    before = int.from_bytes(n.peek(s["bx"], 2), "little")
    n.watch(s["bx"])
    p = n.run_until(100)
    assert p.reason == "write" and p.pc == s["mueve.x"] and p.addr == s["bx"]     # .x: ld (bx),hl
    assert p.value == (before + 2) & 255 == n.peek(s["bx"])[0]


def test_watch_a_read_and_ports(demo):
    nex, s = demo
    n = fresh(nex)
    n.watch(s["by"], write=False)
    p = n.run_until(100)
    assert p.reason == "read" and p.addr == s["by"]
    n.clear_breaks()
    n.watch_port(0x1F, 0xFF, 1)                         # the Kempston IN, in teclas:
    p = n.run_until(100)
    assert p.reason == "port" and p.addr & 0xFF == 0x1F and p.value == -1 and p.pc == s["teclas"]


def test_going_on_after_a_stop_is_like_not_stopping(demo):
    """Stopping in the middle of a frame, saving and going on (twice: as it is, and loading what was saved) gives the same RAM and
    picture as not stopping."""
    nex, s = demo
    total = 60
    a = fresh(nex, "P+Q")
    a.run_until(total)
    ref = (ram(a), a.image_crc(), a.registers())
    b = fresh(nex, "P+Q")
    b.watch(s["by"])
    p = b.run_until(total)
    assert p and b.mid_frame()
    done = b.frame
    state = b.save_state()
    b.clear_breaks()
    assert b.run_until(total - done) is None
    assert (ram(b), b.image_crc(), b.registers()) == ref
    c = fresh(nex)                                      # another core: everything comes from the saved state
    c.load_state(state)
    assert c.mid_frame()
    assert c.run_until(total - done) is None
    assert (ram(c), c.image_crc(), c.registers()) == ref


def test_without_drawing_or_sound_it_evolves_the_same(demo):
    nex, _ = demo
    rnd = random.Random(3)
    presses = [rnd.choice(["", "P", "O", "Q", "A", "SPACE", "P+SPACE", "O+Q"]) for _ in range(400)]

    def play(fast: bool) -> tuple:
        n = fresh(nex)
        if fast:
            n.mode(False, False)
        for i, k in enumerate(presses):                 # 4000 frames, keys every 10
            n.keys(k)
            n.run_until(9)
            if fast and i == len(presses) - 1:
                n.mode(True, False)                     # only the last one is drawn
            n.run_until(1)
        return ram(n), n.registers(), n.image_crc()

    slow, fast = play(False), play(True)
    assert slow[:2] == fast[:2]
    assert slow[2] == fast[2]                           # drawing only the last frame


def synthetic_nex(code: bytes) -> bytes:
    d = bytearray(512)
    d[:8], d[9], d[12:16], d[18 + 2] = b"NextV1.2", 1, bytes([0, 0xBF, 0, 0x80]), 1
    return bytes(d) + (code + b"\x18\xFE").ljust(0x4000, b"\0")


def test_halt_with_di_and_new_warning(tmp_path):
    (tmp_path / "h.nex").write_bytes(synthetic_nex(bytes([0xF3, 0x00, 0x76])))         # DI: NOP: HALT
    n = fresh(tmp_path / "h.nex")
    n.stop_on_halt_di()
    p = n.run_until(10)
    assert p.reason == "halt_di" and p.pc == 0x8003
    (tmp_path / "a.nex").write_bytes(synthetic_nex(bytes([0x00, 0xED, 0x91, 0x15, 0x81, 0x00])))   # NEXTREG $15,$81 (LoRes)
    n = fresh(tmp_path / "a.nex")
    n.stop_on_warning()
    p = n.run_until(10)
    assert p.reason == "warning" and p.pc == 0x8001 and (p.addr, p.value) == (0x15, 0x81)


def test_poke_and_registers(demo):
    nex, s = demo
    n = fresh(nex)
    n.run_until(5)
    n.watch(s["by"])
    n.poke(s["by"], 0x55)                               # the watch does not fire
    assert n.peek(s["by"]) == b"\x55"
    n.poke_phys(4, s["bx"] - 0x8000, b"\x34\x12")       # $8000 = page 4
    assert n.peek(s["bx"], 2) == b"\x34\x12"
    assert n.phys(4, s["bx"] - 0x8000, 2) == n.phys(2, s["bx"] - 0x8000 + 2 * 8192, 2) == b"\x34\x12"    # by page, or from further back
    assert n.registers(a=0x42)["a"] == 0x42
    assert n.pages()[:2] == [255, 255] and n.pages()[4] == 4


def test_history(tmp_path, demo):
    (tmp_path / "h.nex").write_bytes(synthetic_nex(bytes([0x06, 0x03, 0x10, 0xFE])))     # LD B,3: DJNZ $: JR $
    n = fresh(tmp_path / "h.nex")
    n.record_history()
    n.run_until(1)
    pcs = [pc for pc, _, _, _ in n.history(65536)[:6]]  # from the start: after that it is all the JR $
    assert pcs == [0x8000, 0x8002, 0x8002, 0x8002, 0x8004, 0x8004]
    assert n.history(1)[0][1] == 4                      # the 8K page in that slot
    state = n.save_state()
    n.load_state(state)
    assert n.history(10) == []                          # loading a state clears it
    n.record_history(False)
    n.run_until(1)
    assert n.history(10) == []
    nex, _ = demo                                       # the demo has interrupts: they are recorded with the interrupted PC
    n = fresh(nex)
    n.run_until(60)                                     # past the start, which runs with DI
    n.record_history()
    n.run_until(3)
    h = n.history(65536)
    i = next(k for k, e in enumerate(h) if e[2])
    assert h[i + 1][0] != (h[i][0] + 1) & 0xFFFF and not h[i + 1][2]


def test_breakpoint_with_condition_and_count(tmp_path):
    (tmp_path / "h.nex").write_bytes(synthetic_nex(bytes([0x06, 0x03, 0x10, 0xFE])))
    n = fresh(tmp_path / "h.nex")
    n.break_if(0x8002, "b", "=", 1)
    assert n.run_until(1).pc == 0x8002 and n.registers()["b"] == 1
    n = fresh(tmp_path / "h.nex")
    n.break_if(0x8002, times=2)                         # the second time it passes
    assert n.run_until(1).pc == 0x8002 and n.registers()["b"] == 2
    n = fresh(tmp_path / "h.nex")
    n.break_if(0x8002, "b", ">", 5)                     # never holds
    assert n.run_until(2) is None
    n = fresh(tmp_path / "h.nex")
    n.poke(0x9000, 7)
    n.break_if(0x8002, "byte", "=", 7, mem=0x9000, times=3)
    assert n.run_until(1).pc == 0x8002 and n.registers()["b"] == 1


def test_next_state(demo):
    nex, _ = demo
    n = fresh(nex)
    n.run_until(60)
    n.set_palette(2, 5, 0x1C7)
    assert n.palettes()[2][5] == 0x1C7
    assert n.ram()[4 * 8192:4 * 8192 + 64] == n.phys(4, 0, 64)
    assert len(n.sprites()) == 640 and len(n.patterns()) == 16384 and len(n.copper()) == 2048 and len(n.clip_windows()) == 16
    assert n.misc()["lines"] in (311, 312, 320)
    n.layers(0)                                         # with no layers only the fallback colour is left
    n.run_until(1)
    assert len(set(n.pixels()[i:i + 4] for i in range(0, 320 * 256 * 4, 4))) == 1
    n.layers()
    n.run_until(1)
    assert len(set(n.pixels()[i:i + 4] for i in range(0, 320 * 256 * 4, 4))) > 1


def test_zones(tmp_path):
    # $8000: LD HL,$9000: LD (HL),1: LD SP,$9002: PUSH HL: LD A,$22: LD ($9010),A: LD ($9010),A: JR $
    code = bytes([0x21, 0x00, 0x90, 0x36, 0x01, 0x31, 0x02, 0x90, 0xE5, 0x3E, 0x22, 0x32, 0x10, 0x90, 0x32, 0x10, 0x90, 0x18, 0xFE])
    (tmp_path / "z.nex").write_bytes(synthetic_nex(code))
    classes = bytearray(224 * 8192)
    classes[4 * 8192:4 * 8192 + 0x20] = b"\1" * 0x20         # $8000-$801F: game code (page 4)
    classes[4 * 8192 + 0x1000:4 * 8192 + 0x1004] = b"\1" * 4  # $9000-$9003: game code too
    classes[4 * 8192 + 0x1010] = 3                            # $9010: fixed table
    n = fresh(tmp_path / "z.nex")
    n.zones(bytes(classes))
    n.watch_zones()
    p = n.run_until(5)                                        # LD (HL),1: the game on its own code, no stop; PUSH HL, yes
    assert p.reason == "zone" and p.pc == 0x8008 and p.addr == 0x9001
    assert n.zone_info() == {"page": 4, "offset": 0x1001, "zone": "game", "writer": "game", "stack": True, "sp": 0x9001, "pc_page": 4}
    n.set_zone(4, 0x1000, 4, 0)
    p = n.run_until(5)
    assert p.reason == "zone" and p.pc == 0x800B and p.addr == 0x9010 and p.value == 0x22 and n.zone_info()["zone"] == "table"
    assert n.run_until(5) is None                             # the second one leaves the same byte: nothing is trodden on
    n.watch_zones(False)


def test_who_writes_the_palette(tmp_path):
    # NEXTREG $43,$10: NEXTREG $40,5: LD A,$E0: NEXTREG $41,A: CALL $8020 ... $8020: NEXTREG $41,$1C: RET
    code = bytes([0xED, 0x91, 0x43, 0x10, 0xED, 0x91, 0x40, 0x05, 0x3E, 0xE0, 0xED, 0x92, 0x41, 0xCD, 0x20, 0x80, 0x18, 0xFE])
    code = code.ljust(0x20, b"\0") + bytes([0xED, 0x91, 0x41, 0x1C, 0xC9])
    (tmp_path / "p.nex").write_bytes(synthetic_nex(code))
    n = fresh(tmp_path / "p.nex")
    n.record_palette_writers()
    n.run_until(2)
    q = n.palette_writers()
    assert q[(1, 5)] == [(0x800A, 4, q[(1, 5)][0][2], 1)]    # Layer 2 (selection 1), entry 5
    assert q[(1, 6)][0][:3] == (0x8020, 4, 0x8010)            # the next entry, from the routine: it returns to $8010
    assert n.palettes()[1][6] >> 1 == 0x1C


def test_a_track_replays_the_same_game(tmp_path, demo):
    nex, _ = demo
    rnd = random.Random(5)
    a = fresh(nex)
    track = Track.new(nex.read_bytes(), rom.rom())
    for _ in range(300):                                # 3000 frames: a new input every 10
        state = bytes(rnd.choice([0, 0, 1, 2, 4, 16]) if i in (5, 7) else 0 for i in range(8)) + bytes([rnd.choice([0, 1, 2, 8, 17])])
        track.frames += [state] * 10
    a.play_track(track)
    ref = (ram(a), a.image_crc(), a.registers())
    track.save(tmp_path / "t.nxr")
    assert (tmp_path / "t.nxr").stat().st_size < 32 + 11 * 300 + 1
    again = Track.load(tmp_path / "t.nxr")
    assert again == track
    again.check(nex.read_bytes(), rom.rom())
    with pytest.raises(ValueError):
        again.check(nex.read_bytes() + b"x", rom.rom())
    b = fresh(nex)
    b.play_track(again, frames=1000)                    # in two stretches, as a player that pauses
    assert b.frame == 1000
    b.play_track(again)
    assert (ram(b), b.image_crc(), b.registers()) == ref
    assert 49 < b.fps() < 61


@pytest.mark.skipif(not (ROOT / "build" / "player.exe").is_file(), reason="needs build/player.exe")
def test_the_exe_replays_a_track_as_the_harness(tmp_path, demo):
    """player.exe --test with a track: the C reader of the format and the input of the player, against the harness."""
    nex, _ = demo
    d = tmp_path / "pack"
    d.mkdir()
    (d / "demo.nex").write_bytes(nex.read_bytes())
    (d / "demo.toml").write_text((ROOT / "example" / "demo.toml").read_text(encoding="utf-8"), encoding="utf-8")
    subprocess.run([sys.executable, str(ROOT / "pack.py"), str(d / "demo.nex"), "--no-check"], check=True, capture_output=True)
    rnd = random.Random(8)
    track = Track.new(nex.read_bytes(), rom.rom())
    for _ in range(120):
        state = bytes(rnd.choice([0, 0, 1, 2, 4, 16]) if i in (5, 7) else rnd.choice([0, 0, 0, 3]) for i in range(8)) + bytes([rnd.choice([0, 1, 2, 8, 17])])
        track.frames += [state] * rnd.randint(1, 15)
    track.save(tmp_path / "t.nxr")
    a = fresh(nex)
    a.play_track(track)
    subprocess.run([str(d / "demo.exe"), "--test", str(len(track.frames)), str(tmp_path / "out.bin"), str(tmp_path / "t.nxr")], check=True, timeout=60)
    assert (tmp_path / "out.bin").read_bytes()[:320 * 256 * 4] == a.pixels()
    other = Track.new(nex.read_bytes() + b"x", rom.rom())
    other.frames = track.frames
    other.save(tmp_path / "other.nxr")
    r = subprocess.run([str(d / "demo.exe"), "--test", "10", str(tmp_path / "out2.bin"), str(tmp_path / "other.nxr")], timeout=60)
    assert r.returncode == 2                            # recorded with another .nex: it does not play


def test_port_ff_switched_off_and_pages_read(tmp_path):
    # DI; NEXTREG $82,$FE; LD A,$06; OUT ($FF),A; NEXTREG $82,$FF; OUT ($FF),A; LD A,($C000); NEXTREG $56,30; LD A,($C000)
    code = bytes([0xF3, 0xED, 0x91, 0x82, 0xFE, 0x3E, 0x06, 0xD3, 0xFF, 0xED, 0x91, 0x82, 0xFF, 0xD3, 0xFF,
                  0x3A, 0x00, 0xC0, 0xED, 0x91, 0x56, 30, 0x3A, 0x00, 0xC0])
    (tmp_path / "p.nex").write_bytes(synthetic_nex(code))
    n = fresh(tmp_path / "p.nex")
    n.record_page_reads()
    n.run_until(3)                                              # like the watches: run() does not look
    timex = [w for w in n.warnings() if w[0] == "modo Timex"]
    assert len(timex) == 1 and timex[0][4] == 0x800F          # only the OUT with port $FF switched on (NR $82 bit 0)
    assert not [w for w in n.warnings() if "NextReg" in w[0] or "puertos" in w[0]]
    assert n.page_reads() == [0, 4, 30]                         # $C000 with page 0, then 30; the code in page 4
    n.record_page_reads()
    assert n.page_reads() == []
    (tmp_path / "q.nex").write_bytes(synthetic_nex(bytes([0xF3, 0xED, 0x91, 0x82, 0x7F])))     # $7FFD... off: not emulated
    n = fresh(tmp_path / "q.nex")
    n.run(2)
    assert [w[0] for w in n.warnings()] == ["apaga puertos internos"]


def im2_nex(rewrite: bool) -> bytes:
    """IM 2 of the Next (NR $C0 = 1, I = $81: the vector at $8116 points to EI; RETI at $8020) and a loop with EI; with `rewrite`,
    the loop also writes NR $C0 again (what AY_NMI_WATCH does in the ports)."""
    loop = bytes([0xED, 0x91, 0xC0, 0x01]) if rewrite else b""
    code = bytearray(bytes([0xF3, 0x3E, 0x81, 0xED, 0x47, 0xED, 0x5E, 0xED, 0x91, 0xC0, 0x01]) + loop
                     + bytes([0xFB, 0x18, 0xFD - len(loop)]))
    code = code.ljust(0x20, b"\0") + bytes([0xFB, 0xED, 0x4D])
    code = code.ljust(0x116, b"\0") + bytes([0x20, 0x80])
    return synthetic_nex(bytes(code))


def test_what_the_nmi_menu_leaves(tmp_path):
    (tmp_path / "i.nex").write_bytes(im2_nex(False))
    n = fresh(tmp_path / "i.nex")
    n.run(2)
    a = n.interrupts(); n.run(20)
    assert n.interrupts() - a == 20                             # one a frame
    n.nmi(4)
    assert n.cpu.iff1 == n.cpu.iff2 == 0
    a = n.interrupts(); n.run(20)
    assert n.interrupts() - a == 5                              # one every 4 frames
    n.nmi(255)
    a = n.interrupts(); n.run(20)
    assert n.interrupts() - a == 0
    (tmp_path / "r.nex").write_bytes(im2_nex(True))             # writing NR $C0 wakes the controller up
    n = fresh(tmp_path / "r.nex")
    n.run(2)
    n.nmi(255)
    a = n.interrupts(); n.run(20)
    assert n.interrupts() - a == 19                             # all but the first: it was already lost when the loop wrote NR $C0
