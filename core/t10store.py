"""저장장치: 사용자 드라이브는 PC의 폴더(u5folder), 숨은 영역(글꼴, 그림, 설정)은 파일 하나.

    s = Storage(dir)   dir/user = 사용자 폴더, dir/hidden.img = 숨은 영역, dir/trash = 기기가 지운 파일
    hidden=경로를 주면 숨은 영역만 다른 파일을 쓴다(UI마다 하나).
    m.attach(s); ... ; s.close()   close가 기기에서 바뀐 내용을 폴더에 반영한다.
"""
import ctypes as C
import os

from t10c import HERE
from u5folder import Folder

HIDDEN = 0x2A20A * 512


class Storage:
    def __init__(self, root, megabytes=4096, log=None, hidden=None):
        user = os.path.join(root, "user")
        os.makedirs(user, exist_ok=True)
        self.state = os.path.join(root, "drive.state")
        self.log = log
        saved = open(self.state, "rb").read() if os.path.exists(self.state) else None
        self.folder = Folder(os.path.join(HERE, "build", "t10core.dll"), user, os.path.join(root, "trash"), saved, megabytes)
        self.changed = self.folder.sync()
        if self.changed < 0:
            raise OSError("사용자 폴더가 드라이브 크기보다 큽니다")
        self.sectors = self.folder.nsect
        path = hidden or os.path.join(root, "hidden.img")
        self.hidden = open(path, "r+b" if os.path.exists(path) else "w+b")
        if os.path.getsize(path) < HIDDEN:
            self.hidden.write(b"\xff" * HIDDEN)      # 지워진 NAND
        self.count = {}

    def request(self, ud, drive, write, lba, n, buf):
        self.count[drive, write] = self.count.get((drive, write), 0) + n
        if self.log:
            self.log(drive, write, lba, n)
        if drive == 1:
            self.hidden.seek(lba * 512)
            if write:
                self.hidden.write(C.string_at(buf, n * 512))
            else:
                C.memmove(buf, self.hidden.read(n * 512), n * 512)
            return 0
        fn = self.folder.write if write else self.folder.read
        for i in range(n):
            if fn(lba + i, buf + i * 512):
                return -1
        return 0

    def close(self):
        """변경 개수를 돌려준다. 음수면 폴더에 반영하지 못한 것(u5folder.h의 u5f_commit 참고)."""
        n = self.folder.commit()
        if n >= 0:
            with open(self.state + ".tmp", "wb") as f:
                f.write(self.folder.state())
            os.replace(self.state + ".tmp", self.state)
        self.folder.close()
        self.hidden.close()
        return n
