"""버전/UI 선택 확인: 실제 창에서 UI를 바꿔 가며 설치, 화면, 사용자 파일 유지, 되돌리기, 기억을 본다. 화면 없는 환경에서는 못 돌린다.
사용법: python core/test/select_check.py [data 폴더]   (사본에서 실행한다. firmware/samsung/의 공식 zip 필요)"""
import os
import shutil
import sys
import tempfile
import tkinter as tk

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path[:0] = [os.path.join(ROOT, "core"), os.path.join(ROOT, "tools")]
import firmware
import play

bad = 0


def check(name, ok, note=""):
    global bad
    bad += not ok
    print("OK  " if ok else "FAIL", name, note)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "data")
    want = ["T10V307MSC_Night", "T10V306MTP", ""]
    if not all(n in firmware.names() for n in want if n):
        print("건너뜀: firmware/samsung/에 공식 배포 zip이 없습니다")
        return 0
    tmp = tempfile.mkdtemp(prefix="t10sel")
    try:
        for f in ("drive.state", "hidden.img"):
            shutil.copy(os.path.join(src, f), tmp)
        os.makedirs(os.path.join(tmp, "user"))
        with open(os.path.join(tmp, "user", "메모.txt"), "wb") as f:
            f.write(b"keep me")
        app = play.App(tmp, 1, remember=True)
        errors, shots, queue = [], [], list(want)
        app.root.report_callback_exception = lambda *e: (errors.append(e[1]), app.root.destroy())
        play.messagebox.showerror = play.messagebox.showwarning = lambda t, s: errors.append(s)

        def watch():
            if errors or app.stopped not in (None, "off"):
                app.root.destroy()
                return
            if not app.busy and app.m and app.done > 9:
                shots.append((app.name, app.root.title(), np.array(play.compose(app.m)).astype(int), play.L.t10_firmware(app.m.m).decode()))
                if not queue:
                    app.close()
                    return
                app.choose(queue.pop(0))
            app.root.after(100, watch)

        watch()
        app.tick()
        app.root.mainloop()
        check("오류 없이 네 번 켜짐", not errors and [s[0] for s in shots] == [""] + want, str(errors[:1]))
        if len(shots) == 4:
            diff = [abs(shots[i][2] - shots[0][2])[40:170].mean() for i in range(4)]    # 시각과 움직이는 그림을 뺀 배경
            check("Night 화면이 기본과 다름", diff[1] > 10, f"{diff[1]:.0f}")
            check("MTP로 전환됨", "V3.06 MTP" in shots[2][3] and "V3.06 MTP" in shots[2][1], shots[2][3])
            check("원래 것으로 돌아옴", diff[3] < 3, f"{diff[3]:.1f}")
        p = os.path.join(tmp, "user", "메모.txt")
        check("사용자 파일이 그대로 있음", os.path.exists(p) and open(p, "rb").read() == b"keep me")
        with open(os.path.join(tmp, "selected.txt"), "w") as f:
            f.write(want[0])
        app = play.App(tmp, 1, remember=True)
        check("고른 것을 기억함", app.name == want[0], app.root.title())
        app.close()
        try:
            firmware.names = lambda: {"T10V000MSC_X": (__file__, None)}
            firmware.install(tmp, "T10V000MSC_X")
            left = True
        except Exception:
            left = os.path.exists(firmware.place(tmp, "T10V000MSC_X")) or os.path.exists(firmware.place(tmp, "T10V000MSC_X") + ".tmp")
        check("설치에 실패하면 흔적을 남기지 않음", not left)
        if os.environ.get("SHOT") and shots:
            play.Image.fromarray(np.concatenate([s[2] for s in shots], 1).astype("u1")).save(os.environ["SHOT"])
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("실패", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
