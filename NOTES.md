# 조사 기록

표기: **[확인]** 공개 자료에 적혀 있음 · **[추정]** 자료에서 미루어 판단함 · **[미확인]** 아직 근거 없음

## 1. 하드웨어

| 항목 | 내용 | 근거 |
|---|---|---|
| SoC | Telechips TCC7801 | [확인] S1, S2 |
| CPU | ARM926EJ-S + ARM946E-S, 200 MHz급 | [확인] S2 |
| 내부 SRAM | 96 KB | [확인] S2 |
| SDRAM | Eorex EM488M3244LBA | [확인] S1. 용량 32 MB는 품번으로 본 [추정] |
| NAND | Samsung K9LAG08U0M | [확인] S1. 용량별 모델 차이는 [미확인] |
| 코덱 | Wolfson WM1806 | [확인] S1, S2 |
| 블루투스·FM | Broadcom BCM2048 | [확인] S1 |
| LCD | 320×240 | 사용자 제보. 패널과 제어 칩은 [미확인] |
| 입력 | 터치 방향 패드, 전원/홀드 스위치 | [확인] S8. 터치 칩은 [미확인] |

S1에 서비스 매뉴얼 PDF(약 8.6 MB, 회로도 포함이라고 적혀 있음)가 첨부되어 있다. 아직 받지 않았다.
GPIO 배선, LCD, 터치 칩을 확인할 때 가장 먼저 볼 자료다.

## 2. 업데이트 파일

- [확인] `T10.ROM`과 `T10.RSC` 두 파일이다. EU판과 KR판이 있고 RSC는 둘이 같다(S1).
- [확인] 배포본에 따라 이름이 `T10J.rom`, `T10J.rsc`다(S7).
- [확인] 파일을 기기 루트에 복사하고 USB를 분리한 뒤 켜면 설치된다. 3~4회 켜야 끝났다는 사용자 글이 있다(S7).
- [미확인] ROM이 암호화되어 있는지.
- [추정] RSC는 UI 그림과 글꼴 등의 리소스다.

### Telechips "dual CRC" 형식 (S2, S4)

TCC7801을 쓰는 코원 D2의 업데이트 파일은 암호화되지 않은 SDRAM 이미지다(S3). T10도 같다면 아래 형식일 것이다 [추정].

| 오프셋 | 크기 | 내용 |
|---|---|---|
| 0x00 | 4 | `ldr pc, [pc, #n]`: 엔트리 주소 (SDRAM 0x20000000에 로드) |
| 0x04 | 4 | 매직 0x0106, 0xFFFF |
| 0x08 | 8 | 버전 문자열, 예: `Ver:0071` |
| 0x10 | 4 | CRC (앞 128 KB, 파일이 그보다 작으면 전체) |
| 0x14 | 4 | 0 |
| 0x18 | 4 | CRC (파일 전체. 128 KB 이상일 때) |
| 0x1C | 4 | 파일 전체 길이 |

CRC는 다항식 0x8001801B의 반전 CRC32이고, 0x10~0x17 바이트는 계산에서 뺀다. 0x18의 값을 먼저 구해 써 넣은 뒤 0x10의 값을 구한다.

`tcctool`에 T10 항목이 있다(S5): 제품 ID 0xB011, 로드 주소 0x20000000, SDCFG 0x62E97080.

## 3. 메모리와 레지스터 (S4, S6)

| 주소 | 블록 |
|---|---|
| 0x10000000 | SRAM |
| 0x20000000 | SDRAM |
| 0xE0000000대 | 부트 ROM (칩 버전 0xE0001FFC) [추정] |
| 0xF0000000 | LCD 컨트롤러 |
| 0xF0010000 | USB 2.0 |
| 0xF0053000 | NAND 컨트롤러 |
| 0xF0058000 | SD/MMC |
| 0xF0059000 | DAI (I2S 오디오) |
| 0xF005A000 | GPIO |
| 0xF005B000 | ECC |
| 0xF1000000 | 메모리 컨트롤러 |
| 0xF3000000 | 클럭 |
| 0xF3001000 | 인터럽트 컨트롤러 |
| 0xF3003000 | 타이머 |
| 0xF3004000 | ADC |

Rockbox의 `firmware/target/arm/tcc780x/`에 코원 D2용과 삼성 YP-P2용(`ypp2`) 코드가 있다. T10용은 없다.
Rockbox는 GPL이다. 코드를 가져오면 이 프로젝트에도 GPL 조건이 걸리므로, 지금은 레지스터 정보 참고용으로만 본다.

NAND 관리 구조(TNFTL)는 D2 기준으로 일부 분석되어 있다(S9). 처음에는 u5emu처럼 드라이브 계층에서 대체하는 방법을 우선 검토한다.

## 4. 위험 요소 (큰 순서)

1. **ROM 암호화**: 암호화되어 있고 키를 구할 수 없으면 업데이트 파일만으로는 진행할 수 없다.
2. **보조 CPU(ARM946E-S)**: 펌웨어가 쓰면 두 CPU의 실행과 통신을 함께 재현해야 한다. 공개 자료가 거의 없다.
3. **동영상 가속기**: 공개된 레지스터 자료를 찾지 못했다. 처음에는 제외한다.
4. **NAND에만 있는 데이터**: 일련번호, DRM 키, 공장 설정, 블루투스 주소 등.
5. **부트 ROM 함수**: 펌웨어가 호출하면 직접 구현해야 한다.
6. **속도**: U5보다 화면이 크고 CPU가 하나 더 있다. 특히 폰에서 확인이 필요하다.

## 5. 파일을 받으면 할 일

1. 크기, 해시, 버전, 지역을 기록한다.
2. 헤더와 CRC를 검사하고 엔트로피로 암호화 여부를 판단한다.
3. 엔트리부터 역어셈블하고 RTOS와 모듈 문자열을 찾는다.
4. 보조 CPU용 코드와 부트 ROM 호출을 찾는다.
5. RSC의 구조를 확인한다.
6. 0x20000000에 올려 u5emu의 CPU 코어 또는 Unicorn으로 첫 실행을 시도한다.

## 6. 확인하지 못한 자료

- GenerationMP3 포럼의 T10 펌웨어 수정 글(`forum.generationmp3.com`, t61666): 2026-12-23에 접속 시간 초과. ROM 수정 방법이 나와 있다면 암호화 여부의 단서가 된다.
- TCC7801 공식 데이터시트: 찾지 못함.

## 출처

- S1 https://www.rockbox.org/wiki/SamsungYPT10
- S2 https://www.rockbox.org/wiki/TelechipsInfo
- S3 https://www.rockbox.org/wiki/CowonD2Info
- S4 https://github.com/Rockbox/rockbox/blob/master/tools/telechips.c , https://github.com/Rockbox/rockbox/blob/master/firmware/export/tcc780x.h
- S5 https://github.com/Rockbox/rockbox/blob/master/utils/tcctool/tcctool.c
- S6 https://github.com/Rockbox/rockbox/tree/master/firmware/target/arm/tcc780x
- S7 https://forum.mp3store.pl/topic/32596-samsung-t10-firmware/
- S8 https://en.wikipedia.org/wiki/Samsung_T10
- S9 https://www.rockbox.org/wiki/TelechipsNAND
