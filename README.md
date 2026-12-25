# t10emu — Samsung YP-T10 에뮬레이터

Samsung YP-T10 MP3 플레이어(Telechips **TCC7801**, 240×320 세로 화면)를 소프트웨어로 보존하기 위한 프로젝트입니다.
실기 덤프 없이 **공식 업데이트 파일만으로** 원래 펌웨어를 실행합니다. Windows 프로그램과 안드로이드 앱이 있습니다.

### [설치와 사용법: MANUAL.md](MANUAL.md) · [내려받기: Releases](https://github.com/fuzzy0260/t10emu/releases)

> 삼성 펌웨어는 저장소와 프로그램에 들어 있지 않습니다. 각자 가진 공식 업데이트 zip을 고르면 설치합니다.

## 할 수 있는 것 (0.4.1, 2026-12-25)

- 메뉴와 터치 버튼, 옆면 전원·홀드 스위치, 버튼 불과 화면 밝기
- 음악(MP3, MP2, WMA, OGG, AAC, M4A)과 DNSe 음장, 사진, 텍스트, 게임
- 음성 녹음(PC나 폰의 마이크), 동영상(SVI, WMV)
- 펌웨어 V3.03, V3.06, V3.07과 UI 10종 바꾸기
- PC나 폰의 폴더를 기기의 USB 드라이브로 사용
- 안드로이드: 화면을 끈 채 재생, 알림 조작, 작은 화면(PIP), 화면 확대

블루투스 헤드셋과 FM 라디오는 구현하지 않습니다. 순정 펌웨어의 버그는 고치지 않고 그대로 둡니다.

## 진행 상황

| 단계 | 상태 |
|---|---|
| 0. 공개 자료 조사 | 1차 완료 ([NOTES.md](NOTES.md)) |
| 1. 업데이트 파일 분석: 암호화, 헤더, 리소스, 보조 CPU 코드 | 1차 완료 ([NOTES.md](NOTES.md) 2-1, 2-2절) |
| 2. 부팅 | 완료: 초기화 끝까지 진행 |
| 3. 첫 화면 | 완료: 부팅 그림과 애니메이션 |
| 4. 버튼과 터치 입력 | 완료: 터치 버튼 7개 |
| 5. 저장장치 | 완료: 사용자 드라이브는 PC 폴더, 리소스는 `hidden.img` |
| 6. 음악 재생 | 완료: MP3, MP2, WMA, OGG, AAC, M4A와 DNSe 음장 |
| 7. 사진, 텍스트 | 완료 |
| 7-1. 게임, V3.03~V3.07, UI 10종 | 완료 |
| 8. 음성 녹음 | 완료: PC 마이크 입력, MP3로 저장 |
| 9. 동영상 | 완료: SVI(MPEG-4 + MP3), WMV(WMV3 Simple Profile + WMA) |
| 10. Windows 앱 | 완료 |
| 11. 안드로이드 앱 | 완료: Android 8.0 이상, 32·64비트 ARM. 갤럭시 S23 Ultra에서 시험 |

## 개발과 확인

