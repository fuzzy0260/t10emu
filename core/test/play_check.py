"""재생 확인: 시험음 두 곡(왼쪽 1000Hz, 오른쪽 440Hz)을 재생해 코덱으로 나가는 샘플의 음높이와 음량 값을 본다.
사용법: python core/test/play_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)
시험음은 이 프로젝트에서 만든 것이다: tone44.mp3(44.1kHz), tone48.mp3(48kHz), 각 10초."""
import os
import shutil
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core")]
from t10c import L, T10, TPS
from t10store import Storage

UP, OK, RIGHT = 0x08, 0x10, 0x40
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def tones(x, hz):
    """채널별 가장 센 주파수와 그 주변이 차지하는 비율"""
    r = []
    for c in (0, 1):
        n = len(x)
        f = np.abs(np.fft.rfft(x[:, c] * np.hanning(n))) ** 2
        k = int(f.argmax())
        r.append((k / n * hz, float(f[max(k - 4, 0):k + 5].sum() / max(f.sum(), 1e-9))))
    return r


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10play")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        shutil.copytree(os.path.join(src, "user"), os.path.join(tmp, "user"), ignore=shutil.ignore_patterns("*.mp3", "*.MP3", "*.wma", "*.ogg"))
        for f in ("tone44.mp3", "tone48.mp3"):
            shutil.copy(os.path.join(HERE, f), os.path.join(tmp, "user", "Music"))
        store = Storage(tmp)
        faults = []
        m = T10(trace=lambda k, a, v, pc, t: faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        why = set()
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
            return run(settle)

        def heard(name, x, rate):
            hz = L.t10_audio_hz(m.m)
            (a, pa), (b, pb) = tones(x, hz)
            check(name, abs(hz - rate) < rate * 0.001 and abs(a - 1000) < 2 and abs(b - 440) < 2 and min(pa, pb) > 0.999,
                  f"{hz}Hz: {a:.1f} / {b:.1f}, 순도 {min(pa, pb):.4f}")

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        press(OK, 1.8)
        press(OK, 2.0)
        x = run(1.0)
        heard("44.1kHz 곡의 음높이", x, 44100)
        check("진폭이 원본과 같음(12000)", abs(np.abs(x).max() - 12000) < 400, str(np.abs(x).max()))
        v = L.t10_volume(m.m, 0)
        press(UP, 0.8)
        check("음량 버튼: 코덱 값 1~2dB 증가", L.t10_volume(m.m, 0) == L.t10_volume(m.m, 1) and L.t10_volume(m.m, 0) - v in (1, 2), f"{v} -> {L.t10_volume(m.m, 0)}")
        press(OK, 1.0)
        x = run(0.5)
        check("일시정지: 소리 없음", len(x) == 0 or np.abs(x).max() == 0 or L.t10_volume(m.m, 0) == -1000)
        press(OK, 2.0)                        # 효과음이 끝난 뒤에 다시 시작한다
        heard("다시 재생", run(0.5), 44100)
        press(RIGHT, 2.0)
        heard("다음 곡(48kHz)의 음높이", run(1.0), 48000)
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
