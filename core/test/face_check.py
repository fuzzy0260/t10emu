"""기기 그림 확인: 에셋의 자리와 버튼 지도를 보고, 실제 창에서 그림의 버튼, 끌기, 홀드, 전원 끄기와 켜기를 해 본다. 화면 없는 환경에서는 못 돌린다.
사용법: python core/test/face_check.py [data 폴더]   (사본에서 실행한다)"""
import os
import shutil
import sys
import tempfile

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
import play

bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    tmp = tempfile.mkdtemp(prefix="t10face")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        os.makedirs(os.path.join(tmp, "user"))
        app = play.App(tmp, 1)
        scales, wrong = app.face.scales, []
        for s, i in scales.items():
            with play.Image.open(os.path.join(play.ASSETS, s, "button_map.png")) as im:
                for n, b in i["buttons"].items():
                    if im.getpixel((b["x"] + b["w"] // 2, b["y"] + b["h"] // 2)) != b["code"]:
                        wrong.append((s, n))
            for n, a in i["layers"].items():
                with play.Image.open(os.path.join(play.ASSETS, s, n)) as im:
                    if im.size != (a["w"], a["h"]) or a["x"] + a["w"] > i["canvas"]["w"] or a["y"] + a["h"] > i["canvas"]["h"]:
                        wrong.append((s, n))
        check("에셋의 자리와 버튼 지도", not wrong, f"크기 {len(scales)}개 {wrong[:3]}")
        spots = {b["code"]: (b["x"] + b["w"] // 2, b["y"] + b["h"] // 2) for b in app.face.info["buttons"].values()}
        errors, got, lag = [], {}, []
        app.root.report_callback_exception = lambda *e: (errors.append(repr(e[1])), app.root.destroy())

        def mouse(what, bit):
            x, y = spots[bit]
            app.face.canvas.event_generate(what, x=x, y=y)

        def shot(name):
            got[name] = np.array(play.compose(app.m)).astype(int)[40:150]          # 시각과 움직이는 그림을 뺀 배경

        def lit():                             # 창에 실제로 보이는 불
            return sum(b for k, b in play.PADS.items() if app.face.canvas.itemcget(app.face.items["light_" + k], "state") != "hidden")

        def script():
            """yield 한 만큼 기다린다(초)"""
            def click(bit):
                mouse("<ButtonPress-1>", bit)
                yield 0.15
                mouse("<ButtonRelease-1>", bit)
                yield 1.5
            got["boot"] = lit()
            yield 8.3
            got["on"] = lit()
            shot("music")
            yield from click(play.RIGHT)
            shot("video")
            yield from click(play.LEFT)
            mouse("<ButtonPress-1>", play.UP)
            seen = [app.held]
            yield 0.2
            got["fade"] = app.lights[list(play.PADS).index("up")]
            yield 0.5
            got["press"] = lit()
            for b in (play.OK, play.RIGHT):
                yield 0.05
                mouse("<B1-Motion>", b)
                seen.append(app.held)
            mouse("<ButtonRelease-1>", play.RIGHT)
            got["slide"] = seen + [app.held]
            yield 0.5
            got["rise"] = app.lights[list(play.PADS).index("up")]
            yield 1.0
            yield from click(play.HOLD)
            shot("before")
            yield from click(play.LEFT)
            shot("held")
            yield from click(play.HOLD)
            yield from click(play.LEFT)
            shot("free")
            lag.append(app.start + app.done - play.time.perf_counter())
            mouse("<ButtonPress-1>", play.POWER)
            for _ in range(50):
                yield 0.1
                if not app.m:
                    break
            got["off"] = app.m is None, app.root.title(), app.face.canvas.itemcget(app.face.screen, "state"), lit()
            mouse("<ButtonRelease-1>", play.POWER)
            yield 0.3
            mouse("<ButtonPress-1>", play.POWER)
            yield 0.2
            mouse("<ButtonRelease-1>", play.POWER)
            yield 8.3
            shot("again")
            app.close()

        run = script()

        def step():
            try:
                app.root.after(int(next(run) * 1000), step)
            except StopIteration:
                pass
        step()
        app.tick()
        app.root.mainloop()
        check("창이 오류 없이 돌았음", not errors and "again" in got, str(errors[:1]))
        if "again" in got:
            far = lambda a, b: abs(got[a] - got[b]).mean()
            check("그림의 오른쪽 버튼으로 이동", far("music", "video") > 20, f"{far('music', 'video'):.0f}")
            check("버튼 불이 신호대로 보임", (got["boot"], got["on"], got["press"]) == (0, 0xFE, 0xFE & ~play.UP), " ".join(hex(got[k]) for k in ("boot", "on", "press")))
            check("누른 버튼은 바로 꺼지고 떼면 서서히 켜짐", got["fade"] == 0 < got["rise"] < play.KEY_STEPS, f"누르고 0.2초 뒤 {got['fade']}, 떼고 0.5초 뒤 {got['rise']}/{play.KEY_STEPS}")
            check("끌면 버튼을 옮겨 감", got["slide"] == [play.UP, play.OK, play.RIGHT, 0], str(got["slide"]))
            check("홀드 중에는 터치가 안 먹음", far("before", "held") < 15, f"{far('before', 'held'):.0f}")
            check("홀드를 풀면 다시 먹음", far("held", "free") > 20, f"{far('held', 'free'):.0f}")
            check("전원을 길게 눌러 끔", got["off"][0] and "꺼짐" in got["off"][1] and got["off"][2:] == ("hidden", 0), str(got["off"]))
            check("다시 켜면 메뉴가 나옴", far("music", "again") < 15, f"{far('music', 'again'):.0f}")
            check("실시간으로 돎", lag[0] > -0.15, f"밀린 시간 {-lag[0]:.3f}초")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
