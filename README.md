# t10emu — Samsung YP-T10 에뮬레이터

Samsung YP-T10 MP3 플레이어(Telechips **TCC7801**, 320×240 LCD)를 소프트웨어로 보존하기 위한 프로젝트입니다.
실기 덤프 없이 **공식 업데이트 파일만으로** 원래 펌웨어를 실행하는 것이 목표입니다.

> 펌웨어(`T10.ROM`, `T10.RSC`)는 저장소에 넣지 않습니다. 각자 가진 파일을 `firmware/`에 넣어 사용합니다.

## 현재 상태 (2026-12-23)

**부팅 화면까지 나옵니다.** V3.06 펌웨어가 OS를 시작하고 초기화를 마친 뒤 NAND를 찾습니다. 저장장치가 아직 없어서 메뉴 화면으로는 넘어가지 못합니다.

| 단계 | 상태 |
|---|---|
| 0. 공개 자료 조사 | 1차 완료 ([NOTES.md](NOTES.md)) |
| 1. 업데이트 파일 분석: 암호화, 헤더, 리소스, 보조 CPU 코드 | 1차 완료 ([NOTES.md](NOTES.md) 2-1, 2-2절) |
| 2. 부팅 | 완료: 초기화 끝까지 진행 |
| 3. 첫 화면 | 완료: 부팅 그림과 애니메이션 |
| 4. 버튼과 터치 입력 | 시작 전 |
| 5. 저장장치 | 시작 전 |
| 6. 음악 재생 | 시작 전 |
| 7. 동영상 | 6단계 뒤에 진행 여부 판단 |

## 실행

Visual Studio(C++)와 Python(numpy, pillow)이 필요합니다. `firmware/`에 `T10.ROM`을 넣습니다.

```
core\build.bat
python core\test\boot_check.py
python tools\boot.py -t 4 -q -s 1 3.9
```

`boot.py`는 펌웨어 로그를 출력하고 지정한 시각의 화면을 `screens/`에 저장합니다.

## 폴더

- `core/`: C 에뮬레이터 코어. `t10mach.c`가 TCC7801, `u5cpu.c`는 u5emu에서 복사한 ARM926 코어(메모리 영역 한도만 8→24)
- `NOTES.md`: 하드웨어, 펌웨어 형식, 위험 요소, 출처
- `tools/boot.py`, `tools/screen.py`: 부팅 로그와 화면 캡처
- `tools/t10info.py`: ROM의 CRC와 RSC 구역 검사
- `firmware/`: 업데이트 파일을 두는 곳 (Git 제외)
- `ref/`: 서비스 매뉴얼 등 참고 문서 (Git 제외, 출처는 NOTES.md)

## 관련 프로젝트

`u5emu`(Samsung YP-U5, STMP3770)의 C CPU 코어, 폴더 드라이브, Windows·안드로이드 앱 뼈대를 재사용할 후보로 봅니다.
