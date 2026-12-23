"""표본화율 확인: 8~48kHz로 만든 시험음(왼쪽 1000Hz, 오른쪽 440Hz)을 MP3, AAC, OGG, WMA로 재생하고, 마지막 48kHz 곡에서 DNSe를 바꿔 본다.
사용법: python core/test/rate_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)
시험음 rate1~rate7은 ffmpeg로 만든 것이고, 파일 이름의 숫자가 표본화율이다."""
import os
import shutil
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), HERE]
from play_check import tones
from t10c import L, T10, TPS
from t10store import Storage

OK, MENU, RIGHT, DOWN = 0x10, 0x20, 0x40, 0x80
SONGS = ("rate1_8000.mp3", "rate2_32000.mp3", "rate3_44100.mp3", "rate4_48000.mp3", "rate5_48000.aac", "rate6_48000.ogg", "rate7_48000.wma")
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10rate")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        music = os.path.join(tmp, "user", "Music")
        os.makedirs(music)
        for f in SONGS:
            shutil.copy(os.path.join(HERE, f), music)
        store = Storage(tmp)
        faults, why = [], set()
        m = T10(trace=lambda k, a, v, pc, t: faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        buf = np.zeros((65536, 2), np.int16)

        def run(sec):
            got = []
            while sec > 1e-9:
                why.add(m.run(min(sec, 0.5) * TPS))
                sec -= 0.5
                got.append(buf[:L.t10_audio(m.m, buf.ctypes.data, len(buf))].copy())
            return np.concatenate(got).astype(float)

        def press(bit, settle):
            L.t10_touch(m.m, bit)
            run(0.12)
            L.t10_touch(m.m, 0)
            run(settle)

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        press(OK, 1.8)
        press(OK, 2.0)
        for i, f in enumerate(SONGS):
            if i:
                press(RIGHT, 2.0)
            x = run(0.5)
            hz = L.t10_audio_hz(m.m)
            (a, pa), (b, pb) = tones(x, hz) if len(x) else ((0, 0), (0, 0))
            want = int(f[6:-4])
            check(f"{f[-3:].upper()} {want / 1000:g}kHz", abs(hz - want) < want * 0.001 and abs(len(x) * 2 - want) < want * 0.03
                  and abs(a - 1000) < 3 and abs(b - 440) < 3 and min(pa, pb) > 0.996, f"{hz}Hz, {a:.1f} / {b:.1f}, 순도 {min(pa, pb):.4f}")
        flat = np.sqrt((x ** 2).mean(0))
        press(MENU, 1.0)
        press(DOWN, 0.7)
        press(OK, 1.0)
        for _ in range(2):
            press(DOWN, 0.7)
        press(OK, 1.5)
        x = run(0.5)
        db = 20 * np.log10(np.maximum(np.sqrt((x ** 2).mean(0)), 1) / flat)
        check("48kHz에서 DNSe 락: 1000Hz와 440Hz가 크게 줄어듦", all(-14 < d < -5 for d in db), f"{db[0]:.1f} / {db[1]:.1f} dB")
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
