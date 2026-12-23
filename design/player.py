"""YP-T10의 앞모습을 SVG로 그리고 투명 PNG 조각으로 나눈다:  python design/player.py [화면.png]
design/assets/에 x1 ~ x4, layout.json, player.svg를 만든다. 화면.png(240x320)를 주면 합친 견본 preview.png도 만든다.

단위는 0.1mm. 크기는 리뷰에 나온 96 x 41.5mm이고, 위치는 정면 사진에서 쟀다(README.md). 사진 자체는 들어 있지 않다.
Pillow, numpy, 크롬(또는 엣지)이 필요하다."""
import json
import math
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "assets")
W, H, M = 415, 960, 44                        # 몸체, 둘레 여백
DOT = 2.0 * 254 / math.hypot(240, 320)        # 2.0인치 화면의 점 하나
WINDOW = (45.5, 57, 324, 426)                 # 검은 유리 안쪽에 비치는 화면 창
LCD = (WINDOW[0] + (WINDOW[2] - 240 * DOT) / 2, WINDOW[1] + (WINDOW[3] - 320 * DOT) / 2)
GLASS = (7, 13, 401, 874)
CHIN = 887
SWITCH = (411, 480, 10, 142)
KEY = {"back": (98, 593), "up": (207, 593), "menu": (315, 593), "left": (96, 705), "ok": (207, 705), "right": (318, 705), "down": (207, 815)}
CODE = {"back": 0x04, "up": 0x08, "menu": 0x20, "left": 0x02, "ok": 0x10, "right": 0x40, "down": 0x80, "power": 1, "hold": 3}   # 터치는 칩의 비트 값
SCALES = (1, 1.25, 1.5, 2, 3, 4)
ORDER = ["shadow", "body", "switch", "(screen picture)", "keys", "glare"]
LAYERS = ["shadow", "body", "switch", "switch_hold", "switch_power", "keys"] + ["key_" + b for b in KEY] + ["glare"]

BODY = f"M7,0 H{W - 7} Q{W},0 {W},8 V{H - 26} Q{W},{H} {W - 26},{H} H26 Q0,{H} 0,{H - 26} V8 Q0,0 7,0Z"
DEFS = """<defs>
<linearGradient id="side" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#57585c"/><stop offset=".02" stop-color="#2c2c2f"/><stop offset=".98" stop-color="#242427"/><stop offset="1" stop-color="#4a4b50"/></linearGradient>
<linearGradient id="lip" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#77787d"/><stop offset="1" stop-color="#2b2b2e"/></linearGradient>
<linearGradient id="glass" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#0d0e11"/><stop offset=".5" stop-color="#08090b"/><stop offset="1" stop-color="#0b0b0e"/></linearGradient>
<linearGradient id="chin" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#403e3f"/><stop offset=".55" stop-color="#343334"/><stop offset="1" stop-color="#1f1e20"/></linearGradient>
<linearGradient id="knob" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#1b1b1d"/><stop offset=".6" stop-color="#46474b"/><stop offset="1" stop-color="#232326"/></linearGradient>
<linearGradient id="shine" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".10"/><stop offset="1" stop-color="#fff" stop-opacity=".015"/></linearGradient>
<filter id="b1" x="-100%" y="-100%" width="300%" height="300%"><feGaussianBlur stdDeviation="1"/></filter>
<filter id="b4" x="-100%" y="-100%" width="300%" height="300%"><feGaussianBlur stdDeviation="4"/></filter>
<filter id="b12" x="-100%" y="-100%" width="300%" height="300%"><feGaussianBlur stdDeviation="12"/></filter>
<clipPath id="face"><rect x="7" y="13" width="401" height="874" rx="4"/></clipPath>
<clipPath id="case"><path d="@BODY@"/></clipPath>
</defs>""".replace("@BODY@", BODY)


def rect(x, y, w, h, r, more):
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" {more}/>'


def mark(name, color):
    """버튼 표시. 사진에 켜진 모양 그대로다."""
    x, y = KEY[name]
    line = f'fill="none" stroke="{color}" stroke-width="4.1" stroke-linejoin="miter"'
    if name == "ok":
        return f'<circle cx="{x}" cy="{y}" r="13" fill="{color}"/>'
    if name == "menu":
        return rect(x - 12.5, y - 14, 25, 28, 4, f'fill="none" stroke="{color}" stroke-width="3.6"') + f'<path d="M{x - 6.5},{y - 5} h13 M{x - 6.5},{y + 5} h13" fill="none" stroke="{color}" stroke-width="4"/>'
    if name == "back":
        return (f'<path d="M{x - 5},{y - 3} H{x + 8} a7.5,7.5 0 0 1 0,15 H{x - 3}" {line}/>'
                f'<path d="M{x - 19},{y - 3} L{x - 4},{y - 11.5} V{y + 5.5}Z" fill="{color}"/>')
    turn = {"up": 0, "right": 90, "down": 180, "left": 270}[name]
    return f'<path transform="rotate({turn} {x} {y})" d="M{x - 17},{y + 10} L{x},{y - 8} L{x + 17},{y + 10}" {line}/>'


