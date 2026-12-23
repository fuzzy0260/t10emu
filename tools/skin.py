"""삼성이 배포한 UI(스킨)나 다른 버전을 별도 data 폴더에 준비한다. 기존 data 폴더는 건드리지 않는다.
사용법: python tools/skin.py                 목록
        python tools/skin.py Night [폴더]    firmware/samsung/의 zip에서 꺼내 data-Night/에 넣고, 켜는 명령을 보여 준다
이름은 일부만 써도 된다. MSC(한국 등, USB 디스크)와 MTP가 모두 있으면 MSC를 고른다. MTP를 원하면 307MTP_Night처럼 쓴다."""
import glob
import os
import sys
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "core", "test"))
from official_check import cases


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    all_ = cases()
    if len(sys.argv) < 2:
        print("\n".join(all_) or "firmware/samsung/에 공식 배포 zip이 없습니다 (NOTES.md 출처 S13)")
        return 0
    hit = sorted((n for n in all_ if sys.argv[1].lower() in n.lower()), key=lambda n: ("MTP" in n, n))
    if not hit:
        print("그런 이름이 없습니다:", sys.argv[1])
        return 1
    name = hit[0]
    out = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "data-" + name.split("_")[-1]))
    if os.path.exists(out):
        print("이미 있는 폴더라 그대로 둡니다:", out)
        return 1
    rom, rsc = all_[name]
    base = "T10J" if "MTP" in name else "T10"
    os.makedirs(os.path.join(out, "user"))
    with open(os.path.join(out, base + ".ROM"), "wb") as f:
        f.write(rom)
    with open(os.path.join(out, "user", base + ".RSC"), "wb") as f:
        f.write(rsc)
    for z in glob.glob(os.path.join(ROOT, "firmware", "samsung", "*GAMES.zip"))[:1]:       # 게임도 넣어 둔다
        zipfile.ZipFile(z).extractall(os.path.join(out, "user"))
    print(f"{name} 준비 완료. 처음 켜면 설치 화면이 나오고, 끝나면 창을 닫았다가 다시 켭니다.")
    print(f'python "{os.path.abspath(os.path.join(ROOT, "tools", "play.py"))}" -d "{out}" -r "{os.path.join(out, base + ".ROM")}"')
    return 0


if __name__ == "__main__":
    sys.exit(main())
