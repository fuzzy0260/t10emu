"""core/t10session.c를 Python에서 쓰는 얇은 껍데기 (확인용). 앱은 이 C 코드를 직접 쓴다."""
import ctypes as C

import numpy as np

from t10c import L, TPS, Track

P, S, U = C.c_void_p, C.c_char_p, C.c_uint32
LOG = C.CFUNCTYPE(None, P, S)
PCM = C.CFUNCTYPE(None, P, P, U, U)
ON, BOOTING, OFF, FAILED, INSTALLING = range(5)
POWER, HOLD = 1, 3


class Conf(C.Structure):
    _fields_ = [("sources", S), ("data", S), ("user", S), ("ui", S), ("east", C.c_int32), ("volume", C.c_int32), ("ud", P),
                ("log", LOG), ("audio", PCM), ("audio_in", PCM), ("resume", C.c_int32)]


class Fw(C.Structure):
    _fields_ = [("name", C.c_char * 48), ("installed", C.c_int), ("available", C.c_int)]


for name, res, args in (("open", P, [P]), ("close", None, [P]), ("run", C.c_int, [P, C.c_uint64]), ("time", C.c_uint64, [P]), ("state", C.c_int, [P]), ("note", S, [P]),
                        ("ui", S, [P]), ("select", None, [P, S]), ("button", None, [P, C.c_int, C.c_int]), ("held", C.c_int, [P]), ("media", C.c_int, [P, C.c_int]), ("power_cycle", None, [P]),
                        ("set_start_volume", None, [P, C.c_int]), ("save", C.c_int, [P, C.c_int]), ("screen", C.POINTER(U), [P, C.POINTER(U)]), ("lights", C.c_int, [P, P]),
                        ("lit", C.c_int, [P]), ("track", C.c_int, [P, P]), ("recording", C.c_int, [P]), ("machine", P, [P])):
    f = getattr(L, "t10s_" + name)
    f.restype, f.argtypes = res, args
L.t10fw_list.argtypes = [S, S, P, C.c_int]
L.t10fw_install.argtypes, L.t10fw_install.restype = [S, S, S], S


def firmwares(sources, installed):
    a = (Fw * 64)()
    return [(x.name.decode(), bool(x.installed), bool(x.available)) for x in a[:L.t10fw_list(sources.encode(), installed.encode(), a, 64)]]


class Session:
    def __init__(self, sources, data, user, ui="", volume=30, resume=False, east=32400, mic=None):
        self.logs, self.heard, self.rates = [], [], []

        def audio(ud, p, n, hz):
            self.heard.append(np.ctypeslib.as_array(C.cast(p, C.POINTER(C.c_int16)), (n, 2)).copy())
            self.rates.append(hz)

        def audio_in(ud, p, n, hz):
            if mic:
                np.ctypeslib.as_array(C.cast(p, C.POINTER(C.c_int16)), (n, 2))[:] = mic(n, hz)

        self.conf = Conf(sources.encode(), data.encode(), user.encode(), ui.encode(), east, volume, None, LOG(lambda ud, m: self.logs.append(m.decode())),
                         PCM(audio), PCM(audio_in), int(resume))
        self.s = L.t10s_open(C.byref(self.conf))
        if not self.s:
            raise RuntimeError("t10s_open")

    def run(self, seconds):
        return L.t10s_run(self.s, int(seconds * TPS))

    def tap(self, b, down=0.1, after=1.0):
        L.t10s_button(self.s, b, 1)
        self.run(down)
        L.t10s_button(self.s, b, 0)
        return self.run(after)

    def screen(self):
        n = U()
        a = np.ctypeslib.as_array(L.t10s_screen(self.s, C.byref(n)), (320, 240)).copy()
        return np.stack((a >> 16 & 255, a >> 8 & 255, a & 255), 2).astype(int)

    def track(self):
        t = Track()
        return t if L.t10s_track(self.s, C.byref(t)) else None

    def close(self):
        L.t10s_close(self.s)
        self.s = None

    state = property(lambda self: L.t10s_state(self.s))
    note = property(lambda self: L.t10s_note(self.s).decode())
    ui = property(lambda self: L.t10s_ui(self.s).decode())
    time = property(lambda self: L.t10s_time(self.s) / TPS)
