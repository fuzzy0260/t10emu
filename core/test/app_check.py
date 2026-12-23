"""Windows 앱(win/build/t10emu.exe) 확인: 임시 폴더에서 실제 창을 띄우고 창 메시지로 조작해 설치, 버튼, 스위치, 크기, 미니 모드, 이어서 시작을 본다.
사용법: python core/test/app_check.py [그림을 남길 폴더]   (먼저 win\\build.bat. firmware/samsung/의 V3.06 MSC, V3.07 MSC zip 필요. 다른 t10emu 창은 닫고 돌린다)"""
import ctypes as C
import ctypes.wintypes as T
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
u, g, P = C.windll.user32, C.windll.gdi32, C.c_void_p
u.SetProcessDpiAwarenessContext(P(-4))
for f, res, args in ((u.GetWindowDC, P, [P]), (u.ReleaseDC, C.c_int, [P, P]), (g.CreateCompatibleDC, P, [P]), (g.CreateCompatibleBitmap, P, [P, C.c_int, C.c_int]), (g.SelectObject, P, [P, P]),
                     (g.DeleteObject, C.c_int, [P]), (g.DeleteDC, C.c_int, [P]), (u.PrintWindow, C.c_int, [P, P, C.c_uint]), (g.GetDIBits, C.c_int, [P, P, C.c_uint, C.c_uint, P, P, C.c_uint]),
                     (u.FindWindowW, P, [C.c_wchar_p, C.c_wchar_p]), (u.PostMessageW, C.c_int, [P, C.c_uint, C.c_size_t, C.c_ssize_t]), (u.GetWindowRect, C.c_int, [P, P]),
                     (u.GetWindowTextW, C.c_int, [P, C.c_wchar_p, C.c_int]), (u.GetWindowThreadProcessId, C.c_uint, [P, P])):
    f.restype, f.argtypes = res, args
M_MINI, M_CYCLE, M_SIZE, M_FW = 107, 103, 200, 300
BUTTON = {"power": 1, "hold": 3, "left": 2, "back": 4, "up": 8, "ok": 16, "menu": 32, "right": 64, "down": 128}
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note, flush=True)


class App:
    def __init__(self, d):
        self.p = subprocess.Popen([os.path.join(d, "t10emu.exe"), "--log"], cwd=d)
        self.h, self.x = None, 1.0
        for _ in range(100):
            time.sleep(0.1)
            h, pid = u.FindWindowW("t10emu", None), T.DWORD()
            if h and u.GetWindowThreadProcessId(h, C.byref(pid)) and pid.value == self.p.pid:
                self.h = h
                break

    def title(self):
        b = C.create_unicode_buffer(300)
        u.GetWindowTextW(self.h, b, 300)
        return b.value

    def wait(self, f, t=25):
        end = time.time() + t
        while time.time() < end and not f():
            time.sleep(0.05)
        return f()

    def msg(self, m, w=0, l=0):
        u.PostMessageW(self.h, m, w, l)

    def key(self, k, hold=0.1, after=1.0):
        self.msg(0x100, k, 1)
        time.sleep(hold)
        self.msg(0x101, k, -0x3FFFFFFF)
        time.sleep(after)

    def at(self, name):
        """버튼 한가운데의 창 좌표"""
        y, x = np.nonzero(MAP == BUTTON[name])
        i = len(x) // 2
        k = self.shot().shape[1] / MAP.shape[1]
        return int(np.median(x) * k) | int(np.median(y[x == int(np.median(x))] if (x == int(np.median(x))).any() else y) * k) << 16

    def shot(self, name=None):
        r = T.RECT()
        u.GetWindowRect(self.h, C.byref(r))
        w, h = r.right - r.left, r.bottom - r.top
        dc = u.GetWindowDC(self.h)
        m = g.CreateCompatibleDC(dc)
        b = g.CreateCompatibleBitmap(dc, w, h)
        old = g.SelectObject(m, b)
        u.PrintWindow(self.h, m, 2)
        info = (C.c_uint32 * 10)(40, w, -h & 0xFFFFFFFF, 1 | 32 << 16)
        buf = C.create_string_buffer(w * h * 4)
        g.SelectObject(m, old)
        g.GetDIBits(dc, b, 0, h, buf, info, 0)
        g.DeleteObject(b)
        g.DeleteDC(m)
        u.ReleaseDC(self.h, dc)
        a = np.frombuffer(buf, np.uint8).reshape(h, w, 4)[..., 2::-1].astype(int)
        if name and OUT:
            Image.fromarray(a.astype(np.uint8)).save(os.path.join(OUT, name + ".png"))
        return a

    def area(self, a, name):
        """그림에서 버튼 자리의 평균 밝기"""
        k = np.array(Image.fromarray((MAP == BUTTON[name]).astype(np.uint8)).resize((a.shape[1], a.shape[0]), 0)) > 0
        return a[k].mean()

    def close(self):
        self.msg(0x10)
        return self.p.wait(30)


