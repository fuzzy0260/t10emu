"""T10.ROM의 헤더와 CRC, T10.RSC의 구역 목록을 검사한다.
사용법: python tools/t10info.py firmware/T10.ROM firmware/T10.RSC"""
import hashlib
import struct
import sys

POLY = int(f"{0x8001801B:032b}"[::-1], 2)
TABLE = []
for i in range(256):
    c = i
    for _ in range(8):
        c = (c >> 1) ^ POLY if c & 1 else c >> 1
    TABLE.append(c)


def crc(data):
    c = 0
    for b in data:
        c = (c >> 8) ^ TABLE[(c ^ b) & 255]
    return c


def check_rom(rom):
    crc_head, _, crc_all, length = struct.unpack_from("<4I", rom, 0x10)
    ok_len = length == len(rom)
    # 전체 CRC는 0x18을 0으로 두고, 앞부분 CRC는 0x18을 채운 뒤 계산한다. 0x10~0x17은 건너뛴다.
    ok_all = crc(rom[:0x10] + bytes(4) + rom[0x1C:]) == crc_all
    ok_head = crc(rom[:0x10] + rom[0x18:0x20000]) == crc_head
    print("ROM", rom[8:16].decode("ascii", "replace"), rom[0x20:0x24].decode("ascii", "replace"))
    print("  length", ok_len, " crc(all)", ok_all, " crc(128K)", ok_head)
    return ok_len and ok_all and ok_head


def check_rsc(rsc):
    print("RSC")
    pos = 0
    while pos + 512 <= len(rsc):
        start, size = struct.unpack_from("<2I", rsc, pos)
        if start != pos or size <= 512:
            break
        print(f"  {pos:#09x} size {size:#08x} {rsc[pos + 512:pos + 536]!r}")
        pos += size
    print("  end matches file size:", pos == len(rsc))
    return pos == len(rsc)


if __name__ == "__main__":
    rom, rsc = (open(p, "rb").read() for p in sys.argv[1:3])
    for name, d in (("ROM", rom), ("RSC", rsc)):
        print(name, len(d), hashlib.sha256(d).hexdigest())
    results = [check_rom(rom), check_rsc(rsc)]
    sys.exit(0 if all(results) else 1)
