"""음량 확인: 기기 음량이 소리 크기에 그대로 나타나는지, 최고 볼륨 고정을 켜면 기기 음량과 상관없이 원음 크기인지 본다.
사용법: python core/test/volume_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)"""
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

UP, OK, DOWN = 0x08, 0x10, 0x80
LOUDEST, MUTE = -3, -1000
AMP = 12000                                   # 시험음의 진폭
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10vol")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        music = os.path.join(tmp, "user", "Music")
        os.makedirs(music)
        for n in range(3):                    # 10초짜리라 이어서 재생되도록 세 번 넣는다
            shutil.copy(os.path.join(HERE, "tone44.mp3"), os.path.join(music, f"tone{n}.mp3"))
        store = Storage(tmp)
        faults, why = [], set()
        m = T10(trace=lambda k, a, v, pc, t: faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        buf = np.zeros((65536, 2), np.int16)

        def run(sec):
            got = [buf[:0].copy()]
            for _ in range(round(sec * 30)):  # 창과 같은 간격
                why.add(m.run(TPS / 30))
                got.append(buf[:L.t10_play(m.m, buf.ctypes.data, len(buf))].copy())
            return np.concatenate(got).astype(int)

        def press(bit, settle):
            L.t10_touch(m.m, bit)
            run(0.1)
            L.t10_touch(m.m, 0)
            return run(settle)

        def peak():                           # 곡이 바뀌는 사이의 무음을 피해 가장 큰 값을 쓴다
            x = run(0.2)
            return np.abs(x).max(0) if len(x) else np.zeros(2)

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        press(OK, 1.8)
        press(OK, 1.5)
        for _ in range(30):
            if L.t10_volume(m.m, 0) == LOUDEST:
                break
            press(UP, 0.2)
        p = peak()
        check("기기 음량 최고: 원음 크기", abs(p - AMP).max() < 200, str(p))
        levels, wrong = 0, []
        x = np.zeros((0, 2), int)
        for _ in range(35):
            x = np.concatenate([x, press(DOWN, 0.2)])
            db = L.t10_volume(m.m, 0)
            p = peak()
            want = 0 if db == MUTE else AMP * 10 ** ((db - LOUDEST) / 20)
            levels += 1
            if abs(p - want).max() > max(2, want * 0.03):
                wrong.append((db, p.tolist(), round(want)))
            if db == MUTE:
                break
        check("기기 음량을 한 단계씩 0까지: 소리 크기가 코덱 값대로", not wrong and db == MUTE and levels > 20, f"{levels}단계 {wrong[:3]}")
        L.t10_set_full_volume(m.m, 1)
        run(0.1)
        p = peak()
        check("최고 볼륨 고정: 기기 음량이 0이어도 원음 크기", abs(p - AMP).max() < 200 and L.t10_volume(m.m, 0) == MUTE, str(p))
        press(UP, 0.3)
        p = peak()
        check("최고 볼륨 고정: 음량 버튼을 눌러도 그대로", abs(p - AMP).max() < 200 and L.t10_volume(m.m, 0) != MUTE, f"{p} 코덱 {L.t10_volume(m.m, 0)}dB")
        press(OK, 1.0)
        x = run(0.5)
        check("최고 볼륨 고정: 일시정지하면 조용함", not len(x) or not np.abs(x).max())
        press(OK, 2.0)
        L.t10_set_full_volume(m.m, 0)
        x = run(0.1)
        db = L.t10_volume(m.m, 0)
        p, want = peak(), AMP * 10 ** ((db - LOUDEST) / 20)
        check("고정을 끄면 기기 음량으로 돌아옴", abs(p - want).max() < max(2, want * 0.03), f"{p} 코덱 {db}dB")
        step = np.abs(np.diff(x, axis=0)).max()
        check("바뀔 때 튀지 않음(이웃한 샘플 차이가 원음 이하)", step < 2 * np.pi * 1000 / 44100 * AMP * 1.1, str(step))
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
