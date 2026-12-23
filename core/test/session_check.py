"""앱이 쓰는 C 세션 계층(t10session.c) 확인: 설치, 화면, 전원, 홀드, 사용자 폴더, 상태 저장, 버전 바꾸기.
사용법: python core/test/session_check.py [basic|resume|video|select ...]   (firmware/의 T10.ROM, T10.RSC로 새로 설치한 임시 폴더에서 돌린다)
이름을 주지 않으면 네 부분을 동시에 돌린다. select는 firmware/samsung/의 공식 zip이 필요하다."""
import ctypes
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
from t10c import L, T10
from t10s import BOOTING, FAILED, HOLD, INSTALLING, OFF, ON, POWER, Session, firmwares

FW, ZIPS = os.path.join(ROOT, "firmware"), os.path.join(ROOT, "firmware", "samsung")
LEFT, BACK, OKAY, RIGHT = 0x02, 0x04, 0x10, 0x40
L.t10_screen.argtypes = [ctypes.c_void_p]
bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note, flush=True)


def start(d, files=("track1.mp3", "tone44.mp3"), to="Music", src=FW, **kw):
    u = os.path.join(d, "user")
    os.makedirs(os.path.join(u, to), exist_ok=True)
    for f in files:
        shutil.copy(os.path.join(HERE, f), os.path.join(u, to))
    return Session(src, d, u, **kw)


def boot(s):
    if s.state == INSTALLING:
        s.run(1)
    while s.state == BOOTING:
        s.run(1)
    s.run(1.5)


def play(s):
    s.tap(OKAY, after=1.5)                       # 노래 목록
    s.tap(OKAY, after=1.5)                       # 첫 곡 재생


def loud(s, since=0):
    return max((int(np.abs(x).max()) for x in s.heard[since:]), default=0)


def compose(s):
    import screen
    m = T10.__new__(T10)
    m.m = L.t10s_machine(s.s)
    return (np.array(screen.compose(m)).astype(int) * (L.t10_backlight(m.m) / 26700) ** (1 / 2.2)).astype(int)


def basic(d):
    s = start(d)
    check("처음 켜면 설치 상태", s.state == INSTALLING and s.ui == "T10V306MSC", s.ui)
    boot(s)
    check("설치하고 켜짐", s.state == ON and not s.note, s.note)
    check("부팅음이 들림", loud(s) > 3000 and set(s.rates) == {44100}, str(loud(s)))
    check("화면이 Python 합성과 같음", np.abs(compose(s) - s.screen()).max() == 0 and s.screen().std() > 20)
    lights = (L.t10s_lights, np.zeros(7, np.uint8))
    lights[0](s.s, lights[1].ctypes.data)
    check("버튼 불 7개", lights[1].min() > 200, str(lights[1].tolist()))
    before = s.screen()
    s.tap(HOLD)
    s.tap(OKAY)
    check("홀드 중에는 버튼이 듣지 않음", L.t10s_held(s.s) and s.track() is None)
    s.tap(HOLD, after=2)
    check("홀드 해제", not L.t10s_held(s.s))
    s.run(3)
    s.tap(OKAY, down=0.01)                       # 아주 짧게 눌러도 들어야 한다
    check("짧은 터치로 메뉴에 들어감", np.abs(s.screen() - before).mean() > 5)
    s.tap(OKAY, after=1.5)
    n = len(s.heard)
    s.run(1)
    t = s.track()
    check("재생과 곡 정보", bool(t) and t.count == 2 and t.elapsed_ms > 0 and loud(s, n) > 1000, t and t.text("title"))
    s.tap(POWER, down=0.5, after=4)
    check("0.5초로는 꺼지지 않음", s.state == ON and L.t10_screen(L.t10s_machine(s.s)) != 21)
    L.t10s_button(s.s, POWER, 1)
    s.run(0.5)
    early = L.t10_screen(L.t10s_machine(s.s)) == 21
    s.run(0.4)
    check("0.7초쯤 누르면 꺼지기 시작함", not early and L.t10_screen(L.t10s_machine(s.s)) == 21)
    for _ in range(60):
        if s.run(0.1) == OFF:
            break
    check("전원 스위치로 꺼짐", s.state == OFF and s.screen().max() == 0)
    L.t10s_button(s.s, POWER, 0)
    kept = sorted(f for _, _, fs in os.walk(os.path.join(d, "user")) for f in fs)
    shutil.copy(os.path.join(HERE, "tone48.mp3"), os.path.join(d, "user", "Music"))
    s.tap(POWER, down=0.6, after=0.5)
    check("0.6초로는 켜지지 않음", s.state == OFF)
    s.tap(POWER, down=0.8, after=0.1)
    boot(s)
    check("0.7초 누르면 다시 켜짐", s.state == ON and "tone44.mp3" in kept)
    play(s)
    t = s.track()
    check("꺼진 동안 넣은 곡이 보임", bool(t) and t.count == 3, t and t.count)
    s.close()


