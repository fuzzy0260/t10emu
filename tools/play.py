"""T10을 창에서 켠다. 처음이면 data/user/에 T10.RSC를 넣고 한 번 켜서 설치한다(README 참고).
사용법: python tools/play.py [-d data] [-x 1.25] [-r T10.ROM]

방향키 = 상하좌우, Enter = 확인, Backspace = 뒤로, M = 메뉴(재생 화면에서 DNSe 등). 그림의 버튼을 마우스로 누르거나 끌어도 된다.
오른쪽 옆 스위치: 아래쪽을 3초쯤 누르면(P) 꺼지고 다시 누르면 켜진다. 위쪽을 누르면(H) 홀드가 걸리고 풀린다.
위쪽 "버전/UI" 메뉴에서 삼성이 배포한 버전과 UI를 골라 바꾼다(firmware/samsung/에 공식 zip 필요). 고른 것은 다음에도 쓴다.
기기가 음성 녹음을 하는 동안에만 PC의 기본 마이크를 연다(-M이면 쓰지 않고 무음으로 녹음).
소리는 sounddevice가 설치되어 있으면 나온다(-m이면 끔). 크기는 기기 음량을 따르고, "소리" 메뉴의 "최고 볼륨 고정"을 켜면 항상 원음 크기다. 창을 닫으면 기기에서 바뀐 내용을 사용자 폴더에 반영한다."""
import argparse
import collections
import json
import os
import sys
import threading
import time
import tkinter as tk
from tkinter import messagebox

import numpy as np
from PIL import Image, ImageTk

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
import firmware
from screen import compose
from t10c import L, ROM, T10, TPS
from t10store import Storage

LEFT, BACK, UP, OK, MENU, RIGHT, DOWN = 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
POWER, HOLD = 1, 3                            # 옆 스위치. design/assets의 button_map.png와 같은 번호
KEYS = {"Left": LEFT, "Right": RIGHT, "Up": UP, "Down": DOWN, "Return": OK, "BackSpace": BACK, "m": MENU, "M": MENU, "p": POWER, "P": POWER, "h": HOLD, "H": HOLD}
PADS = {"left": LEFT, "back": BACK, "up": UP, "ok": OK, "menu": MENU, "right": RIGHT, "down": DOWN}
ASSETS = os.path.join(ROOT, "design", "assets")
STEP = 1 / 30
RATES = (8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000)
BRIGHTEST = 26700                             # 밝기 조절 10단계의 백라이트 전류(uA). 화면 그림을 원래 밝기로 보이는 값
KEY_FULL = 16 << 8                            # 펌웨어가 버튼 불에 주는 보통 밝기
KEY_STEPS = 16                                # 버튼 불의 밝기를 나누는 단계 수
GAMMA = 1 / 2.2                               # 빛의 양을 화면 픽셀 값으로 바꾸는 지수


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
        n = L.t10_play(m.m, self.buf.ctypes.data, len(self.buf))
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
        line[1].append(self.buf[:n].copy())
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


