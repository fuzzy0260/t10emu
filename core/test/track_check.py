"""곡 정보 확인: 세 곡(MP3, OGG, 태그 없는 AAC)을 재생하며 t10_track이 주는 곡명, 가수, 앨범, 시간, 순번, 상태를 본다. AAC는 일시정지 뒤 이어지는지도 본다.
사용법: python core/test/track_check.py [data 폴더]   (data의 것과, firmware/samsung/에 zip이 있으면 공식 버전마다 하나씩 시험한다)"""
import concurrent.futures
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
OK, RIGHT, BACK = 0x10, 0x40, 0x04
# 기기의 목록 순서: 태그 없는 곡(영문 파일 이름)이 먼저다
SONGS = (("track3 태그 없음.aac", "track3 태그 없음", "", "", 14, 44100), ("track1.mp3", "가 첫 곡 Ünï", "가수 하나", "앨범 하나", 12, 44100),
         ("track2.ogg", "나 둘째 곡", "Second Artist", "Album Two", 9, 44100))


def one(name, src):
    from t10c import L, ROM, T10, TPS
    from t10store import Storage
    import firmware
    out = []

    def check(what, ok, note=""):
        out.append(("OK  " if ok else "FAIL") + f" {name}: {what} {note}")

    tmp = tempfile.mkdtemp(prefix="t10track")
    try:
        rom, hidden = ROM, None
        if src:
            for f in ("drive.state", "hidden.img"):
                shutil.copy(os.path.join(src, f), tmp)
        else:
            firmware.install(tmp, name)
            rom, hidden = os.path.join(firmware.place(tmp, name), "rom"), os.path.join(firmware.place(tmp, name), "hidden.img")
        music = os.path.join(tmp, "user", "Music")
        os.makedirs(music, exist_ok=True)
        for s in SONGS:
            shutil.copy(os.path.join(HERE, s[0].replace(" 태그 없음", "")), os.path.join(music, s[0]))
        if not src:                           # MTP판은 설치하고 처음 색인한 채로는 목록이 모두 첫 곡이 된다 (NOTES.md 2-12)
            store = Storage(tmp, hidden=hidden)
            m = T10(rom)
            m.attach(store)
            for port, bit in ((1, 28), (1, 27), (0, 20)):
                L.t10_pin(m.m, port, bit, 1)
            m.run(8 * TPS)
            store.close()
            L.t10_free(m.m)
        store = Storage(tmp, hidden=hidden)
        faults, why = [], set()
        m = T10(rom, lambda k, a, v, pc, t: faults.append((k, hex(a), hex(pc))) if k in "XD" else None)
        m.attach(store)
        L.t10_set_clock(m.m, 1798039800)
        for port, bit in ((1, 28), (1, 27), (0, 20)):
            L.t10_pin(m.m, port, bit, 1)

        def press(bit, settle):
            L.t10_touch(m.m, bit)
            why.add(m.run(0.12 * TPS))
            L.t10_touch(m.m, 0)
            why.add(m.run(settle * TPS))

        why.add(m.run(1.2 * TPS))
        L.t10_pin(m.m, 1, 28, 0)
        why.add(m.run(7.3 * TPS))
        check("재생 전에는 곡 없음", m.track() is None)
        press(OK, 1.8)
        press(OK, 2.0)
        for i, (file, title, artist, album, sec, hz) in enumerate(SONGS):
            if i:
                press(RIGHT, 2.0)
            t = m.track()
            got = t and (t.text("file"), t.text("title"), t.text("artist"), t.text("album"), t.index, t.count, t.state)
            check(f"{i + 1}번 곡의 이름과 순번", got == (file, title, artist, album, i + 1, len(SONGS), 1), str(got))
            if not t:
                break
            check(f"{i + 1}번 곡의 길이", abs(t.total_ms - sec * 1000) < 200 and abs(t.rate - hz) < 50 and 20 < t.kbps < 200, f"{t.total_ms}ms {t.rate}Hz {t.kbps}kbps")
            a = t.elapsed_ms
            why.add(m.run(1.0 * TPS))
            b = m.track().elapsed_ms
            check(f"{i + 1}번 곡의 시간이 1초에 1초씩", abs(b - a - 1000) < 80, f"{a} -> {b}ms")
            if i == 0:
                press(OK, 1.0)
                t = m.track()
                why.add(m.run(1.0 * TPS))
                check("일시정지: 시간이 멈춤", t.state == t.PAUSED and m.track().elapsed_ms == t.elapsed_ms, f"상태 {t.state}")
                press(OK, 2.0)
                u = m.track()
                check("AAC 이어서 재생", u.state == u.PLAYING and u.elapsed_ms > t.elapsed_ms + 300, f"{t.elapsed_ms} -> {u.elapsed_ms}ms")
        press(BACK, 1.0)
        t = m.track()
        check("목록으로 나가도 재생 중인 곡을 알려 줌", t and t.text("title") == SONGS[-1][1])
        check("오류 없이 실행", why == {"count"} and not faults, str(why) + str(faults[:3]))
        store.close()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return out


def main():
    import firmware
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    todo, seen = [("data", src)], set()
    for n in sorted(firmware.names()):
        v = firmware.split(n)[0]
        if v not in seen:
            seen.add(v)
            todo.append((n, None))
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(5) as ex:
        for out in ex.map(one, *zip(*todo)):
            print("\n".join(out), flush=True)
            bad += sum(x.startswith("FAIL") for x in out)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
