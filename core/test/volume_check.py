"""음량 확인: 기기 음량이 소리 크기에 그대로 나타나는지, 켤 때 볼륨 30으로 시작이 부팅음부터 적용되는지 여러 펌웨어에서 본다.
사용법: python core/test/volume_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)
firmware/samsung/의 공식 버전은 빈 저장장치에 설치해 가며 켠다."""
import concurrent.futures
import os
import shutil
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
import firmware
from t10c import L, ROM, T10, TPS
from t10store import Storage

UP, OK, DOWN = 0x08, 0x10, 0x80
LOUDEST, MUTE = -3, -1000
AMP = 12000                                   # 시험음의 진폭


class Player:
    def __init__(self, tmp, rom, start, clock=1798039800):
        self.store = Storage(tmp)
        self.faults = []
        self.m = m = T10(rom, trace=lambda k, a, v, pc, t: self.faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(self.store)
        L.t10_set_start_volume(m.m, start)
        L.t10_set_clock(m.m, clock)
        self.buf = np.zeros((65536, 2), np.int16)
        self.seen = []                        # 소리가 날 때의 코덱 음량
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        self.run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        self.run(6.3)

    def run(self, sec):
        got = [self.buf[:0].copy()]
        for _ in range(round(sec * 30)):      # 창과 같은 간격
            if self.m.run(TPS / 30) != "count":
                self.faults.append("멈춤")
            x = self.buf[:L.t10_play(self.m.m, self.buf.ctypes.data, len(self.buf))].copy()
            got.append(x)
            if len(x) and np.abs(x.astype(int)).max() > 20:
                self.seen.append(self.db())
        return np.concatenate(got).astype(int)

    def press(self, bit, settle):
        L.t10_touch(self.m.m, bit)
        self.run(0.1)
        L.t10_touch(self.m.m, 0)
        return self.run(settle)

    def db(self):
        return L.t10_volume(self.m.m, 0)

    def peak(self):
        x = self.run(0.2)
        return np.abs(x).max(0) if len(x) else np.zeros(2)

    def off(self):                            # 전원 스위치를 길게 눌러 끈다(볼륨 설정이 저장된다)
        L.t10_pin(self.m.m, 1, 28, 1)
        for _ in range(100):
            self.run(0.1)
            if not L.t10_reg(self.m.m, 0xF005A020) & 4:
                break
        else:
            self.faults.append("꺼지지 않음")
        self.close()

    def close(self):
        self.store.close()
        L.t10_free(self.m.m)
        self.m = None


def level(db):
    return 0 if db == MUTE else AMP * 10 ** ((db - LOUDEST) / 20)


def session(name, src):
    out = []

    def check(what, ok, note=""):
        out.append((ok, f"{name}: {what} {note}"))

    tmp = tempfile.mkdtemp(prefix="t10vol")
    try:
        music = os.path.join(tmp, "user", "Music")
        if src:
            rom = ROM
            for f in ("drive.state", "hidden.img"):
                shutil.copy(os.path.join(src, f), tmp)
        else:                                 # 공식 버전: 설치한 뒤 시험
            firmware.install(tmp, name)
            place = firmware.place(tmp, name)
            rom = os.path.join(tmp, "rom")
            shutil.copy(os.path.join(place, "rom"), rom)
            shutil.copy(os.path.join(place, "hidden.img"), tmp)
        os.makedirs(music, exist_ok=True)
        for n in range(3):                    # 10초짜리라 이어서 재생되도록 세 번 넣는다
            shutil.copy(os.path.join(HERE, "tone44.mp3"), os.path.join(music, f"tone{n}.mp3"))

        p = Player(tmp, rom, 30)
        check("볼륨 30으로 시작: 부팅음부터 최고", p.seen and set(p.seen) == {LOUDEST}, str(set(p.seen)))
        p.press(OK, 1.8)
        p.press(OK, 1.5)
        x = p.peak()
        check("볼륨 30으로 시작: 음악이 원음 크기", abs(x - AMP).max() < 200 and p.db() == LOUDEST, str(x))
        p.press(DOWN, 0.4)
        low, x = p.db(), p.peak()
        check("켠 뒤에는 볼륨 버튼이 그대로 작동", low < LOUDEST and abs(x - level(low)).max() < level(low) * 0.03, f"{low}dB {x}")
        if src:
            levels, wrong = 1, []
            for _ in range(35):
                p.press(DOWN, 0.2)
                db, x, want = p.db(), p.peak(), level(p.db())
                levels += 1
                if abs(x - want).max() > max(2, want * 0.03):
                    x = p.peak()              # 곡이 바뀌는 사이의 무음이었을 수 있다
                if abs(x - want).max() > max(2, want * 0.03):
                    wrong.append((db, x.tolist(), round(want)))
                if db == MUTE:
                    break
            check("한 단계씩 0까지: 소리 크기가 코덱 값대로", not wrong and db == MUTE and levels == 29, f"{levels}단계 {wrong[:3]}")
        p.off()
        check("오류 없이 실행", not p.faults, str(p.faults[:3]))

        p = Player(tmp, rom, 30, 1798040400)
        check("껐다 켜도 다시 30", p.seen and set(p.seen) == {LOUDEST}, str(set(p.seen)))
        p.press(OK, 1.8)
        p.press(OK, 1.5)
        check("다시 켠 뒤 음악도 최고", p.db() == LOUDEST, f"{p.db()}dB")
        p.off()
        check("오류 없이 실행", not p.faults, str(p.faults[:3]))

        p = Player(tmp, rom, 0, 1798041000)
        check("토글을 끄면 순정: 부팅음은 12", p.seen and p.seen[0] == -29 and set(p.seen) <= {-29, -24}, str(p.seen[:1]))     # 재생하다 껐으므로 부팅음 뒤에 음악이 볼륨 15(-24dB)로 이어진다
        p.press(OK, 1.8)
        p.press(OK, 1.5)
        check("토글을 끄면 순정: 30으로 껐어도 15로 시작", p.db() == -24, f"{p.db()}dB")
        p.close()
        check("오류 없이 실행", not p.faults, str(p.faults[:3]))
    except Exception as e:
        check("끝까지 실행", False, repr(e))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return out


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    jobs = [("data", src)]
    seen = set()
    for n in sorted(firmware.names()):        # 버전마다 하나씩
        v = firmware.split(n)[0]
        if v not in seen:
            seen.add(v)
            jobs.append((n, None))
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(4) as pool:
        for r in pool.map(session, *zip(*jobs)):
            for ok, text in r:
                bad += not ok
                print("OK  " if ok else "FAIL", text)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