with open(os.path.join(ROOT, "design", "assets", "layout.json"), encoding="utf-8") as f:
    LAYOUTS = json.load(f)["scales"]
LAYOUT = LAYOUTS["x1"]
MAP = np.array(Image.open(os.path.join(ROOT, "design", "assets", "x1", "button_map.png")).convert("L"))
OUT = sys.argv[1] if len(sys.argv) > 1 else None


def screen(a):
    s, k = LAYOUT["screen"], a.shape[1] / MAP.shape[1]
    return a[int(s["y"] * k) + 2:int((s["y"] + s["h"]) * k) - 2, int(s["x"] * k) + 2:int((s["x"] + s["w"]) * k) - 2]


def main(d):
    exe = os.path.join(ROOT, "win", "build", "t10emu.exe")
    zips = [p for v in ("V306MSC", "V307MSC") for p in glob.glob(os.path.join(ROOT, "firmware", "samsung", f"*{v}*.zip"))]
    if not os.path.exists(exe) or len(zips) < 2:
        print("건너뜀: win\\build.bat로 앱을 만들고 firmware/samsung/에 공식 zip을 넣어야 합니다")
        return
    shutil.copy(exe, d)
    os.makedirs(os.path.join(d, "firmware"))
    os.makedirs(os.path.join(d, "음악", "Music"))
    for p in zips:
        shutil.copy(p, os.path.join(d, "firmware"))
    for f in ("track1.mp3", "tone44.mp3"):
        shutil.copy(os.path.join(HERE, f), os.path.join(d, "음악", "Music"))
    with open(os.path.join(d, "t10emu.ini"), "w", encoding="utf-16") as f:
        f.write(f"[player]\nmusic={os.path.join(d, '음악')}\nsize=100\nresume=1\n")
    a = App(d)
    try:
        check("창이 뜨고 V3.06을 설치함", a.wait(lambda: a.title() == "t10emu - V3.06 MSC"), a.title())
        time.sleep(9)
        s = a.shot("main")
        check("메인 화면과 버튼 불", screen(s).std() > 20 and min(a.area(s, b) for b in ("left", "ok", "menu", "down")) > 12, f"{screen(s).std():.0f} " + " ".join(f"{a.area(s, b):.0f}" for b in ("left", "ok", "menu", "down")))
        p = a.at("right")
        a.msg(0x201, 1, p)
        time.sleep(0.7)
        t = a.shot("pressed")
        a.msg(0x202, 0, p)
        time.sleep(0.8)                          # 메뉴는 뗄 때 움직인다
        v = a.shot()
        check("누른 버튼만 불이 꺼짐", a.area(t, "right") < a.area(s, "right") * 0.9 and abs(a.area(t, "left") - a.area(s, "left")) < 2 and np.abs(screen(v) - screen(s)).mean() > 5, f"{a.area(s, 'right'):.1f} -> {a.area(t, 'right'):.1f}")
        for _ in range(3):                       # 길게 누르면 여러 칸을 가므로 첫 메뉴가 보일 때까지 돌아온다
            a.key(0x25)
            if np.abs(screen(a.shot())[:60] - screen(s)[:60]).mean() < 8:
                break
        p = a.at("ok")
        for _ in range(2):
            a.msg(0x201, 1, p)
            time.sleep(0.1)
            a.msg(0x202, 0, p)
            time.sleep(1.2)
        check("마우스로 재생하고 창 제목에 곡명", a.wait(lambda: a.title().startswith("▶ "), 3), a.title())
        p = a.at("hold")
        a.msg(0x201, 1, p)
        a.msg(0x202, 0, p)
        time.sleep(0.8)
        h = a.shot("hold")
        a.key(0x0D)
        check("홀드 스위치", a.title().startswith("▶ ") and np.abs(h[:, -80:] - s[:, -80:]).max() > 20)
        a.key(ord("H"))
        a.key(0x0D)
        check("홀드를 풀면 일시정지됨", a.wait(lambda: a.title().startswith("Ⅱ "), 3), a.title())
        a.msg(0x111, M_MINI)
        time.sleep(0.5)
        m = a.shot("mini")
        check("미니 모드", m.shape[:2] == (328, 248) and m[4:-4, 4:-4].std() > 20, str(m.shape))
        def lcd(k):                              # 유리 반사가 덮지 않는 화면 왼쪽 아래. 가로 0~100, 세로 100~320 점
            b, r = a.shot("size%g" % k), LAYOUTS["x%g" % k]["screen"]
            return b.shape, b[r["y"] + int(100 * k):r["y"] + int(320 * k), r["x"]:r["x"] + int(100 * k)]
        a.msg(0x111, M_SIZE)
        time.sleep(1)
        one = lcd(1)[1]
        for i, k in ((3, 2), (2, 1.5)):
            a.msg(0x111, M_SIZE + i)
            time.sleep(1)
            shape, b = lcd(k)
            n = [np.minimum(((np.arange(int(c * k)) + 0.5) / k).astype(int), c - 1) for c in (220, 100)]
            check(f"{k}배에서 점이 섞이지 않음", b.std() > 20 and np.array_equal(b, one[n[0]][:, n[1]]), str(shape))
        a.msg(0x111, M_SIZE)
        was = a.title()
        log = os.path.join(d, "t10emu.log")
        check("종료", a.close() == 0)
        a = App(d)
        check("이어서 시작", a.wait(lambda: a.title() == was, 5), a.title())
        a.key(ord("P"), hold=3.5)
        o = a.shot("off")
        check("전원 끄기: 화면과 불이 꺼짐", a.title() == "t10emu - V3.06 MSC" and screen(o).std() < 8 and a.area(o, "ok") < 12, f"{screen(o).std():.1f} {a.area(o, 'ok'):.1f}")
        a.key(ord("P"), hold=0.3)
        check("짧게 누르면 켜지지 않음", screen(a.shot()).max() < 60)
        a.key(ord("P"), hold=1.0)
        time.sleep(7)
        check("다시 켜기", screen(a.shot()).std() > 20)
        a.msg(0x111, M_FW)                       # 목록의 첫 번째: V3.07 MSC Chaplin
        check("UI 바꾸기", a.wait(lambda: a.title() == "t10emu - V3.07 MSC Chaplin", 30), a.title())
        time.sleep(9)
        c = a.shot("chaplin")
        check("바뀐 화면", np.abs(screen(c) - screen(s)).mean() > 10)
        check("종료 2", a.close() == 0)
        with open(os.path.join(d, "t10emu.ini"), encoding="utf-16") as f:
            check("고른 것이 저장됨", "ui=T10V307MSC_Chaplin" in f.read())
        with open(log, encoding="utf-8") as f:
            pace = [x.strip()[9:] for x in f if "[pace]" in x]
        print("     ", pace[-1] if pace else "")
    finally:
        if a.p.poll() is None:
            a.p.kill()
            a.p.wait()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    tmp = tempfile.mkdtemp(prefix="t10app")
    try:
        main(tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(bad > 0)