앱 빌드는 [MANUAL.md](MANUAL.md#4-빌드) 4장에 있습니다. 아래의 Python 도구는 개발과 확인에만 씁니다.

Visual Studio(C++)와 Python(numpy, pillow, 소리는 sounddevice)이 필요합니다. `firmware/`에 `T10.ROM`을 넣습니다.

```
core\build.bat
python core\test\boot_check.py
python core\test\storage_check.py
python core\test\touch_check.py
python core\test\play_check.py
python core\test\format_check.py
python core\test\rate_check.py
python core\test\track_check.py
python core\test\volume_check.py
python core\test\viewer_check.py
python core\test\record_check.py
python core\test\video_check.py
python core\test\select_check.py
python core\test\face_check.py
python core\test\light_check.py
python core\test\official_check.py
python core\test\session_check.py
win\build.bat
python core\test\app_check.py
```

`session_check`는 앱이 쓰는 C 세션을, `app_check`는 실제 Windows 창을 확인합니다. `core\build_clang.bat`은 폰과 같은 컴파일러와 설정으로 코어를 만들며, `T10CORE` 환경 변수에 그 DLL 경로를 주면 같은 확인을 그 코어로 돌립니다.

처음 한 번은 `data\user\`에 `T10.RSC`를 복사하고 켭니다. 펌웨어가 설치를 마치면 파일을 지웁니다(`data\trash`로 이동). 그다음 다시 켭니다.

```
python tools\boot.py -t 5 -q -d data -s 4.9
python tools\boot.py -t 3 -q -d data -s 2.9
```

`touch`, `play`, `format`, `viewer`, `record`, `video` 확인은 설치가 끝난 뒤에 돌립니다. 설치가 끝나면 창으로 켭니다.

```
python tools\play.py
```

창에 실물 모양의 기기가 나오고, 재생 중에는 창 제목에 곡 정보가 나옵니다. 방향키, Enter(확인), Backspace(뒤로), M(메뉴)을 쓰거나 그림의 버튼을 마우스로 누릅니다. 버튼 불빛은 펌웨어가 켜고 끄는 대로 나오므로, 누른 버튼은 불이 꺼지고 가만히 두면 모두 꺼집니다. 화면 밝기도 기기의 설정 > 화면 설정(밝기 조절, 화면 꺼짐)을 따릅니다. 처음 값이 5라서 조금 어둡게 보이며, 10으로 올리면 원래 그림 밝기입니다. 크기는 모니터에 맞춰 고르며 `-x 1`, `-x 1.5`처럼 정할 수도 있습니다.

오른쪽 옆 스위치도 동작합니다. 아래쪽(P)을 0.7초쯤 누르고 있으면 꺼지고, 다시 누르면 켜집니다. 위쪽(H)을 누르면 홀드가 걸리거나 풀립니다. 버튼을 누른 채 끌면 손가락을 미끄러뜨린 것처럼 다음 버튼으로 옮겨 갑니다. 기기에서 녹음하는 동안에만 PC의 기본 마이크를 열며, `-M`을 붙이면 마이크를 쓰지 않습니다.

동영상은 320x240 이하의 `.svi`(MPEG-4 Simple Profile + MP3를 담은 AVI)와 `.wmv`(WMV3 Simple Profile, 영상 385kbps 이하 + WMA)가 재생됩니다. 다른 WMV는 기기가 거절합니다. 재생 중에는 기기를 눕혀 보는 방향으로 나옵니다.

이후 `data\user\`가 기기의 드라이브입니다. 켜기 전에 넣은 파일이 기기에 보이고, 기기에서 바뀐 내용은 끌 때 폴더에 반영됩니다.

`boot.py`는 펌웨어 로그를 출력하고 지정한 시각의 화면을 `screens/`에 저장합니다.

### 버전과 UI 바꾸기

`firmware/samsung/`에 삼성 공식 배포 zip을 넣어 두면(출처는 NOTES.md S12, S13) 창 위쪽 "버전/UI" 메뉴에서 V3.03, V3.06, V3.07(UI 10종)을 고를 수 있습니다. 고르면 기기가 껐다 켜지고, 처음 고른 것은 자동으로 설치합니다. 고른 것은 다음에 켤 때도 쓰입니다.

설치한 것은 `data\ui\`에 하나당 약 90MB로 남습니다. 음악 같은 사용자 파일(`data\user\`)은 모든 UI가 함께 쓰고, 기기 설정은 UI마다 따로입니다.

## 폴더

- `core/`: C 에뮬레이터 코어. `t10mach.c`가 TCC7801, `u5cpu.c`는 u5emu에서 복사한 ARM926 코어(메모리 영역 한도만 8→24)
- `core/u5folder.c`, `core/t10store.py`: PC 폴더 드라이브(u5emu에서 복사)와 숨은 영역
- `core/t10m4v.c`: MPEG-4 Simple Profile 디코더. 보조 CPU(ARM946)와 동영상 가속기가 하던 일을 대신합니다 (NOTES.md 2-11)
- `core/t10vc1.c`: WMV3(VC-1) Simple Profile 디코더. 부호표는 펌웨어에서 읽습니다
- `core/t10session.c`: 앱이 쓰는 완전한 플레이어(저장장치, 설치, 전원, 상태 저장, 화면). `t10fw.c`와 `t10zip.c`가 공식 zip을 읽고 설치합니다
- `win/`, `android/`: Windows 프로그램과 안드로이드 앱. `build_all.bat`이 둘 다 `dist/`에 만듭니다
- `core/t10bt.c`: 블루투스 칩의 명령 응답만 흉내 내는 모델
- `MANUAL.md`: 설치와 사용법
- `NOTES.md`: 하드웨어, 펌웨어 형식, 위험 요소, 출처
- `design/`: 기기 그림 에셋과 그리는 코드
- `tools/play.py`: 창에서 조작하기
- `tools/firmware.py`: 공식 zip에서 버전과 UI를 찾아 설치하기 (창의 "버전/UI" 메뉴가 사용)
- `tools/skin.py`: 사용자 파일까지 따로 쓰는 별도 폴더에 UI를 준비하기 (`firmware/samsung/`에 공식 zip 필요, 출처는 NOTES.md S12, S13)
- `tools/boot.py`, `tools/screen.py`: 부팅 로그와 화면 캡처
- `tools/t10info.py`: ROM의 CRC와 RSC 구역 검사
- `firmware/`: 업데이트 파일을 두는 곳 (Git 제외)
- `ref/`: 서비스 매뉴얼 등 참고 문서 (Git 제외, 출처는 NOTES.md)

## 관련 프로젝트

`u5emu`(Samsung YP-U5, STMP3770)의 C CPU 코어, 폴더 드라이브, Windows·안드로이드 앱 뼈대를 가져와 썼습니다.
