"""T10을 창에서 켠다. 처음이면 data/user/에 T10.RSC를 넣고 한 번 켜서 설치한다(README 참고).
사용법: python tools/play.py [-d data] [-x 2] [-r T10.ROM]

방향키 = 상하좌우, Enter = 확인, Backspace = 뒤로, M = 메뉴(재생 화면에서 DNSe 등). 화면 아래 터치 패드를 마우스로 누르거나 끌어도 된다.
기기가 음성 녹음을 하는 동안에만 PC의 기본 마이크를 연다(-M이면 쓰지 않고 무음으로 녹음).
소리는 sounddevice가 설치되어 있으면 나온다(-m이면 끔). 창을 닫으면 기기에서 바뀐 내용을 사용자 폴더에 반영한다."""
import argparse
import collections
import os
import sys
import time
import tkinter as tk

import numpy as np
from PIL import Image, ImageTk

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, ROM, T10, TPS
from t10store import Storage

LEFT, BACK, UP, OK, MENU, RIGHT, DOWN = 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
KEYS = {"Left": LEFT, "Right": RIGHT, "Up": UP, "Down": DOWN, "Return": OK, "BackSpace": BACK, "m": MENU, "M": MENU}
PAD = [("뒤로", BACK, 0, 0), ("▲", UP, 0, 1), ("메뉴", MENU, 0, 2), ("◀", LEFT, 1, 0), ("확인", OK, 1, 1), ("▶", RIGHT, 1, 2), ("▼", DOWN, 2, 1)]
STEP = 1 / 30
RATES = (8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000)
FULL_DB = -3                                  # 기기에서 음량을 끝까지 올렸을 때의 코덱 값. PC에서는 이것을 원음 크기로 본다


class Sound:
    """코덱으로 나가는 샘플을 PC로 재생한다. 샘플 속도마다 출력을 하나씩 열어 두고 바뀌면 옮겨 간다."""
    AHEAD = 0.12                              # 쌓아 두는 양(초)

    def __init__(self, sd):
        self.sd = sd
        self.out = {}                         # 속도 -> [출력, 남은 블록들, 남은 프레임 수]
        self.rate = None
        self.underruns = 0
        self.buf = np.zeros((65536, 2), np.int16)
        for r in (44100, 22050):              # 여는 데 0.5초쯤 걸리므로 자주 쓰는 것은 미리 연다
            self.line(r)

    def fill(self, line, data, frames):
        """출력 장치가 부른다."""
        pos = 0
        while pos < frames and line[1]:
            b = line[1][0]
            n = min(len(b), frames - pos)
            data[pos:pos + n] = b[:n]
            pos += n
            if n == len(b):
                line[1].popleft()
            else:
                line[1][0] = b[n:]
        line[2] -= pos
        if pos < frames:
            data[pos:] = 0
            self.underruns += line[3]
            line[3] = False

    def line(self, rate):
        if rate not in self.out:
            line = [None, collections.deque(), 0, False]
            line[0] = self.sd.OutputStream(samplerate=rate, channels=2, dtype="int16", latency=0.05,
                                           callback=lambda data, frames, t, status: self.fill(line, data, frames))
            line[0].start()
            self.out[rate] = line
        return self.out[rate]

    def pump(self, m):
        """새 샘플을 옮기고, 목표보다 많이(+) 또는 적게(-) 쌓인 시간을 초로 돌려준다. 소리가 없으면 0."""
        n = L.t10_audio(m.m, self.buf.ctypes.data, len(self.buf))
        if not n:
            if self.rate:
                self.out[self.rate][3] = False         # 재생이 끝난 것이므로 바닥나도 끊김이 아니다
            return 0
        hz = L.t10_audio_hz(m.m)
        if self.rate:
            self.out[self.rate][3] = False
        self.rate = min(RATES, key=lambda r: abs(r - hz))
        line = self.line(self.rate)
        if line[2] <= 0:
            pad = int(self.AHEAD * self.rate)
            line[1].append(np.zeros((pad, 2), np.int16))
            line[2] += pad
        db = [L.t10_volume(m.m, c) for c in (0, 1)]
        gain = np.array([10 ** (min(v - FULL_DB, 0) / 20) for v in db], np.float32)
        line[1].append((self.buf[:n] * gain).astype(np.int16))
        line[2] += n
        line[3] = True
        return line[2] / self.rate - self.AHEAD

    def close(self):
        for line in self.out.values():
            line[0].close()


