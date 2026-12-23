"""ctypes wrapper around core/build/t10core.dll."""
import ctypes as C
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROM = os.path.join(HERE, "..", "firmware", "T10.ROM")
STOP = {0: "count", 1: "wfi", 2: "bus error", 3: "pc"}
TPS = 96_000_000
DISK = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int, C.c_int, C.c_uint32, C.c_uint32, C.c_void_p)
TRACE = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_uint32, C.c_uint32, C.c_uint32, C.c_uint64)


class Track(C.Structure):
    """t10track.h의 t10track. 이름은 bytes(UTF-8)이므로 text()로 읽는다."""
    _fields_ = [(n, C.c_uint32) for n in ("state", "elapsed_ms", "total_ms", "index", "count", "rate", "kbps")] + \
               [(n, C.c_char * 768) for n in ("title", "artist", "album", "file")]
    PLAYING, PAUSED = 1, 3

    def text(self, name):
        return getattr(self, name).decode("utf-8", "replace")


L = C.CDLL(os.environ.get("T10CORE") or os.path.join(HERE, "build", "t10core.dll"))      # T10CORE: 다른 컴파일러로 만든 코어를 확인할 때
P, U, Q, I = C.c_void_p, C.c_uint32, C.c_uint64, C.c_int
for name, res, args in (
    ("t10_new", P, [C.c_char_p, U]), ("t10_free", None, [P]), ("t10_cpu", P, [P]), ("t10_firmware", C.c_char_p, [P]), ("t10_set_trace", None, [P, TRACE, P]),
    ("t10_run", I, [P, Q]), ("t10_ticks", Q, [P]), ("t10_read", I, [P, U, P, U]), ("t10_write", I, [P, U, C.c_char_p, U]),
    ("t10_reg", U, [P, U]), ("t10_set_reg", None, [P, U, U]), ("t10_irq_count", U, [P, I]),
    ("t10_set_disk", None, [P, DISK, P, U]), ("t10_touch", None, [P, U]), ("t10_lights", U, [P]), ("t10_light", I, [P, U]), ("t10_backlight", I, [P]), ("t10_audio", U, [P, P, U]), ("t10_audio_hz", U, [P]), ("t10_recording", I, [P]), ("t10_mic", None, [P, P, U]), ("t10_volume", I, [P, I]), ("t10_codec", U, [P, U]), ("t10_play", U, [P, P, U]), ("t10_set_start_volume", None, [P, I]), ("t10_set_clock", None, [P, C.c_int64]), ("t10_clock", C.c_int64, [P]), ("t10_watch", None, [P, U]), ("t10_track", I, [P, P]), ("t10_adc", None, [P, I, I]), ("t10_pin", None, [P, I, I, I]),
    ("u5_get_reg", U, [P, I]), ("u5_set_reg", None, [P, I, U]), ("u5_get_cpsr", U, [P]), ("u5_get_spsr", U, [P]),
    ("u5_bus_addr", U, [P]), ("u5_exc_count", U, [P, I]), ("u5_set_stop_pc", None, [P, U]), ("u5_get_cp15", U, [P, I, I, I]),
    ("u5_run", I, [P, Q]), ("u5_branch", None, [P, U]),
):
    f = getattr(L, name)
    f.restype, f.argtypes = res, args


class T10:
    def __init__(self, rom=ROM, trace=None):
        data = open(rom, "rb").read()
        self.m = L.t10_new(data, len(data))
        self.cpu = L.t10_cpu(self.m)
        self._cb = TRACE(lambda ud, k, a, v, pc, t: trace(chr(k), a, v, pc, t)) if trace else None
        if self._cb:
            L.t10_set_trace(self.m, self._cb, None)

    def attach(self, store):
        """store: t10store.Storage"""
        if not L.t10_firmware(self.m):
            raise ValueError("주소를 모르는 펌웨어 버전이라 저장장치를 붙일 수 없습니다 (NOTES.md 2-10)")
        self._disk = DISK(store.request)
        L.t10_set_disk(self.m, self._disk, None, store.sectors)

    def track(self):
        """재생 중이거나 일시정지한 곡(Track). 없으면 None"""
        t = Track()
        return t if L.t10_track(self.m, C.byref(t)) else None

    def run(self, ticks):
        return STOP[L.t10_run(self.m, int(ticks))]

    def reg(self, i):
        return L.u5_get_reg(self.cpu, i)

    def read(self, a, n):
        b = C.create_string_buffer(n)
        if L.t10_read(self.m, a, b, n):
            raise ValueError(hex(a))
        return b.raw

    def u32(self, a):
        return struct.unpack("<I", self.read(a, 4))[0]

    def state(self):
        r = [self.reg(i) for i in range(16)]
        return " ".join(f"r{i}={v:08x}" for i, v in enumerate(r)) + f" cpsr={L.u5_get_cpsr(self.cpu):08x} spsr={L.u5_get_spsr(self.cpu):08x}"

    def cstr(self, a, n=200):
        try:
            return self.read(a, n).split(b"\0")[0].decode("cp949", "replace")
        except ValueError:
            return f"<{a:08x}>"

    def printf(self):
        """현재 레지스터를 printf 인자로 보고 문자열을 만든다."""
        import re
        args = [self.reg(1), self.reg(2), self.reg(3)] + [self.u32(self.reg(13) + 4 * i) for i in range(8)]

        def one(mt):
            k = mt.group(2)
            if k == "%":
                return "%"
            v = args.pop(0) if args else 0
            if k == "s":
                return self.cstr(v)
            if k == "c":
                return chr(v & 255)
            if k in "di":
                v = v - (1 << 32) if v >> 31 else v
            return f"{v:{mt.group(1)}{'x' if k in 'xXp' else 'd'}}"
        return re.sub(r"%(0?\d*)(?:\.\d+)?l*([%scdiuxXp])", one, self.cstr(self.reg(0)))
