"""동영상 확인: 시험 화면(색 막대)과 1000Hz 소리가 든 SVI와 WMV를 각각 재생해 화면, 프레임 수, 소리, 일시정지, 끝까지 재생을 본다.
사용법: python core/test/video_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)
video.svi는 ffmpeg로 만든 320x240 15fps 8초 MPEG-4 Simple Profile + MP3 파일이고,
video.wmv는 같은 화면을 Windows 코덱으로 만든 WMV3 Simple Profile + WMA 파일이다. 두 파일을 동시에 확인한다."""
import os
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, T10, TPS
from t10store import Storage

BACK, OK, RIGHT = 0x04, 0x10, 0x40
BARS = [(255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255)]
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main(name):
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10vid")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        os.makedirs(os.path.join(tmp, "user", "Video"))
        shutil.copy(os.path.join(HERE, name), os.path.join(tmp, "user", "Video"))
        store = Storage(tmp)
        faults, why, heard, frames, odd = [], set(), [], [], []

        def trace(k, a, v, pc, t):
            if k in "XD":
                faults.append((k, hex(a), hex(pc)))
            elif k == "V" and a in (3, 5):                  # 프레임 하나를 푼 결과(3 = SVI, 5 = WMV): 0 = I, 1 = P, 음수 = 오류
                frames.append((t / TPS, v))
            elif k == "G":
                odd.append(hex(a))

        m = T10(trace=trace)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        buf = np.zeros((65536, 2), np.int16)

        def run(sec):
            for _ in range(round(sec / 0.05)):
                why.add(m.run(0.05 * TPS))
                n = L.t10_audio(m.m, buf.ctypes.data, len(buf))
                if n:
                    heard.append(buf[:n, 0].copy())

        def press(bit, settle):
            L.t10_touch(m.m, bit)
            run(0.12)
            L.t10_touch(m.m, 0)
            run(settle)

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        press(RIGHT, 1.5)
        press(OK, 2.5)
        t0 = time.perf_counter()
        press(OK, 5.0)
        speed = 5.12 / (time.perf_counter() - t0)
        n, span = len(frames), frames[-1][0] - frames[0][0] if frames else 0
        check("프레임을 풀었음", n > 50 and all(v in (0, 1) for _, v in frames), f"{n}개")
        rate = [t for t, _ in frames][-30:]
        fps = 29 / (rate[-1] - rate[0]) if len(rate) == 30 else 0
        check("프레임 속도", 14 < fps < 16, f"초당 {fps:.1f}")
        im = np.array(compose(m)).astype(int)          # 기기를 눕혀 보므로 색 막대는 위에서 아래로 놓인다
        x = 160
        got = [tuple(int(c) for c in np.median(im[54 * i + 15:54 * i + 45, x - 40:x + 40].reshape(-1, 3), 0)) for i in range(6)]
        err = max(abs(a - b) for g, w in zip(got, BARS) for a, b in zip(g, w))
        check("색 막대의 색과 위치", err <= 12, f"최대 차이 {err}")
        s = np.concatenate(heard).astype(float)[-32768:]
        hz = L.t10_audio_hz(m.m)
        f = np.abs(np.fft.rfft(s * np.hanning(len(s))))
        i = int(f.argmax())
        pure = (f[max(i - 3, 0):i + 4] ** 2).sum() / max((f ** 2).sum(), 1)
        check("소리", abs(i * hz / 32768 - 1000) < 3 and pure > 0.99, f"{i * hz / 32768:.1f}Hz 순도 {pure:.4f}")
        press(OK, 0.5)
        n = len(frames)
        run(1.0)
        check("일시정지", len(frames) == n)
        press(OK, 2.0)                                 # 다시 여는 데 1초쯤 걸린다
        check("다시 재생", len(frames) > n + 5)
        run(6.0)                                       # 끝나면 처음부터 다시 튼다
        t = [x for x, _ in frames]
        total = next((k for k in range(100, len(t)) if t[k] - t[k - 1] > 0.5), 0)
        check("빠짐없이 끝까지 재생하고 반복", total == 120, f"한 바퀴 {total}개 (원본 120개)")
        check("모르는 화면 복사 동작 없음", not odd, str(odd[:3]))
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        print(f"재생 중 속도: 실제 기기의 {speed:.1f}배")
        store.close()
        if os.environ.get("SHOT"):
            compose(m).save(os.environ["SHOT"] + name[-3:] + ".png")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    if "FILE" in os.environ:
        sys.exit(main(os.environ["FILE"]))
    todo = [(f, subprocess.Popen([sys.executable, *sys.argv], env={**os.environ, "FILE": f}, stdout=subprocess.PIPE))
            for f in ("video.svi", "video.wmv")]
    total = 0
    for f, p in todo:
        print(f"[{f}]\n" + p.communicate()[0].decode("utf-8"), end="")
        total += p.returncode
    sys.exit(total)
