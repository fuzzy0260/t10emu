"""음성 녹음과 길게 누르기 확인: 마이크로 시험음을 넣어 녹음하고, 저장된 MP3를 기기에서 다시 재생해 음높이를 잰다.
사용법: python core/test/record_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)"""
import os
import shutil
import sys
import tempfile

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from t10c import L, T10, TPS
from t10store import Storage

LEFT, UP, OK, RIGHT, DOWN = 0x02, 0x08, 0x10, 0x40, 0x80
KEY_EVENT = 0x2000D6DC                        # V3.06: 버튼 사건(번호, 종류). 1 누름, 3 뗌, 4 길게, 5 반복, 6 길게 누른 뒤 뗌
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10rec")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        os.makedirs(os.path.join(tmp, "user"))
        store = Storage(tmp)
        faults, keys, why, heard = [], [], set(), []
        fed = [0]

        def trace(k, a, v, pc, t):
            if k == "H":
                keys.append((m.reg(0), m.reg(1)))
            elif k in "XD":
                faults.append((k, hex(a), hex(pc)))

        m = T10(trace=trace)
        m.attach(store)
        L.t10_watch(m.m, KEY_EVENT)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        buf = np.zeros((65536, 2), np.int16)

        def run(sec):
            for _ in range(round(sec / 0.02)):
                if L.t10_recording(m.m):           # 1000Hz, 진폭 12000. 처음에 0.1초를 더 준다
                    hz = L.t10_audio_hz(m.m)
                    n = hz // 50 + 1 if fed[0] else hz // 10
                    x = 12000 * np.sin(2 * np.pi * 1000 * np.arange(fed[0], fed[0] + n) / hz)
                    fed[0] += n
                    x = np.stack([x, x], 1).astype("<i2")
                    L.t10_mic(m.m, x.ctypes.data, n)
                why.add(m.run(0.02 * TPS))
                n = L.t10_audio(m.m, buf.ctypes.data, len(buf))
                if n:
                    heard.append(buf[:n, 0].copy())

        def press(bit, settle, hold=0.12):
            L.t10_touch(m.m, bit)
            run(hold)
            L.t10_touch(m.m, 0)
            run(settle)

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        for _ in range(5):
            press(RIGHT, 1.3)
        press(OK, 2.0)
        keys.clear()
        press(DOWN, 1.0, hold=1.2)
        kinds = [k for b, k in keys if b == 6]
        check("길게 누르면 반복됨", kinds[:3] == [1, 4, 5] and kinds[-1] == 6 and kinds.count(5) >= 2, str(kinds))
        for _ in range(4):                         # 어디로 갔든 목록 맨 위로
            press(UP, 0.8)
        press(DOWN, 1.0)
        press(OK, 2.0)
        check("녹음 전에는 마이크를 읽지 않음", fed[0] == 0)
        press(OK, 7.0)
        check("녹음 중", L.t10_recording(m.m) == 1)
        press(OK, 3.0)                             # 정지하면 바로 들어 볼지 묻는다. 기본은 "아니요"이고, 답할 때까지 입력은 열려 있다
        press(LEFT, 1.0)
        heard.clear()
        press(OK, 4.0)
        check("녹음이 끝나면 마이크를 놓음", L.t10_recording(m.m) == 0)
        x = np.concatenate(heard).astype(float) if heard else np.zeros(1)
        x = x[-32768 - 22050:-22050]
        hz = L.t10_audio_hz(m.m)
        f = np.abs(np.fft.rfft(x * np.hanning(len(x)))) if len(x) == 32768 else np.zeros(9)
        i = int(f.argmax())
        pure = (f[max(i - 3, 0):i + 4] ** 2).sum() / max((f ** 2).sum(), 1)
        check("녹음을 다시 재생한 소리", abs(i * hz / 32768 - 1000) < 3 and pure > 0.99, f"{i * hz / 32768:.1f}Hz 순도 {pure:.4f} 진폭 {abs(x).max():.0f}")
        store.close()
        p = os.path.join(tmp, "user", "Recorded Files", "VCE_001.MP3")
        size = os.path.getsize(p) if os.path.exists(p) else 0
        check("PC 폴더에 저장됨", 80000 < size < 150000, f"{size}바이트")
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
