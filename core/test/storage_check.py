"""저장장치 회귀 확인: 빈 드라이브에 T10.RSC를 넣고 켜면 펌웨어가 설치하고, 다시 켜면 시작 화면까지 가는지 본다.
임시 폴더에서 실행하므로 data/는 건드리지 않는다. T10.ROM / T10.RSC V3.06 기준."""
import os
import shutil
import struct
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import dump
from t10c import L, T10, TPS
from t10store import Storage

sys.stdout.reconfigure(encoding="utf-8")
RSC = os.path.join(ROOT, "firmware", "T10.RSC")


def boot(root, seconds):
    logs, bad = [], []

    def trace(k, a, v, pc, t):
        if k == "H":
            logs.append(m.printf())
        elif k in "XD":
            bad.append(f"{k} {a:08x} {v:08x} pc={pc:08x}")

    m = T10(trace=trace)
    s = Storage(root)
    m.attach(s)
    for w in (0x20050AE0, 0x20050AE4, 0x20050AE8):
        L.t10_watch(m.m, w)
    for port, bit in ((1, 28), (1, 27), (0, 20)):
        L.t10_pin(m.m, port, bit, 1)
    why = m.run(seconds * TPS)
    return m, s, logs, bad if why == "count" else bad + [why]


with tempfile.TemporaryDirectory() as root:
    user = os.path.join(root, "user")
    os.makedirs(os.path.join(user, "Music"))
    shutil.copy(RSC, user)
    with open(os.path.join(user, "Music", "한글 이름.txt"), "wb") as f:
        f.write(b"keep me" * 5000)

    m, s, logs, bad1 = boot(root, 4.3)
    n1 = s.close()
    hidden = open(os.path.join(root, "hidden.img"), "rb").read()
    data = open(RSC, "rb").read()
    missing, off = [], 0
    while off < len(data):                       # 구역: 시작 u32, 크기 u32(헤더 512바이트 포함), 내용
        start, size = struct.unpack_from("<II", data, off)
        if start != off or size <= 512:
            missing.append(hex(off))
            break
        skip = 1024 if off == 0 else 512          # 첫 구역은 본문 앞 색인 512바이트를 펌웨어가 다시 쓴다
        if data[off + skip:off + size] not in hidden:
            missing.append(hex(off))
        off += size
    checks = {
        "설치 부팅: 오류 없음": not bad1,
        "설치 부팅: 변경 내용을 폴더에 반영": n1 > 0,
        "펌웨어가 T10.RSC를 지움(trash로 이동)": not os.path.exists(os.path.join(user, "T10.RSC")),
        "RSC 7개 구역의 본문이 숨은 영역에 그대로 있음": not missing,
    }
    m, s, logs, bad2 = boot(root, 2.5)
    dump(m, os.path.join(ROOT, "screens", "storage_check.png"))
    n2 = s.close()
    checks.update({
        "두 번째 부팅: 오류 없음": not bad2,
        "두 번째 부팅: 다시 설치하지 않음": not s.count.get((1, 1), 0) > 1000,
        "기본 폴더 생성": n2 > 0 and all(os.path.isdir(os.path.join(user, d)) for d in ("Music", "Playlists", "Video", "SYSTEM")),
        "사용자 파일 보존": open(os.path.join(user, "Music", "한글 이름.txt"), "rb").read() == b"keep me" * 5000,
        "터치 초기화까지 진행": any("OT_INIT_start" in x for x in logs),
    })
    for k, ok in checks.items():
        print("OK  " if ok else "FAIL", k)
    if bad1 or bad2 or missing:
        print(bad1[:5], bad2[:5], missing)
sys.exit(0 if all(checks.values()) else 1)
