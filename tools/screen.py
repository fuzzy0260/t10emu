"""LCD 컨트롤러의 레이어를 합성해 그림으로 만든다 (boot.py 등에서 사용)."""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "core"))
from t10c import L

LCD = 0xF0000000


def layer(m, base):
    """(활성 비트, 위치, 크기, 주소, RGB 배열) - 565 형식만 지원"""
    r = lambda o: L.t10_reg(m.m, LCD + base + o)
    size, addr = r(8), r(12)
    w, h = size & 0xFFFF, size >> 16
    if not (0 < w <= 1024 and 0 < h <= 1024) or addr >> 28 != 2:
        return None
    a = np.frombuffer(m.read(addr, w * h * 2), "<u2").reshape(h, w)
    return r(4), Image.fromarray(np.dstack(((a >> 11) << 3, (a >> 5 & 63) << 2, (a & 31) << 3)).astype("u1"))


def dump(m, path):
    """세 레이어를 옆으로 나란히 저장한다."""
    ims = [x[1] for x in (layer(m, b) for b in (0x68, 0x8C, 0xB0)) if x]
    if not ims:
        return False
    out = Image.new("RGB", (sum(i.width + 8 for i in ims), max(i.height for i in ims)), (90, 0, 90))
    x = 0
    for i in ims:
        out.paste(i, (x, 0))
        x += i.width + 8
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    out.save(path)
    return True


def compose(m, path=None):
    """세 레이어를 차례로 겹친 화면. 자홍색(565로 F81F)은 투명으로 본다."""
    out = None
    for b in (0x68, 0x8C, 0xB0):
        x = layer(m, b)
        if not x:
            continue
        a = np.array(x[1])
        if out is None:
            out = a
        elif a.shape == out.shape:
            key = (a[..., 0] == 248) & (a[..., 1] == 0) & (a[..., 2] == 248)
            out = np.where(key[..., None], out, a)
    im = Image.fromarray(out) if out is not None else None
    if im and path:
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        im.save(path)
    return im