def wordmark(cx, cy, w, dy, more):
    """삼성 워드마크. samsung_wordmark.svg(폭 7051.4, 높이 1080)의 윤곽을 그대로 쓴다."""
    with open(os.path.join(HERE, "samsung_wordmark.svg"), encoding="utf-8") as f:
        d = re.search(r'd="(m 0,0 v [^"]+)"', f.read())[1]
    k = w / 7051.4024
    return (f'<g transform="translate({cx - w / 2},{cy - 540 * k + dy}) scale({k}) matrix(12.944053,0,0,-12.944053,-540.03625,1620.0233) translate(558.9328,88.5098)">'
            f'<path d="{d}" {more}/></g>')


def switch(y):
    x, _, w, h = SWITCH
    grip = "".join(f'<path d="M{x + 5.5},{y + h / 2 + i * 7} h3.5" stroke="#101012" stroke-width="2"/>' for i in range(-4, 5))
    return rect(x, y, w, h, 3, 'fill="url(#knob)" stroke="#0c0c0e" stroke-width="1"') + grip


def part(name):
    """몸체 왼쪽 위가 원점인 조각 하나"""
    if name == "shadow":
        return f'<path d="{BODY}" transform="translate(0,10)" fill="#000" opacity=".5" filter="url(#b12)"/>'
    if name == "body":
        s = f'<path d="{BODY}" fill="url(#side)"/><g clip-path="url(#case)">' + rect(0, 0, W, 13, 0, 'fill="url(#lip)"')
        s += rect(0, CHIN, W, H - CHIN, 0, 'fill="url(#chin)"')
        s += rect(W - 4, SWITCH[1] - 14, 4, SWITCH[3] + 28, 1, 'fill="#0a0a0b"')          # 스위치가 움직이는 홈
        s += f'<path d="M0,{CHIN + 2.6} H{W}" stroke="#6a696b" stroke-width="1.2" opacity=".7"/><path d="{BODY}" fill="none" stroke="#8b8c92" stroke-width="2.4" opacity=".45"/></g>'
        s += rect(*GLASS, 4, 'fill="url(#glass)" stroke="#000" stroke-width="1.6"')
        s += rect(GLASS[0] + 1.6, GLASS[1] + 1.6, GLASS[2] - 3.2, GLASS[3] - 3.2, 3, 'fill="none" stroke="#5a5d66" stroke-width=".8" opacity=".55"')
        s += rect(*WINDOW, 1, 'fill="#101114" stroke="#1c1e22" stroke-width="1.2"')
        for dy, c, o in ((1.2, "#77767a", .75), (-1.0, "#09090a", .9), (0, "#2b2a2b", 1)):                       # 눌러 새긴 워드마크
            s += wordmark(W / 2, 922, 188, dy, f'fill="{c}" opacity="{o}"')
        return s
    if name.startswith("switch"):
        return switch(SWITCH[1] + {"switch": 0, "switch_hold": -11, "switch_power": 11}[name])
    if name == "keys":
        x, y = KEY["ok"]
        s = f'<circle cx="{x}" cy="{y}" r="22" fill="none" stroke="#6d5f49" stroke-width="2.4" opacity=".75"/>'
        return s + "".join(f'<g filter="url(#b4)" opacity=".45">{mark(k, "#ffe2ae")}</g>' + mark(k, "#fbf5e6") for k in KEY)
    if name.startswith("key_"):
        k = name[4:]
        x, y = KEY[k]
        return f'<circle cx="{x}" cy="{y}" r="34" fill="#7fb8ff" opacity=".45" filter="url(#b12)"/><g filter="url(#b4)">{mark(k, "#9fd0ff")}</g>' + mark(k, "#ffffff")
    if name == "glare":
        return f'<g clip-path="url(#face)"><path d="M{W * .60},0 H{W} V{H * .74}Z" fill="url(#shine)"/></g>'
    raise KeyError(name)


