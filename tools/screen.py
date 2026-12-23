"""LCD 컨트롤러의 레이어를 합성해 그림으로 만든다 (boot.py 등에서 사용)."""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "core"))
from t10c import L

LCD = 0xF0000000


def yuv(m, w, h, *planes):
    """평면 세 개를 RGB로. 변환식은 BT.601(16~235)로 가정한다."""
    n = w * h
    y = np.frombuffer(m.read(planes[0], n), "u1").reshape(h, w).astype(np.int32)
    u, v = (np.frombuffer(m.read(p, n // 4), "u1").reshape(h // 2, w // 2).repeat(2, 0).repeat(2, 1).astype(np.int32) - 128 for p in planes[1:])
    y = (y - 16) * 298 + 128
    rgb = np.stack((y + 409 * v, y - 100 * u - 208 * v, y + 516 * u), 2) >> 8
    return Image.fromarray(np.clip(rgb, 0, 255).astype("u1"))


def layer(m, base):
    """(위치, 그림) - 565와 YUV 4:2:0(동영상). 위치는 y << 16 | x"""
    r = lambda o: L.t10_reg(m.m, LCD + base + o)
    size, addr = r(8), r(12)
    w, h = size & 0xFFFF, size >> 16
    if not (0 < w <= 1024 and 0 < h <= 1024) or addr >> 28 != 2:
        return None
    if r(0) & 0x1F == 0x13:
        return r(4), yuv(m, w, h, addr, r(0x14), r(0x18))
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
    """세 레이어를 각자의 위치에 차례로 겹친 화면. 자홍색(565로 F81F)은 투명으로 보고, 빈 곳은 검은색이다."""
    size = L.t10_reg(m.m, LCD + 0x5C)          # 화면 크기: 높이 << 16 | 너비
    w, h = size & 0xFFFF, size >> 16
    on = L.t10_reg(m.m, LCD)                   # 비트 1~3: 레이어 켜기 (게임은 가운데 레이어만 켠다)
    ims = [(n, layer(m, b)) for n, b in enumerate((0x68, 0x8C, 0xB0)) if on >> (n + 1) & 1]
    if not (0 < w <= 1024 and 0 < h <= 1024):
        return None
    im = Image.new("RGB", (w, h))
    for n, x in ims:
        if not x:
            continue
        pos, i = x
        at = pos & 0xFFFF, pos >> 16
        if n:
            a = np.array(i)
            key = (a[..., 0] == 248) & (a[..., 1] == 0) & (a[..., 2] == 248)
            im.paste(i, at, Image.fromarray(np.where(key, 0, 255).astype("u1")))
        else:
            im.paste(i, at)
    if path:
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        im.save(path)
    return im
