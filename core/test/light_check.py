"""조명 확인: 버튼 불이 서서히 켜지는지, 설정의 밝기 조절과 화면 꺼짐이 백라이트에 나타나는지 본다.
사용법: python core/test/light_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)"""
import os
import shutil
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, T10, TPS
from t10store import Storage

LEFT, BACK, UP, OK, MENU, RIGHT, DOWN = 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
FULL = 16 << 8
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def session(src, script):
    """새 사본으로 메인 메뉴까지 켜고 script(m, run, press)를 돌린다."""
    tmp = tempfile.mkdtemp(prefix="t10light")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        store = Storage(tmp)
        faults = []
        m = T10(trace=lambda k, a, v, pc, t: faults.append((k, hex(a))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)

        def run(sec):
            if m.run(sec * TPS) != "count":
                faults.append("멈춤")

        def press(*bits):
            for b in bits:
                L.t10_touch(m.m, b)
                run(0.12)
                L.t10_touch(m.m, 0)
                run(1.2)

        script(m, run, press)
        store.close()
        check("오류 없이 실행", not faults, str(faults[:3]))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def top(m, press):
    """목록의 첫 줄로 옮긴다. 기기는 마지막으로 고른 줄을 기억한다."""
    for _ in range(8):
        r, g, b = compose(m).convert("RGB").getpixel((200, 60))
        if r > 180 and g < 60 and b < 80:
            break
        press(DOWN)


def display(m, press):
    """메인 메뉴에서 설정 > 화면 설정"""
    press(LEFT, OK)
    top(m, press)
    press(DOWN, DOWN, OK)
    top(m, press)


def start(m, run):
    run(1.2)
    L.t10_pin(m.m, 1, 28, 0)
    run(6.3)


def brightness(m, run, press):
    run(0.4)
    check("켜자마자는 백라이트가 꺼져 있음", L.t10_backlight(m.m) == 0)
    seen = []
    for _ in range(40):
        run(0.05)
        seen.append(L.t10_light(m.m, OK))
    L.t10_pin(m.m, 1, 28, 0)
    run(5.1)
    up = 0.05 * sum(0 < x < FULL for x in seen)
    check("버튼 불이 펌웨어가 정한 1초 동안 켜짐", seen == sorted(seen) and seen[0] == 0 and seen[-1] == FULL and 0.9 <= up <= 1.05, f"{up:.2f}초")
    L.t10_touch(m.m, OK)
    run(0.1)
    down = L.t10_light(m.m, OK), L.t10_light(m.m, UP)
    L.t10_touch(m.m, 0)
    run(0.5)
    half = L.t10_light(m.m, OK)
    run(0.8)
    check("누른 버튼은 바로 꺼지고 떼면 서서히 켜짐", down == (0, FULL) and 0 < half < FULL and L.t10_light(m.m, OK) == FULL, f"{down} {half}")
    press(BACK)
    display(m, press)
    press(DOWN, OK)                                    # 밝기 조절
    got = [L.t10_backlight(m.m)]
    for bit in (UP, DOWN):
        for _ in range(10):
            press(bit)
            if L.t10_backlight(m.m) != got[-1]:
                got.append(L.t10_backlight(m.m))
    # 데이터시트의 30mA 눈금: 10단계가 26.7mA, 0단계가 8.55mA
    table = [8550, 9450, 10500, 11850, 13350, 15300, 16650, 19050, 21450, 23850, 26700]
    check("밝기 조절이 백라이트 전류로 나타남", got[0] in table and got == table[table.index(got[0]):] + table[-2::-1], f"{got[0]} -> {max(got)} -> {got[-1]} uA")


def screen_off(m, run, press):
    start(m, run)
    display(m, press)
    press(OK, UP, UP, OK)                              # 화면 꺼짐 > 15초 (지금 값이 처음 값인 1분이라고 본다)
    on = L.t10_backlight(m.m)
    fade = []
    for _ in range(1100):
        run(0.01)
        fade.append([L.t10_light(m.m, 1 << b) for b in range(1, 8)])
    part = [f for f in fade if 0 < max(f) and min(f) < FULL]
    check("버튼 불이 한꺼번에 펌웨어가 정한 0.4초 동안 꺼짐", 36 <= len(part) <= 41 and all(min(f) == max(f) for f in part) and part == sorted(part, reverse=True), f"{len(part) / 100}초")
    keys = L.t10_light(m.m, OK), L.t10_backlight(m.m)
    check("버튼 불이 화면보다 먼저 꺼짐", keys == (0, on), str(keys))
    run(7)
    off = L.t10_backlight(m.m)
    press(DOWN)
    check("15초 뒤 화면이 꺼지고 만지면 켜짐", on > 0 and off == 0 and L.t10_backlight(m.m) == on, f"{on} -> {off} -> {L.t10_backlight(m.m)} uA")
    check("버튼 불도 다시 켜짐", L.t10_light(m.m, OK) == FULL)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    session(src, brightness)
    session(src, screen_off)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
