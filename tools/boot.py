"""펌웨어를 부팅하며 로그, 레지스터 접근, PC 분포를 출력한다.
사용법: python tools/boot.py [-t 초] [-n 출력할 줄 수] [-q] [-w 주소 ...]
  -q  레지스터 접근은 빼고 펌웨어 로그만 출력"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "core"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from screen import dump
from t10c import L, T10, TPS

ap = argparse.ArgumentParser()
ap.add_argument("-t", type=float, default=1.0)
ap.add_argument("-n", type=int, default=200)
ap.add_argument("-q", action="store_true")
ap.add_argument("-w", nargs="*", default=[])
ap.add_argument("-s", type=float, nargs="*", default=[], help="이 시각(초)의 화면을 screens/에 저장")
ap.add_argument("-d", help="저장장치 폴더 (예: data). 없으면 NAND 없이 부팅")
ap.add_argument("-D", action="store_true", help="디스크 요청도 출력")
a = ap.parse_args()
sys.stdout.reconfigure(encoding="utf-8")
LOGS = (0x20050AE0, 0x20050AE4, 0x20050AE8)       # 비어 있는 디버그 출력 함수
THREAD_CREATE = 0x2003C920
lines = []


def trace(k, addr, v, pc, t):
    if k == "H":
        if addr in LOGS:
            text = "LOG " + m.printf().strip()
        elif addr == THREAD_CREATE:
            text = f"THREAD {m.cstr(m.reg(1))!r} entry={m.reg(2):08x}"
        else:
            text = f"HIT {addr:08x} r0-3=" + " ".join(f"{m.reg(i):08x}" for i in range(4))
        lines.append(f"{t / TPS * 1000:9.3f}ms {text}  [lr={pc:08x}]")
    elif not a.q or k in "XDB":
        lines.append(f"{t / TPS * 1000:9.3f}ms {k} {addr:08x} {v:08x} pc={pc:08x}")


m = T10(trace=trace)
for w in (*LOGS, THREAD_CREATE, *(int(x, 16) for x in a.w)):
    L.t10_watch(m.m, w)
L.t10_pin(m.m, 1, 28, 1)      # 전원 스위치 (GPIOB28)
L.t10_pin(m.m, 1, 27, 1)      # HOLD 해제 (GPIOB27, 액티브 로우)
L.t10_pin(m.m, 0, 20, 1)      # 공장용 시리얼 지그 없음 (GPIOA20)
import time
L.t10_set_clock(m.m, int(time.time()) - time.altzone if time.localtime().tm_isdst else int(time.time()) - time.timezone)
store = None
if a.d:
    from t10store import Storage
    names = {(0, 0): "user read", (0, 1): "user WRITE", (1, 0): "hidden read", (1, 1): "hidden WRITE"}
    store = Storage(a.d, log=(lambda d, w, lba, n: lines.append(f"{L.t10_ticks(m.m) / TPS * 1000:9.3f}ms DISK {names[d, w]} {lba:#x} +{n}")) if a.D else None)
    m.attach(store)
pcs = collections.Counter()
end, why = int(a.t * TPS), "count"
while L.t10_ticks(m.m) < end and why == "count":
    why = m.run(20011)
    pcs[m.reg(15)] += 1
    while a.s and L.t10_ticks(m.m) >= a.s[0] * TPS:
        s = a.s.pop(0)
        dump(m, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "screens", f"{s:.2f}.png"))
print("\n".join(lines[-a.n:]))
print("stop:", why, "at", f"{L.t10_ticks(m.m) / TPS:.4f}s", "bus", hex(L.u5_bus_addr(m.cpu)))
print(m.state())
print("exceptions und/swi/pabt/dabt/irq:", [L.u5_exc_count(m.cpu, i) for i in range(1, 6)])
print("irq:", {i: L.t10_irq_count(m.m, i) for i in range(32) if L.t10_irq_count(m.m, i)})
print("pc:", [(hex(x), n) for x, n in pcs.most_common(12)])
print("lcd:", " ".join(f"{i:02x}={L.t10_reg(m.m, 0xF0000000 + i):x}" for i in range(0, 0x120, 4) if L.t10_reg(m.m, 0xF0000000 + i)))
if store:
    print("disk sectors {(drive, write): n}:", store.count, "folder changes:", store.close())
