"""부팅 회귀 확인: 저장장치 없이 전원 켜기부터 NAND 탐색까지 진행하는지 본다. T10.ROM V3.06 기준.
그 뒤로는 글꼴이 없어 펌웨어가 잘못된 주소를 읽으므로(시계가 유효할 때 3.3921초, 무효면 505ms 늦음) 직전까지만 실행한다. 저장장치 포함 확인은 storage_check.py."""
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from screen import compose
from t10c import L, T10, TPS

sys.stdout.reconfigure(encoding="utf-8")
logs, nand = [], []


def trace(k, a, v, pc, t):
    if k == "H":
        logs.append(m.printf())
    elif k == "W" and a == 0xF0053000:
        nand.append(v)
    elif k == "X":
        logs.append(f"BUS ERROR {a:08x} pc={pc:08x}")


m = T10(trace=trace)
L.t10_set_clock(m.m, 1798039800)            # 2026-12-23 15:30
for w in (0x20050AE0, 0x20050AE4, 0x20050AE8):
    L.t10_watch(m.m, w)
for port, bit in ((1, 28), (1, 27), (0, 20)):
    L.t10_pin(m.m, port, bit, 1)
why = m.run(3.3915 * TPS)
im = compose(m, os.path.join(ROOT, "screens", "boot_check.png"))
checks = {
    "버스 오류 없이 3.39초 실행": why == "count" and not any("BUS" in x for x in logs),
    "CPU 예외 없음(IRQ 제외)": not any(L.u5_exc_count(m.cpu, i) for i in (1, 2, 3, 4)),
    "OS 타이머 인터럽트": L.t10_irq_count(m.m, 6) > 4000,
    "전원 스위치 인식": any("power Switch on" in x for x in logs),
    "부팅 화면 240x320": im is not None and im.size == (240, 320) and len(im.getcolors(1 << 20)) > 1000,
    "NAND 리셋(FF)과 ID 읽기(90)": nand[:2] == [0xFF, 0x90],
    "초기화 완료 로그": any("DEMON RELEASE SEMA" in x for x in logs),
}
for k, ok in checks.items():
    print("OK  " if ok else "FAIL", k)
cur = m.u32(0x21165448)
print("현재 태스크:", m.cstr(cur + 0x10, 8) if cur else "없음")
sys.exit(0 if all(checks.values()) else 1)