class Face:
    """design/assets의 조각으로 그린 기기. 화면, 버튼 불빛, 스위치만 바뀐다."""
    def __init__(self, root, scale):
        with open(os.path.join(ASSETS, "layout.json")) as f:
            self.scales = json.load(f)["scales"]
        room = root.winfo_screenheight() - 120
        fit = [s for s in self.scales if self.scales[s]["canvas"]["h"] <= room]
        self.size = f"x{scale:g}" if scale else (fit or ["x1"])[-1]
        self.info = self.scales[self.size]
        c = self.info["canvas"]
        self.canvas = tk.Canvas(root, width=c["w"], height=c["h"], bg="#d9dade", highlightthickness=0)
        self.items, self.photos, self.keys = {}, {}, {}
        with Image.open(self.path("button_map")) as im:
            self.map = im.copy()
        for name in ("shadow", "body", "switch", "switch_hold", "switch_power"):
            self.add(name)
        self.screen = self.canvas.create_image(self.info["screen"]["x"], self.info["screen"]["y"], anchor="nw")
        at = self.info["layers"]["keys.png"]
        with Image.open(self.path("keys")) as im:
            keys = np.array(im.convert("RGBA"))
        area = np.array(self.map)[at["y"]:at["y"] + at["h"], at["x"]:at["x"] + at["w"]]
        for k, bit in PADS.items():           # 불은 버튼마다 따로 켜지므로 버튼 지도대로 나눈다
            y, x = np.nonzero(area == bit)
            top, left = y.min(), x.min()
            one = np.where((area == bit)[..., None], keys, 0)[top:y.max() + 1, left:x.max() + 1].astype(np.uint8)
            self.put("light_" + k, Image.fromarray(one), dict(x=at["x"] + left, y=at["y"] + top))
            self.keys[k] = one, {}
        self.add("glare")

    def path(self, name):
        return os.path.join(ASSETS, self.size, name + ".png")

    def add(self, name):
        with Image.open(self.path(name)) as im:
            self.put(name, im, self.info["layers"][name + ".png"])

    def put(self, name, im, at):
        self.photos[name] = ImageTk.PhotoImage(im)
        self.items[name] = self.canvas.create_image(int(at["x"]), int(at["y"]), anchor="nw", image=self.photos[name])

    def show(self, name, on):
        self.canvas.itemconfig(self.items[name], state="normal" if on else "hidden")

    def state(self, lights, switch, lit):
        """lights: 버튼마다 불의 밝기 단계(0 = 꺼짐, KEY_STEPS = 보통), switch: "switch", "switch_hold", "switch_power", lit: 켜져 있음"""
        for k, step in zip(PADS, lights):
            self.show("light_" + k, step)
            if step:
                one, made = self.keys[k]
                if step not in made:          # 밝기마다 한 번만 만든다
                    im = one.copy()
                    im[..., 3] = im[..., 3] * (step / KEY_STEPS) ** GAMMA
                    made[step] = ImageTk.PhotoImage(Image.fromarray(im))
                self.canvas.itemconfig(self.items["light_" + k], image=made[step])
        for s in ("switch", "switch_hold", "switch_power"):
            self.show(s, s == switch)
        self.canvas.itemconfig(self.screen, state="normal" if lit else "hidden")

    def draw(self, im, light=BRIGHTEST):
        """light: 백라이트 전류(uA)"""
        s = self.info["screen"]
        if light < BRIGHTEST:
            k = (light / BRIGHTEST) ** GAMMA
            im = im.point(lambda v: int(v * k))
        if im.size != (s["w"], s["h"]):
            im = im.resize((s["w"], s["h"]), Image.NEAREST if s["pixel"] == int(s["pixel"]) else Image.BICUBIC)
        self.photo = ImageTk.PhotoImage(im)
        self.canvas.itemconfig(self.screen, image=self.photo)

    def button(self, x, y):
        return self.map.getpixel((x, y)) if 0 <= x < self.map.width and 0 <= y < self.map.height else 0


