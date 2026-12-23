"""터치 확인: 설치가 끝난 저장소의 사본으로 켜서 메뉴까지 가고, 버튼으로 화면이 기대대로 바뀌는지 본다.
사용법: python core/test/touch_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다)"""
import os
import shutil
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from PIL import ImageChops
from screen import compose
from t10c import L, T10, TPS
from t10store import Storage

LEFT, BACK, OK, RIGHT, DOWN, UP = 0x02, 0x04, 0x10, 0x40, 0x80, 0x08
CLOCK = 1798039800                            # 2026-12-23 15:30
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10touch")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        shutil.copytree(os.path.join(src, "user"), os.path.join(tmp, "user"))
        store = Storage(tmp)
        m = T10()
        m.attach(store)
        L.t10_set_clock(m.m, CLOCK)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)
        why = []

        def run(sec):
            why.append(m.run(sec * TPS))

        def press(bit, settle=1.8):
            L.t10_touch(m.m, bit)
            run(0.12)
            L.t10_touch(m.m, 0)
            run(settle)
            return compose(m).convert("RGB")

        def rows(a, b, box):                  # 두 화면에서 달라진 픽셀 비율
            d = ImageChops.difference(a.crop(box), b.crop(box)).convert("L").point(lambda v: 255 if v > 24 else 0)
            return d.histogram()[255] / (d.width * d.height)

        def red(im, y):                       # 선택 줄(빨간 막대)인지
            r, g, b = im.getpixel((200, y))
            return r > 180 and g < 60 and b < 80

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        title = (30, 10, 230, 70)
        music = compose(m).convert("RGB")
        settings = press(LEFT)
        check("왼쪽: 메뉴 항목이 바뀜", rows(music, settings, title) > 0.3)
        lst = press(OK)
        for _ in range(8):                    # 기기는 마지막으로 고른 줄을 기억한다. 첫 줄로 옮겨 놓고 시작한다
            if red(lst, 60):
                break
            lst = press(DOWN, 1.0)
        check("확인: 설정 목록, 첫 줄 선택", red(lst, 60) and not red(lst, 89))
        down = press(DOWN, 1.0)
        check("아래: 둘째 줄 선택", red(down, 89) and not red(down, 60))
        up = press(UP, 1.0)
        check("위: 첫 줄로 돌아옴", red(up, 60) and not red(up, 89))
        back = press(BACK)
        check("뒤로: 설정 메뉴로 돌아옴", rows(settings, back, title) < rows(music, back, title) / 2)
        again = press(RIGHT)
        check("오른쪽: 음악으로 돌아옴", rows(music, again, title) < rows(settings, again, title) / 2)
        check("켜져 있으면 버튼 불이 모두 켜짐", L.t10_lights(m.m) == 0xFE, hex(L.t10_lights(m.m)))
        wrong = []
        for bit in (LEFT, BACK, UP, OK, 0x20, RIGHT, DOWN):
            L.t10_touch(m.m, bit)
            run(0.1)
            if L.t10_lights(m.m) != 0xFE & ~bit:
                wrong.append((hex(bit), hex(L.t10_lights(m.m))))
            L.t10_touch(m.m, 0)
            run(0.6)
        check("누르고 있는 버튼의 불만 꺼짐", not wrong, str(wrong))
        run(10)
        dark = L.t10_lights(m.m)
        press(BACK)
        check("가만히 두면 꺼지고 만지면 다시 켜짐", dark == 0 and L.t10_lights(m.m) == 0xFE, f"{dark:#x} {L.t10_lights(m.m):#x}")
        check("시계가 흐름", L.t10_clock(m.m) >= CLOCK + 17)
        check("오류 없이 실행", all(w == "count" for w in why), str(set(why)))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