class Mic:
    """기기가 녹음하는 동안만 PC 마이크를 열어 샘플을 넘긴다."""
    def __init__(self, sd):
        self.sd = sd
        self.line = None
        self.failed = False                   # 이번 녹음에서 열지 못했음

    def pump(self, m):
        if not L.t10_recording(m.m):
            self.close()
            self.failed = False
            return
        if self.line is None and not self.failed:
            self.blocks = collections.deque()
            rate = min(RATES, key=lambda r: abs(r - L.t10_audio_hz(m.m)))
            try:
                self.line = self.sd.InputStream(samplerate=rate, channels=1, dtype="int16", latency=0.05,
                                                callback=lambda data, frames, t, status: self.blocks.append(data.copy()))
                self.line.start()
            except Exception as e:            # 마이크가 없거나 Windows가 막음
                print("마이크를 열 수 없어 무음으로 녹음합니다:", e)
                self.line = None
                self.failed = True
                return
            self.give(m, np.zeros((rate // 10, 1), np.int16))         # 끊기지 않도록 조금 쌓아 둔다
        while self.line and self.blocks:
            self.give(m, self.blocks.popleft())

    def give(self, m, mono):
        both = np.repeat(mono, 2, axis=1)
        L.t10_mic(m.m, both.ctypes.data, len(both))

    def close(self):
        if self.line:
            self.line.close()
            self.line = None


class App:
    def __init__(self, data, scale, sound=None, rom=ROM, mic=None):
        self.sound = sound
        self.mic = mic
        self.root = tk.Tk()
        self.root.title("YP-T10")
        self.scale = scale
        self.view = tk.Label(self.root, bg="black", bd=0)
        self.view.grid(row=0, column=0, columnspan=3)
        self.pad = {}                         # 위젯 -> 버튼
        self.finger = 0                       # 마우스가 누르고 있는 버튼
        for text, bit, r, c in PAD:
            b = tk.Label(self.root, text=text, relief="raised", padx=8, pady=8)
            b.grid(row=r + 1, column=c, sticky="nsew")
            self.pad[b] = bit
            b.bind("<ButtonPress-1>", self.slide)
            b.bind("<B1-Motion>", self.slide)
            b.bind("<ButtonRelease-1>", lambda e: self.point(0))
        for c in range(3):
            self.root.columnconfigure(c, weight=1)
        self.release = {}                     # 키 반복은 뗌과 누름을 번갈아 보내므로 뗌을 잠깐 미룬다
        self.root.bind("<KeyPress>", self.key_down)
        self.root.bind("<KeyRelease>", self.key_up)
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.held = 0
        self.store = Storage(data)
        self.m = T10(rom)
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

    def slide(self, e):
        """손가락처럼 지나가는 버튼으로 옮겨 간다. 버튼 사이의 빈 곳에서는 뗀 것으로 본다."""
        self.point(self.pad.get(self.root.winfo_containing(e.x_root, e.y_root), 0))

    def point(self, bit):
        if bit != self.finger:
            old, self.finger = self.finger, bit
            self.held = self.held & ~old | bit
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
        if self.mic:
            self.mic.pump(self.m)
        while self.done < time.perf_counter() - self.start and time.perf_counter() - t0 < 0.1:
            why = self.m.run(STEP / 2 * TPS)
            self.done += STEP / 2
            if why != "count":
                self.stopped = why
                self.root.title(f"YP-T10 - 멈춤: {why}")
                print(why, self.m.state())
                break
        if self.sound:                        # 소리 장치의 속도에 천천히 맞춘다
            self.start += max(-0.002, min(0.002, self.sound.pump(self.m) * 0.05))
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
        self.stopped = "closed"
        if self.sound:
            self.sound.close()
        if self.mic:
            self.mic.close()
        n = self.store.close()
        print("사용자 폴더에 반영한 변경:", n if n >= 0 else f"실패 ({n}). 다음에 켤 때 다시 시도하려면 data 폴더를 그대로 두세요")
        self.root.destroy()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser()
    ap.add_argument("-d", default=os.path.join(ROOT, "data"))
    ap.add_argument("-x", type=int, default=2)
    ap.add_argument("-r", default=ROM, help="펌웨어 (T10.ROM 또는 T10J.ROM)")
    ap.add_argument("-m", action="store_true", help="소리 끄기")
    ap.add_argument("-M", action="store_true", help="마이크 쓰지 않기")
    a = ap.parse_args()
    snd = mic = None
    if not a.m or not a.M:
        try:
            import sounddevice
            mic = None if a.M else Mic(sounddevice)
            snd = None if a.m else Sound(sounddevice)
        except (ImportError, OSError) as e:
            print("소리 없이 켭니다:", e)
    app = App(a.d, a.x, snd, a.r, mic)
    app.tick()
    app.root.mainloop()