def render(html, w, h, out):
    exe = next(p for p in (r"C:\Program Files\Google\Chrome\Application\chrome.exe", r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe") if os.path.exists(p))
    with tempfile.TemporaryDirectory(prefix="t10art", ignore_cleanup_errors=True) as tmp:
        f = os.path.join(tmp, "a.html")
        with open(f, "w", encoding="utf-8") as o:
            o.write(f"<meta charset=utf-8><style>*{{margin:0}}body{{overflow:hidden}}svg{{display:block}}</style>{html}")
        for n in range(3):                    # 크롬이 가끔 멈추므로 새 프로필로 다시 해 본다
            try:
                subprocess.run([exe, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--force-device-scale-factor=1", "--default-background-color=00000000",
                                f"--user-data-dir={tmp}\\p{n}", f"--window-size={w},{h}", f"--screenshot={out}", "file:///" + f.replace("\\", "/")],
                               check=True, capture_output=True, timeout=40)
                break
            except subprocess.TimeoutExpired:
                print("다시 시도", flush=True)
    return Image.open(out).convert("RGBA")


def button_map(k, w, h, ox, oy):
    """픽셀 값이 버튼 번호인 그림. 버튼 표시보다 넓게, 3 x 3 칸으로 나눈다."""
    y, x = np.mgrid[0:h, 0:w]
    x, y = (x + .5 - ox) / k, (y + .5 - oy) / k
    o = np.zeros((h, w), np.uint8)
    col, row = np.digitize(x, (152, 262)), np.digitize(y, (649, 760))
    pad = (x > 14) & (x < 401) & (y > 535) & (y < 878)
    for r, names in enumerate((("back", "up", "menu"), ("left", "ok", "right"), (None, "down", None))):
        for c, n in enumerate(names):
            if n:
                o[pad & (row == r) & (col == c)] = CODE[n]
    edge = (x > 401) & (x < 440)
    mid = SWITCH[1] + SWITCH[3] / 2
    o[edge & (y > SWITCH[1] - 24) & (y <= mid)] = CODE["hold"]
    o[edge & (y > mid) & (y < SWITCH[1] + SWITCH[3] + 24)] = CODE["power"]
    return Image.fromarray(o)


def scale(n):
    k = n / DOT
    sx, sy = round((M + LCD[0]) * k), round((M + LCD[1]) * k)                 # 화면은 픽셀에 딱 맞춘다
    ox, oy = sx - LCD[0] * k, sy - LCD[1] * k
    w, h = math.ceil((W + 2 * M) * k), math.ceil((H + 2 * M) * k)
    d = os.path.join(OUT, f"x{n:g}")
    os.makedirs(d, exist_ok=True)
    cols = 7                                  # 조각을 한 장에 늘어놓고 한 번에 그린 뒤 자른다
    cells = "".join(f'<svg x="{i % cols * w}" y="{i // cols * h}" width="{w}" height="{h}"><g transform="translate({ox},{oy}) scale({k})">{part(l)}</g></svg>' for i, l in enumerate(LAYERS))
    sw, sh = cols * w, math.ceil(len(LAYERS) / cols) * h
    sheet = render(f'<svg xmlns="http://www.w3.org/2000/svg" width="{sw}" height="{sh}">{DEFS}{cells}</svg>', sw, sh, os.path.join(tempfile.gettempdir(), f"t10sheet_{os.getpid()}_{n}.png"))
    assert sheet.size == (sw, sh), sheet.size
    info, whole = {}, Image.new("RGBA", (w, h))
    for i, l in enumerate(LAYERS):
        im = sheet.crop((i % cols * w, i // cols * h, i % cols * w + w, i // cols * h + h))
        b = im.getbbox()
        im.crop(b).save(os.path.join(d, l + ".png"), optimize=True)
        info[l + ".png"] = dict(x=b[0], y=b[1], w=b[2] - b[0], h=b[3] - b[1])
        if l in ORDER:
            whole.alpha_composite(im)
    whole.save(os.path.join(d, "player.png"), optimize=True)
    bm = button_map(k, w, h, ox, oy)
    bm.save(os.path.join(d, "button_map.png"), optimize=True)
    a, btn = np.asarray(bm), {}
    for b, c in CODE.items():
        yy, xx = np.nonzero(a == c)
        btn[b] = dict(code=c, x=int(xx.min()), y=int(yy.min()), w=int(np.ptp(xx)) + 1, h=int(np.ptp(yy)) + 1, pressed=("switch_" if b in ("power", "hold") else "key_") + b + ".png")
    print(f"x{n:g}: {w}x{h}, 화면 {sx},{sy}", flush=True)
    return dict(canvas=dict(w=w, h=h), body=dict(x=round(ox), y=round(oy), w=round(W * k), h=round(H * k)),
                screen=dict(x=sx, y=sy, w=round(240 * n), h=round(320 * n), pixel=n), layers=info, buttons=btn)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    os.makedirs(OUT, exist_ok=True)
    with ThreadPoolExecutor(3) as pool:
        done = dict(zip((f"x{n:g}" for n in SCALES), pool.map(scale, SCALES)))
    with open(os.path.join(OUT, "layout.json"), "w") as f:
        json.dump(dict(note="pixels, from the top left corner of the canvas", order=ORDER, screen_size=[240, 320], scales=done), f, indent=1)
    w, h = W + 2 * M, H + 2 * M
    with open(os.path.join(OUT, "player.svg"), "w", encoding="utf-8") as f:
        f.write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="{-M} {-M} {w} {h}">{DEFS}{"".join(part(l) for l in ORDER if l[0] != "(")}</svg>')
    if len(sys.argv) > 1:
        s = done["x2"]
        o = Image.new("RGBA", (s["canvas"]["w"], s["canvas"]["h"]), "#d9dade")
        for l in ORDER:
            if l[0] == "(":
                o.paste(Image.open(sys.argv[1]).convert("RGB").resize((480, 640), Image.NEAREST), (s["screen"]["x"], s["screen"]["y"]))
            else:
                i = s["layers"][l + ".png"]
                o.alpha_composite(Image.open(os.path.join(OUT, "x2", l + ".png")), (i["x"], i["y"]))
        o.convert("RGB").save(os.path.join(HERE, "preview.png"), optimize=True)


if __name__ == "__main__":
    main()
