"""삼성 공식 배포 파일 확인: firmware/samsung/의 zip에 든 모든 버전과 스킨을 빈 저장장치에 설치하고, 메인 메뉴를 거쳐 게임까지 켠다.
사용법: python core/test/official_check.py [이름 일부] [-s 화면을 저장할 폴더]   (필요한 zip은 NOTES.md 출처 S12, S13)"""
import argparse
import concurrent.futures
import glob
import io
import os
import sys
import tempfile
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
OK, RIGHT, DOWN = 0x10, 0x40, 0x80


def cases():
    """{이름: (ROM, RSC)}. 내용이 같은 배포본은 하나만 남는다."""
    out = {}

    def add(name, z):
        f = {i[-3:].upper(): z.read(i) for i in z.namelist()}
        if "ROM" in f and "RSC" in f:
            out.setdefault(name, (f["ROM"], f["RSC"]))

    for p in sorted(glob.glob(os.path.join(ROOT, "firmware", "samsung", "*T10V*.zip"))):
        z = zipfile.ZipFile(p)
        inner = [i for i in z.namelist() if i.lower().endswith(".zip")]
        for i in inner:
            add(i[:-4], zipfile.ZipFile(io.BytesIO(z.read(i))))
        if not inner:
            add(os.path.basename(p)[:-4].split("_")[-1], z)
    return out


def one(name, rom, rsc, games, shots):
    import numpy as np
    from PIL import Image

    from screen import compose
    from t10c import L, T10, TPS
    from t10store import Storage
    bad, notes = [], []
    with tempfile.TemporaryDirectory(prefix="t10off") as tmp:
        user = os.path.join(tmp, "user")
        os.makedirs(user)
        with open(os.path.join(tmp, "rom"), "wb") as f:
            f.write(rom)
        with open(os.path.join(user, "T10J.RSC" if "MTP" in name else "T10.RSC"), "wb") as f:
            f.write(rsc)
        if games:
            zipfile.ZipFile(games).extractall(user)

        def start():
            m = T10(os.path.join(tmp, "rom"), lambda k, a, v, pc, t: bad.append(f"{k} {a:x} pc={pc:x}") if k in "XD" else None)
            s = Storage(tmp)
            m.attach(s)
            L.t10_set_clock(m.m, 1798039800)
            for port, bit in ((1, 28), (1, 27), (0, 20)):
                L.t10_pin(m.m, port, bit, 1)
            return m, s

        def run(m, sec):
            why = m.run(sec * TPS)
            if why != "count":
                bad.append(why)

        def press(m, bit, settle):
            L.t10_touch(m.m, bit)
            run(m, 0.12)
            L.t10_touch(m.m, 0)
            run(m, settle)

        m, s = start()                         # 첫 부팅: 설치
        run(m, 4.6)
        ims = [compose(m)]
        s.close()
        notes.append(L.t10_firmware(m.m).decode())
        m, s = start()
        run(m, 1.2)
        L.t10_pin(m.m, 1, 28, 0)
        run(m, 7.3)
        ims.append(compose(m))
        if L.t10_lights(m.m) != 0xFE:
            bad.append(f"버튼 불이 켜지지 않음 {L.t10_lights(m.m):#x}")
        if len(np.unique(np.array(ims[-1]).reshape(-1, 3), axis=0)) < 60:             # LaFleur2는 단색 배경이라 129색
            bad.append("메인 메뉴 그림이 없음")
        if games:
            for _ in range(5):
                press(m, RIGHT, 1.3)
            press(m, OK, 2.0)
            press(m, DOWN, 1.0)
            press(m, DOWN, 1.0)
            press(m, OK, 3.0)
            ims.append(compose(m))
            press(m, OK, 5.0)
            ims.append(compose(m))
            on = L.t10_reg(m.m, 0xF0000000) >> 1 & 7
            if on != 2:
                notes.append(f"게임 화면 아님(레이어 {on:03b})")
                if "V303" not in name:         # V3.03에는 게임이 없다
                    bad.append("게임이 켜지지 않음")
        s.close()
    if shots:
        o = Image.new("RGB", (244 * len(ims), 324), (255, 0, 255))
        for i, im in enumerate(ims):
            if im:
                o.paste(im, (i * 244, 0))
        o.save(os.path.join(shots, name + ".png"))
    return name, notes, bad


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser()
    ap.add_argument("name", nargs="?", default="")
    ap.add_argument("-s")
    a = ap.parse_args()
    games = sorted(glob.glob(os.path.join(ROOT, "firmware", "samsung", "*GAMES.zip")))
    todo = {n: d for n, d in cases().items() if a.name.lower() in n.lower()}
    if not todo:
        print("건너뜀: firmware/samsung/에 공식 배포 zip이 없습니다")
        return 0
    fails = 0
    with concurrent.futures.ProcessPoolExecutor(5) as ex:
        for f in [ex.submit(one, n, *d, games[0] if games else None, a.s) for n, d in todo.items()]:
            name, notes, bad = f.result()
            fails += bool(bad)
            print("FAIL" if bad else "OK  ", name, *notes, *bad[:3], flush=True)
    print("실패", fails)
    return fails


if __name__ == "__main__":
    sys.exit(main())
