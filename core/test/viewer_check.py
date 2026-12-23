"""사진과 텍스트 확인: 크기와 방식이 다른 JPEG와 CP949/UTF-16 텍스트를 만들어 넣고, 뷰어 화면을 본다.
사용법: python core/test/viewer_check.py [data 폴더]   (T10.RSC가 설치되어 있어야 한다. 사본에서 실행한다)"""
import os
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image, ImageChops, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, T10, TPS
from t10store import Storage

BACK, OK, RIGHT, DOWN, LEFT = 0x04, 0x10, 0x40, 0x80, 0x02
RED, GREEN, BLUE, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)
PICS = (("1.jpg", 320, 240, {}, 0), ("2.jpg", 240, 320, {}, 64), ("3.jpg", 1600, 1200, {}, 0),
        ("4.jpg", 640, 480, {"progressive": True}, 0), ("5.jpg", 300, 300, {"subsampling": 0}, 40))     # 끝 값: 위아래 검은 띠
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def picture(w, h):
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for i, c in enumerate((RED, GREEN, BLUE, WHITE)):
        d.rectangle([i % 2 * w // 2, i // 2 * h // 2, (i % 2 + 1) * w // 2, (i // 2 + 1) * h // 2], fill=c)
    return im


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10view")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        user = os.path.join(tmp, "user")
        for d in ("Pictures", "Texts"):
            os.makedirs(os.path.join(user, d))
        for name, w, h, how, _ in PICS:
            picture(w, h).save(os.path.join(user, "Pictures", name), quality=92, **how)
        text = "".join(f"{i}번째 줄입니다. 가나다라 ABC {i * i}\r\n" for i in range(1, 100))
        for name, code in (("a.txt", "cp949"), ("b.txt", "utf-16")):       # utf-16은 앞에 BOM이 붙는다
            with open(os.path.join(user, "Texts", name), "wb") as f:
                f.write(text.encode(code))
        store = Storage(tmp)
        faults, why = [], set()
        m = T10(trace=lambda k, a, v, pc, t: faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)

        def run(sec):
            why.add(m.run(sec * TPS))

        def press(bit, settle):
            L.t10_touch(m.m, bit)
            run(0.12)
            L.t10_touch(m.m, 0)
            run(settle)
            return compose(m)

        def near(im, x, y, c):
            return all(abs(a - b) < 24 for a, b in zip(im.getpixel((x, y)), c))

        run(1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(6.3)
        for _ in range(2):
            press(RIGHT, 1.2)
        press(OK, 2.5)
        for i, (name, w, h, how, band) in enumerate(PICS):
            im = press(DOWN if i else OK, 3.5)             # 눕혀 보는 화면이라 다음 사진이 아래 버튼이다
            ok = im.size == (240, 320) and near(im, 50, band + 30, BLUE) and near(im, 190, band + 30, RED) \
                and near(im, 50, 290 - band, WHITE) and near(im, 190, 250 - band, GREEN) and (not band or near(im, 50, band // 2, (0, 0, 0)))
            check(f"사진 {w}x{h} {' '.join(how)}", ok)
        for _ in range(2):
            press(BACK, 2.0)
        for _ in range(3):
            press(RIGHT, 1.4)
        press(OK, 2.0)
        press(OK, 2.0)
        box = (10, 80, 230, 280)
        a = press(OK, 3.0).crop(box)
        ink = np.array(a.convert("L"))
        check("CP949 텍스트가 나옴", 0.03 < (ink > 128).mean() < 0.3 and (ink < 16).mean() > 0.6, f"글자 비율 {(ink > 128).mean():.3f}")
        b = press(RIGHT, 1.5).crop(box)
        check("다음 쪽으로 넘어감", ImageChops.difference(a, b).getbbox() is not None)
        press(BACK, 2.0)
        press(DOWN, 1.0)
        press(OK, 3.0)
        c = press(RIGHT, 1.5).crop(box)
        check("UTF-16 텍스트 둘째 쪽이 CP949와 같음", ImageChops.difference(b, c).getbbox() is None)
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
