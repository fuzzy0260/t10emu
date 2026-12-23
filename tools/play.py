"""T10을 창에서 켠다. 처음이면 data/user/에 T10.RSC를 넣고 한 번 켜서 설치한다(README 참고).
사용법: python tools/play.py [-d data] [-x 2]

방향키 = 상하좌우, Enter = 확인, Backspace = 뒤로, M = 메뉴(추정). 화면 아래 버튼을 마우스로 눌러도 된다.
창을 닫으면 기기에서 바뀐 내용을 사용자 폴더에 반영한다."""
import argparse
import os
import sys
import time
import tkinter as tk

from PIL import Image, ImageTk

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, T10, TPS
from t10store import Storage

LEFT, BACK, UP, OK, MENU, RIGHT, DOWN = 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
KEYS = {"Left": LEFT, "Right": RIGHT, "Up": UP, "Down": DOWN, "Return": OK, "BackSpace": BACK, "m": MENU, "M": MENU}
PAD = [("뒤로", BACK, 0, 0), ("▲", UP, 0, 1), ("메뉴", MENU, 0, 2), ("◀", LEFT, 1, 0), ("확인", OK, 1, 1), ("▶", RIGHT, 1, 2), ("▼", DOWN, 2, 1)]
STEP = 1 / 30


class App:
    def __init__(self, data, scale):
        self.root = tk.Tk()
        self.root.title("YP-T10")
        self.scale = scale
        self.view = tk.Label(self.root, bg="black", bd=0)
        self.view.grid(row=0, column=0, columnspan=3)
        for text, bit, r, c in PAD:
            b = tk.Label(self.root, text=text, relief="raised", padx=8, pady=8)
            b.grid(row=r + 1, column=c, sticky="nsew")
            b.bind("<ButtonPress-1>", lambda e, bit=bit: self.touch(bit, True))
            b.bind("<ButtonRelease-1>", lambda e, bit=bit: self.touch(bit, False))
        for c in range(3):
            self.root.columnconfigure(c, weight=1)
        self.release = {}                     # 키 반복은 뗌과 누름을 번갈아 보내므로 뗌을 잠깐 미룬다
        self.root.bind("<KeyPress>", self.key_down)
        self.root.bind("<KeyRelease>", self.key_up)
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.held = 0
        self.store = Storage(data)
        self.m = T10()
        self.m.attach(self.store)
        t = time.time()
        L.t10_set_clock(self.m.m, int(t) + time.localtime(t).tm_gmtoff)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(self.m.m, port, bit, 1)
        self.power_held = True
        self.start = time.perf_counter()
        self.done = 0.0                       # 실행한 에뮬레이션 시간(초)
        self.stopped = None

    def touch(self, bit, down):
        self.held = self.held | bit if down else self.held & ~bit
        L.t10_touch(self.m.m, self.held)

    def key_down(self, e):
        bit = KEYS.get(e.keysym)
        if bit:
            if bit in self.release:
                self.root.after_cancel(self.release.pop(bit))
            self.touch(bit, True)

    def key_up(self, e):
        bit = KEYS.get(e.keysym)
        if bit:
            self.release[bit] = self.root.after(30, lambda: (self.release.pop(bit, None), self.touch(bit, False)))

    def tick(self):
        if self.stopped:
            return
        t0 = time.perf_counter()
        behind = t0 - self.start - self.done
        if behind > 0.25:                     # PC가 느리면 따라잡지 않고 늦춘다
            self.start += behind - STEP
        while self.done < time.perf_counter() - self.start and time.perf_counter() - t0 < 0.1:
            why = self.m.run(STEP / 2 * TPS)
            self.done += STEP / 2
            if why != "count":
                self.stopped = why
                self.root.title(f"YP-T10 - 멈춤: {why}")
                print(why, self.m.state())
                break
        if self.power_held and self.done > 1.2:
            L.t10_pin(self.m.m, 1, 28, 0)
            self.power_held = False
        im = compose(self.m)
        if im:
            self.photo = ImageTk.PhotoImage(im.resize((im.width * self.scale, im.height * self.scale), Image.NEAREST))
            self.view.config(image=self.photo)
        wait = STEP - (time.perf_counter() - t0)
        self.root.after(max(1, int(wait * 1000)), self.tick)

    def close(self):
        n = self.store.close()
        self.stopped = "closed"
        print("사용자 폴더에 반영한 변경:", n if n >= 0 else f"실패 ({n}). 다음에 켤 때 다시 시도하려면 data 폴더를 그대로 두세요")
        self.root.destroy()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser()
    ap.add_argument("-d", default=os.path.join(ROOT, "data"))
    ap.add_argument("-x", type=int, default=2)
    a = ap.parse_args()
    app = App(a.d, a.x)
    app.tick()
    app.root.mainloop()