def resume(d):
    s = start(d)
    boot(s)
    play(s)
    s.run(1)
    # 저장한 기계와 원래 기계가 똑같이 진행되는가
    import ctypes as C
    m, n = L.t10s_machine(s.s), C.c_uint32()
    for f, r, a in (("save", C.c_void_p, [C.c_void_p, C.POINTER(C.c_uint32)]), ("load", C.c_int, [C.c_void_p, C.c_void_p, C.c_uint32]), ("buf_free", None, [C.c_void_p])):
        getattr(L, "t10_" + f).restype, getattr(L, "t10_" + f).argtypes = r, a
    was, pic = s.track(), s.screen()
    s.close()
    check("끄지 않고 닫으면 상태가 남음", os.path.exists(os.path.join(d, "resume.bin")), f"{os.path.getsize(os.path.join(d, 'resume.bin')) >> 20}MB")
    shutil.copytree(d, d + "2")
    try:
        two = []
        for k in (d, d + "2"):
            s = Session(FW, k, os.path.join(k, "user"), resume=True)
            if k == d:
                t = s.track()
                check("이어서 시작", s.state == ON and bool(t) and abs(t.elapsed_ms - was.elapsed_ms) < 200 and t.text("title") == was.text("title"), f"{was.elapsed_ms} -> {t and t.elapsed_ms}ms")
                check("화면이 닫을 때와 같음", np.abs(s.screen() - pic).max() == 0)
            s.run(2)
            two.append(np.concatenate(s.heard))
            if k == d:
                check("소리가 이어짐", loud(s) > 1000 and s.track().elapsed_ms > was.elapsed_ms + 1500, s.track().elapsed_ms)
                L.t10s_save(s.s, 1)
                L.t10s_save(s.s, 0)
                left = os.path.exists(os.path.join(d, "resume.bin"))
                s.tap(BACK)
                s.run(8)
                check("저장한 뒤에도 계속 돎", left and s.state == ON)
            s.close()
        n = min(map(len, two))
        check("같은 상태에서는 같은 소리", n > 80000 and np.array_equal(two[0][:n], two[1][:n]), n)
        # 이어서 시작을 끄면 조용히 껐다 켠다
        s = Session(FW, d, os.path.join(d, "user"), resume=False)
        check("이어서 시작을 끄면 새로 켜짐", s.state == BOOTING and s.time > 2 and not s.heard and "it did not switch off by itself" not in s.logs, f"{s.time:.1f}초 {s.logs}")
        boot(s)
        check("그 뒤 정상", s.state == ON)
        s.close()
        with open(os.path.join(d, "resume.bin"), "r+b") as f:
            f.seek(3000000)
            f.write(b"broken")
        s = Session(FW, d, os.path.join(d, "user"), resume=True)
        boot(s)
        check("상한 상태 파일은 버리고 켜짐", s.state == ON and any("cannot be used" in x for x in s.logs))
        s.close()
    finally:
        shutil.rmtree(d + "2", ignore_errors=True)


def video(d):
    for name in ("video.svi", "video.wmv"):
        k = os.path.join(d, name[-3:])
        os.makedirs(k)
        if os.path.exists(os.path.join(d, "ui")):
            shutil.copytree(os.path.join(d, "ui"), os.path.join(k, "ui"))
        s = start(k, (name,), "Video")
        boot(s)
        if not os.path.exists(os.path.join(d, "ui")):
            shutil.copytree(os.path.join(k, "ui"), os.path.join(d, "ui"))
        s.tap(RIGHT, after=1.5)                  # 메인 메뉴의 두 번째 항목이 동영상
        s.tap(OKAY, after=1.5)
        s.tap(OKAY, after=3)
        a = s.screen()
        check(name + " 재생 화면이 Python 합성과 같음", a.std() > 40 and np.abs(compose(s) - a).max() == 0, f"{a.std():.0f}")
        s.close()
        s = Session(FW, k, os.path.join(k, "user"), resume=True)
        b = s.screen()
        s.run(1)
        c = s.screen()
        check(name + " 재생 중 저장하고 이어서 재생", s.state == ON and np.abs(a - b).max() == 0 and np.abs(c - b).mean() > 0.01 and np.abs(compose(s) - c).max() == 0 and loud(s) > 500, f"{np.abs(c - b).mean():.2f}")
        s.close()


