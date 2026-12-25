"""bench가 재생할 사례를 만든다: 부팅, 메뉴, 형식별 음악, 동영상.
사용법: python core/bench/make_cases.py <출력 폴더> [data 폴더 [사례 이름...]]
사례에는 펌웨어와 그 메모리가 들어 있으므로 Git에 넣지 않는다. t10_save의 형식이 바뀌면 다시 만든다."""
import ctypes as C
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core")]
from t10c import L, ROM, T10, TPS
from t10store import Storage

L.t10_save.restype, L.t10_save.argtypes = C.c_void_p, [C.c_void_p, C.POINTER(C.c_uint32)]
L.t10_buf_free.argtypes = [C.c_void_p]
UP, OK, RIGHT, MENU, DOWN, BACK = 0x08, 0x10, 0x40, 0x20, 0x80, 0x04
T = os.path.join(ROOT, "core", "test")
DNSE = [(MENU, 1.0), (DOWN, 0.7), (OK, 1.0), (DOWN, 0.7), (DOWN, 0.7), (OK, 1.5)]
CASES = {       # 이름: (파일, 넣을 폴더, 기록 전에 누를 버튼, 기록하는 동안 누를 버튼, 초)
    "boot": (None, "Music", None, [], 7.5),
    "menu": (None, "Music", [], [(RIGHT, 0.7), (RIGHT, 0.7), (RIGHT, 0.7), (OK, 1.0), (DOWN, 0.6), (DOWN, 0.6), (OK, 1.0), (BACK, 0.8)], 8),
    "mp3": ("tone44.mp3", "Music", [(OK, 1.8), (OK, 1.5)], [], 6),
    "mp3dnse": ("tone44.mp3", "Music", [(OK, 1.8), (OK, 1.0)] + DNSE, [], 3),
    "ogg": ("fmt4.ogg", "Music", [(OK, 1.8), (OK, 1.5)], [], 5),
    "wma": ("fmt5.wma", "Music", [(OK, 1.8), (OK, 1.5)], [], 5),
    "aac": ("fmt1.aac", "Music", [(OK, 1.8), (OK, 1.5)], [], 5),
    "svi": ("video.svi", "Video", [(RIGHT, 1.5), (OK, 2.5), (OK, 1.5)], [], 5),
    "cold-mp3": ("tone44.mp3", "Music", None, [(OK, 1.8), (OK, 1.5)] + DNSE, 17),       # 저장 상태가 없어 32비트에서도 쓸 수 있다
    "cold-wmv": ("video.wmv", "Video", None, [(RIGHT, 1.5), (OK, 2.5), (OK, 1.5)], 16),
    "wmv": ("video.wmv", "Video", [(RIGHT, 1.5), (OK, 2.5), (OK, 1.5)], [], 5),
}


def one(name, out, src):
    song, where, before, during, sec = CASES[name]
    tmp = tempfile.mkdtemp(prefix="t10bench")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        os.makedirs(os.path.join(tmp, "user", where))
        if song:
            shutil.copy(os.path.join(T, song), os.path.join(tmp, "user", where))
        store = Storage(tmp)
        rec = None

        def request(ud, drive, write, lba, n, buf):
            r = Storage.request(store, ud, drive, write, lba, n, buf)
            if rec is not None:
                rec.append(struct.pack("<4I", drive | write << 1, lba, n, 0) + (b"" if write else C.string_at(buf, n * 512)))
            return r
        store.request = request
        m = T10()
        m.attach(store)
        events, t = [], 0

        def run(s):
            for _ in range(round(s * 50)):
                m.run(TPS // 50)
                L.t10_audio(m.m, None, 65536)

        def pin(port, bit, level, at=0):
            L.t10_pin(m.m, port, bit, level)
            events.append((at, port, bit, level))
        snap = b""
        if before is None:                     # 처음부터. 기록에 맞게 시계는 맞추지 않는다
            rec = []
            for port, bit in ((1, 28), (1, 27), (0, 20)):
                pin(port, bit, 1)
            run(1.2)
            pin(1, 28, 0, 1200)
            run(6.3)
            t = 7.5
        else:
            L.t10_set_clock(m.m, 1798039800)
            for port, bit in ((1, 28), (1, 27), (0, 20)):
                pin(port, bit, 1)
            run(1.2)
            pin(1, 28, 0)
            run(6.3)
            for b, s in before:
                L.t10_touch(m.m, b)
                run(0.12)
                L.t10_touch(m.m, 0)
                run(s)
            n = C.c_uint32()
            p = L.t10_save(m.m, C.byref(n))
            snap = C.string_at(p, n.value)
            L.t10_buf_free(p)
            events, rec = [], []
        for b, s in during:
            for v, d in ((b, 0.12), (0, s)):
                L.t10_touch(m.m, v)
                events.append((round(t * 1000), 9, v, 0))
                run(d)
                t += d
        run(sec - t)
        rom = open(ROM, "rb").read()
        ev, disk = b"".join(struct.pack("<4I", *e) for e in events), b"".join(rec)
        rec = None
        with open(os.path.join(out, name), "wb") as f:
            f.write(b"T10BENCH" + struct.pack("<6I", len(rom), len(snap), len(ev), len(disk), store.sectors, round(sec * 1000)) + rom + snap + ev + disk)
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    out, src = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "data")
    if "CASE" in os.environ:
        one(os.environ["CASE"], out, src)
        sys.exit()
    os.makedirs(out, exist_ok=True)
    if len(sys.argv) > 3:
        CASES = {n: CASES[n] for n in sys.argv[3:]}
    ps = [(n, subprocess.Popen([sys.executable, *sys.argv], env={**os.environ, "CASE": n})) for n in CASES]
    bad = [n for n, p in ps if p.wait()]
    print("실패: " + ", ".join(bad) if bad else f"사례 {len(ps)}개")
    sys.exit(bool(bad))
