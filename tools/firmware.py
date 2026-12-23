"""삼성 공식 배포 zip(firmware/samsung/)에서 버전과 UI를 고르고, data 폴더 안에 설치한다.

설치한 것은 data/ui/<이름>/에 펌웨어(rom)와 숨은 영역(hidden.img)으로 남는다. 사용자 드라이브(data/user)는 모든 UI가 함께 쓴다.
"""
import glob
import io
import os
import re
import shutil
import sys
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "core"))
from t10c import L, T10, TPS
from t10store import Storage


def names():
    """{이름: (zip 경로, 안쪽 zip 이름 또는 None)}. 예: T10V307MSC_Night"""
    out = {}
    for p in sorted(glob.glob(os.path.join(ROOT, "firmware", "samsung", "*T10V*.zip"))):
        with zipfile.ZipFile(p) as z:
            inner = [i for i in z.namelist() if i.lower().endswith(".zip")]
        for i in inner:
            out.setdefault(i[:-4], (p, i))
        if not inner:
            out.setdefault(os.path.basename(p)[:-4].split("_")[-1], (p, None))
    return out


def split(name):
    """T10V307MSC_Night -> ("V3.07 MSC", "Night")"""
    v = re.match(r"T10V(\d)(\d\d)(MSC|MTP)(?:_(.*))?$", name)
    return (f"V{v[1]}.{v[2]} {v[3]}", v[4] or "") if v else (name, "")


def load(name):
    p, inner = names()[name]
    with zipfile.ZipFile(p) as z:
        if inner:
            z = zipfile.ZipFile(io.BytesIO(z.read(inner)))
        f = {i[-3:].upper(): z.read(i) for i in z.namelist()}
    return f["ROM"], f["RSC"]


def place(data, name):
    return os.path.join(data, "ui", name)


def installed(data, name):
    return os.path.exists(os.path.join(place(data, name), "hidden.img"))


def install(data, name):
    """빈 저장장치에서 펌웨어를 한 번 켜 스스로 설치하게 한다. 끝까지 된 것만 제자리로 옮긴다."""
    tmp = place(data, name) + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(os.path.join(tmp, "user"))
    try:
        rom, rsc = load(name)
        with open(os.path.join(tmp, "rom"), "wb") as f:
            f.write(rom)
        res = os.path.join(tmp, "user", "T10J.RSC" if "MTP" in name else "T10.RSC")
        with open(res, "wb") as f:
            f.write(rsc)
        m = T10(os.path.join(tmp, "rom"))
        store = Storage(tmp)
        try:
            m.attach(store)
            for port, bit in ((1, 28), (1, 27), (0, 20)):
                L.t10_pin(m.m, port, bit, 1)
            why = m.run(5 * TPS)
        finally:
            store.close()
            L.t10_free(m.m)
        if why != "count" or os.path.exists(res):              # 펌웨어는 설치를 마치면 RSC를 지운다
            raise RuntimeError(f"펌웨어가 설치를 마치지 못했습니다 ({why})")
        for f in ("user", "trash"):
            shutil.rmtree(os.path.join(tmp, f), ignore_errors=True)
        if os.path.exists(os.path.join(tmp, "drive.state")):
            os.remove(os.path.join(tmp, "drive.state"))
        os.rename(tmp, place(data, name))
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