def select(d):
    if not os.path.isdir(ZIPS) or len(firmwares(ZIPS, os.path.join(d, "ui"))) < 24:
        print("건너뜀: firmware/samsung/에 공식 배포 zip이 없습니다")
        return
    s = start(d, src=ZIPS, ui="T10V307MSC_Night")
    boot(s)
    night = s.screen()
    check("zip에서 고른 UI로 켜짐", s.state == ON and s.ui == "T10V307MSC_Night", s.note)
    s.logs.clear()
    L.t10s_select(s.s, b"T10V306MTP")
    for _ in range(30):
        s.run(0.5)
        if s.ui == "T10V306MTP" and s.state == ON:
            break
    s.run(1.5)
    check("다른 버전으로 바뀜", s.state == ON and L.t10_firmware(L.t10s_machine(s.s)).decode() == "V3.06 MTP" and np.abs(s.screen() - night).mean() > 10, str(s.logs))
    check("스스로 꺼진 뒤 바뀜", not any("by itself" in x for x in s.logs))
    L.t10s_power_cycle(s.s)
    s.run(8)
    check("껐다 켜도 그대로", s.ui == "T10V306MTP" and s.state in (ON, BOOTING))
    L.t10s_select(s.s, b"T10V999MSC")
    for _ in range(50):
        s.run(0.5)
    check("없는 버전은 거절하고 되돌아옴", s.ui == "T10V306MTP" and s.state == ON and "업데이트 파일이 없습니다" in s.note, s.note)
    s.close()
    check("설치된 것 표시", sorted(n for n, i, _ in firmwares(ZIPS, os.path.join(d, "ui")) if i) == ["T10V306MTP", "T10V307MSC_Night"])


def times(d):
    """플레이어가 고쳐 쓴 파일의 시각이 옛 시각으로 돌아가도(안드로이드 공유 저장소) 이어서 시작하고, 정말 바뀌면 새로 켠다"""
    f = os.path.join(d, "user", "SYSTEM", "SYSTEM.VER")
    os.makedirs(os.path.dirname(f), exist_ok=True)
    with open(f, "w", newline="") as h:
        h.write("VER 9.99 KR UMS\r\nMODEL YP-T10\r\n")
    old = int(os.path.getmtime(f)) - 7200
    os.utime(f, (old, old))
    s = start(d)
    boot(s)
    play(s)
    s.run(1)
    s.close()
    check("플레이어가 SYSTEM.VER를 고쳐 씀", b"9.99" not in open(f, "rb").read() and os.path.getmtime(f) > old + 3600)
    for name, t, same in (("옛 시각으로 돌아간 파일은 이어서 시작", old, True), ("다시 켜도 이어서 시작", old, True), ("다른 시각이면 새로 켬", old + 600, False)):
        os.utime(f, (t, t))
        s = Session(FW, d, os.path.join(d, "user"), resume=True)
        s.run(0.5)
        went = any("the folder has changed" in x and "SYSTEM.VER" in x for x in s.logs)
        check(name, went != same and (not same or bool(s.track())), s.logs[-1:])
        s.close()


def media(d):
    """이어폰·알림 버튼: 재생 화면에서는 불이 꺼져 있어도 한 번에 듣고, 메뉴와 홀드에서는 아무것도 하지 않는다"""
    s = start(d, ("tone44.mp3", "tone48.mp3", "track1.mp3"))
    boot(s)
    now = lambda: (lambda t: t and (t.index, t.state))(s.track())
    key = lambda b, n=2.2: (L.t10s_media(s.s, b), s.run(n))[0]
    check("미디어 키: 메인 메뉴에서는 무시", key(RIGHT) == 0 and now() is None)
    play(s)
    check("미디어 키: 다음 곡", now() == (1, 1) and key(RIGHT) == 1 and now() == (2, 1), now())
    key(OKAY)
    s.run(13)                                    # 멈춰 두고 버튼 불이 꺼질 때까지 기다린다
    dark = not L.t10_lights(L.t10s_machine(s.s))
    check("미디어 키: 불이 꺼진 뒤 재생", dark and now() == (2, 3) and key(OKAY) == 1 and now() == (2, 1), now())
    s.run(11)                                    # 곡이 10초라 다음 곡으로 넘어가 있다
    a = now()
    check("미디어 키: 불이 꺼진 뒤 이전 곡", not L.t10_lights(L.t10s_machine(s.s)) and key(LEFT) == 1 and now()[0] in (a[0], a[0] - 1) and s.track().elapsed_ms < 2500, (a, now(), s.track().elapsed_ms))
    s.tap(HOLD)
    a = now()
    check("미디어 키: 홀드에서는 무시", key(OKAY) == 0 and now() == a)
    s.tap(HOLD)
    s.tap(BACK)
    a = now()
    check("미디어 키: 목록에서는 무시", key(OKAY) == 0 and now() == a and a[1] == 1, a)
    s.close()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    parts = sys.argv[1:]
    if not parts:
        env = dict(os.environ, PYTHONIOENCODING="utf-8")
        ps = [subprocess.Popen([sys.executable, __file__, p], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env) for p in ("basic", "resume", "video", "select", "media", "times")]
        for p in ps:
            sys.stdout.write(p.communicate()[0].decode("utf-8", "replace"))
        sys.exit(any(p.returncode for p in ps))
    for p in parts:
        tmp = tempfile.mkdtemp(prefix="t10ses")
        try:
            {"basic": basic, "resume": resume, "video": video, "select": select, "media": media, "times": times}[p](tmp)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(bad > 0)