class App:
    def __init__(self, data, scale, sound=None, rom=ROM, mic=None, remember=False):
        self.sound = sound
        self.mic = mic
        self.root = tk.Tk()
        self.root.title("YP-T10")
        self.root.resizable(False, False)
        self.face = Face(self.root, scale)
        self.face.canvas.pack()
        self.face.canvas.bind("<ButtonPress-1>", self.press)
        self.face.canvas.bind("<B1-Motion>", self.slide)
        self.face.canvas.bind("<ButtonRelease-1>", lambda e: self.point(0))
        self.finger = 0                       # 마우스가 누르고 있는 버튼
        self.locked = self.pushing = False    # 홀드 걸림, 전원 스위치를 밀고 있음
        self.release = {}                     # 키 반복은 뗌과 누름을 번갈아 보내므로 뗌을 잠깐 미룬다
        self.keys = set()                     # 눌려 있는 키
        self.root.bind("<KeyPress>", self.key_down)
        self.root.bind("<KeyRelease>", self.key_up)
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.held = 0
        self.timer = None
        self.data, self.rom = data, rom
        self.memo = os.path.join(data, "selected.txt")
        self.name = ""                        # 고른 버전/UI. 빈 문자열은 data/hidden.img에 직접 설치한 것
        self.busy = False                     # 설치 중
        self.m = None
        self.names = firmware.names()
        self.choice = tk.StringVar()
        self.loud_memo = os.path.join(data, "full_volume.txt")
        self.loud = tk.BooleanVar(value=os.path.exists(self.loud_memo) and open(self.loud_memo).read().strip() == "1")
        self.menu()
        if remember and os.path.exists(self.memo):
            saved = open(self.memo, encoding="utf-8").read().strip()
            if firmware.installed(data, saved):
                self.name = saved
        self.power_on()

    def menu(self):
        bar = tk.Menu(self.root, tearoff=False)
        top = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="버전/UI", menu=top)
        top.add_radiobutton(label=f"직접 설치한 것 ({os.path.basename(self.rom)})", variable=self.choice, value="", command=self.picked)
        top.add_separator()
        sub = {}
        for n in sorted(self.names, reverse=True):
            version, ui = firmware.split(n)
            if ui and version not in sub:
                sub[version] = tk.Menu(top, tearoff=False)
                top.add_cascade(label=version, menu=sub[version])
            if ui:
                sub[version].insert_radiobutton(0, label=ui, variable=self.choice, value=n, command=self.picked)
            else:
                top.add_radiobutton(label=version, variable=self.choice, value=n, command=self.picked)
        if not self.names:
            top.add_command(label="firmware/samsung/에 공식 zip이 없습니다", state="disabled")
        snd = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="소리", menu=snd)
        snd.add_checkbutton(label="최고 볼륨 고정 (기기 음량 무시)", variable=self.loud, command=self.set_loud)
        self.root.config(menu=bar)

    def set_loud(self):
        """켜면 기기 음량과 상관없이 원음 크기로 낸다. 끄면 기기 음량(코덱 값)을 따른다. 다음에 켤 때도 그대로다."""
        with open(self.loud_memo, "w") as f:
            f.write(str(int(self.loud.get())))
        if self.m:
            L.t10_set_full_volume(self.m.m, int(self.loud.get()))

    def label(self):
        return "YP-T10" + (" - " + " ".join(firmware.split(self.name)).strip() if self.name else "")

    def caption(self):
        """창 제목. 곡이 있으면 '▶ 가수 - 곡명   0:12 / 3:45 (-3:33)   2/6'"""
        t = self.m.track() if self.m else None
        if not t:
            return self.label()

        def clock(ms):
            s = ms // 1000
            return f"{s // 3600}:{s // 60 % 60:02d}:{s % 60:02d}" if s >= 3600 else f"{s // 60}:{s % 60:02d}"

        name = " - ".join(x for x in (t.text("artist"), t.text("title") or os.path.splitext(t.text("file"))[0]) if x)
        name = name if len(name) <= 60 else name[:59] + "…"
        left = max(0, t.total_ms // 1000 - t.elapsed_ms // 1000) * 1000
        return (f"{'▶' if t.state == t.PLAYING else 'Ⅱ'} {name}   {clock(t.elapsed_ms)} / {clock(t.total_ms)} (-{clock(left)})"
                f"   {t.index}/{t.count}   {self.label()}")

    def retitle(self, text):
        if text != self.root.title():
            self.root.title(text)

    def picked(self):
        self.choose(self.choice.get())

    def choose(self, name):
        """기기를 끄고 고른 버전/UI로 다시 켠다. 처음 고른 것은 먼저 설치한다."""
        self.choice.set(self.name)            # 실제로 바뀔 때까지는 지금 것을 표시한다
        if self.busy or name == self.name:
            return
        if self.m and self.power_off() < 0:
            messagebox.showwarning("YP-T10", "기기에서 바뀐 내용을 사용자 폴더에 반영하지 못해 UI를 바꾸지 않았습니다.")
            self.power_on()
            self.tick()
            return
        if not name or firmware.installed(self.data, name):
            self.switch(name)
            return
        self.busy = True
        self.root.title("YP-T10 - 설치 중: " + " ".join(firmware.split(name)))
        error = []

        def work():
            try:
                firmware.install(self.data, name)
            except Exception as e:
                error.append(e)

        job = threading.Thread(target=work)
        job.start()

        def wait():
            if job.is_alive():
                self.root.after(50, wait)
                return
            self.busy = False
            if error:
                messagebox.showerror("YP-T10", f"설치하지 못했습니다: {error[0]}")
            self.switch(self.name if error else name)
        wait()

    def switch(self, name):
        self.name = name
        with open(self.memo, "w", encoding="utf-8") as f:
            f.write(name)
        self.power_on()
        self.tick()

    def power_on(self):
        self.choice.set(self.name)
        self.root.title(self.label())
        where = firmware.place(self.data, self.name) if self.name else None
        self.store = Storage(self.data, hidden=where and os.path.join(where, "hidden.img"))
        self.m = T10(os.path.join(where, "rom") if where else self.rom)
        self.m.attach(self.store)
        L.t10_set_full_volume(self.m.m, int(self.loud.get()))
        self.held = self.finger = 0
        self.locked = self.pushing = False    # 홀드가 걸린 채로 켜면 펌웨어가 스스로 끈다
        self.look()
        t = time.time()
        L.t10_set_clock(self.m.m, int(t) + time.localtime(t).tm_gmtoff)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(self.m.m, port, bit, 1)
        self.power_held = True
        self.start = time.perf_counter()
        self.done = 0.0                       # 실행한 에뮬레이션 시간(초)
        self.stopped = None

    def power_off(self):
        """기기를 끄고, 사용자 폴더에 반영한 변경 개수를 돌려준다(음수면 실패)."""
        self.stopped = "off"
        if self.timer:
            self.root.after_cancel(self.timer)
            self.timer = None
        if self.mic:
            self.mic.close()
        n = self.store.close()
        L.t10_free(self.m.m)
        self.m = None
        return n

    def glow(self):
        """펌웨어가 터치 칩에 켜라고 한 불의 밝기 단계. 서서히 켜지고 꺼지는 것은 코어가 계산한다."""
        return [min(KEY_STEPS, round(L.t10_light(self.m.m, b) * KEY_STEPS / KEY_FULL)) if self.m else 0 for b in PADS.values()]

    def look(self):
        self.lights = self.glow()
        self.face.state(self.lights, "switch_power" if self.pushing else "switch_hold" if self.locked else "switch", self.m is not None)

    def touch(self, bit, down):
        """버튼이나 스위치 하나를 누르거나 뗀다."""
        if self.busy:
            return
        if bit == POWER:
            if down and not self.m:
                self.power_on()               # 켤 때는 tick이 전원 스위치를 1.2초 눌러 준다
                self.tick()
            elif self.m and self.stopped is None and not self.power_held:
                L.t10_pin(self.m.m, 1, 28, int(down))
            self.pushing = down
        elif bit == HOLD:
            if down and self.m:
                self.locked = not self.locked
                L.t10_pin(self.m.m, 1, 27, int(not self.locked))
        elif self.m:
            self.held = self.held | bit if down else self.held & ~bit
            L.t10_touch(self.m.m, self.held)
        self.look()

    def press(self, e):
        self.point(self.face.button(e.x, e.y))

    def slide(self, e):
        """손가락처럼 지나가는 버튼으로 옮겨 간다. 버튼이 아닌 곳에서는 뗀 것으로 본다. 스위치는 뗄 때까지 잡고 있다."""
        bit = self.face.button(e.x, e.y)
        if self.finger not in (POWER, HOLD):
            self.point(0 if bit in (POWER, HOLD) else bit)

    def point(self, bit):
        if bit != self.finger:
            old, self.finger = self.finger, bit
            if old:
                self.touch(old, False)
            if bit:
                self.touch(bit, True)
                self.finger = bit             # 전원을 켜면 초기화되므로 다시 적는다

    def key_down(self, e):
        bit = KEYS.get(e.keysym)
        if bit:
            if bit in self.release:
                self.root.after_cancel(self.release.pop(bit))
            elif bit not in self.keys:
                self.keys.add(bit)
                self.touch(bit, True)

    def key_up(self, e):
        bit = KEYS.get(e.keysym)
        if bit:
            self.release[bit] = self.root.after(30, lambda: (self.release.pop(bit, None), self.keys.discard(bit), self.touch(bit, False)))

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
                self.root.title(f"{self.label()} - 멈춤: {why}")
                print(why, self.m.state())
                break
        if self.sound:                        # 소리 장치의 속도에 천천히 맞춘다
            self.start += max(-0.002, min(0.002, self.sound.pump(self.m) * 0.05))
        if self.power_held and self.done > 1.2:
            L.t10_pin(self.m.m, 1, 28, 0)
            self.power_held = False
        elif not self.power_held and self.done > 3 and not L.t10_reg(self.m.m, 0xF005A020) & 4:         # 펌웨어가 전원 유지(PWR_ON)를 놓음
            n = self.power_off()
            self.root.title(self.label() + (" - 꺼짐" if n >= 0 else f" - 꺼짐 (사용자 폴더에 반영 실패 {n})"))
            self.look()
            return
        if self.glow() != self.lights:
            self.look()
        if self.stopped is None:
            self.retitle(self.caption())
        im = compose(self.m) or Image.new("RGB", (240, 320))           # LCD가 꺼져 있으면 검은 화면
        self.face.draw(im, L.t10_backlight(self.m.m))
        wait = STEP - (time.perf_counter() - t0)
        self.timer = self.root.after(max(1, int(wait * 1000)), self.tick)

    def close(self):
        if self.busy:                         # 설치는 몇 초면 끝난다
            return
        n = self.power_off() if self.m else 0
        if self.sound:
            self.sound.close()
        print("사용자 폴더에 반영한 변경:", n if n >= 0 else f"실패 ({n}). 다음에 켤 때 다시 시도하려면 data 폴더를 그대로 두세요")
        self.root.destroy()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser()
    ap.add_argument("-d", default=os.path.join(ROOT, "data"))
    ap.add_argument("-x", type=float, choices=(1, 1.25, 1.5, 2, 3, 4), help="크기. 안 쓰면 모니터에 들어가는 가장 큰 것")
    ap.add_argument("-r", help="펌웨어 (T10.ROM 또는 T10J.ROM). 지정하면 전에 고른 버전/UI 대신 이것으로 켠다")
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
    app = App(a.d, a.x, snd, a.r or ROM, mic, remember=not a.r)
    app.tick()
    app.root.mainloop()
