# 조사 기록

표기: **[확인]** 공개 자료에 적혀 있음 · **[추정]** 자료에서 미루어 판단함 · **[미확인]** 아직 근거 없음

## 1. 하드웨어

| 항목 | 내용 | 근거 |
|---|---|---|
| SoC | Telechips TCC7801 | [확인] S1, S2 |
| CPU | ARM926EJ-S + ARM946E-S, 200 MHz급 | [확인] S2 |
| 내부 SRAM | 96 KB | [확인] S2 |
| SDRAM | Eorex EM488M3244LBA | [확인] S1, S10. 32 MB, 32비트, 주소 0x20000000 |
| NAND | 부품표의 QB 모델은 K9LAG08U0M(16 Gbit), AB 모델은 K9HBG08U1M(32 Gbit) | [확인] S10 |
| 코덱 | Wolfson WM1808 | [확인] S10의 회로도와 부품표. S1, S2에는 WM1806으로 되어 있음 |
| 블루투스·FM | Broadcom BCM2048 | [확인] S1 |
| LCD | 2.0" 320×240, RGB 6:6:6, 패널 TS-200L-001A | [확인] S10. 패널 제어 칩은 [미확인] |
| 입력 | 터치 패드, 전원/홀드 스위치, 리셋 버튼 | [확인] S10. 터치 칩은 [미확인] |

서비스 매뉴얼(S10)은 `ref/service_manual/`에 있다(Git 제외, 57쪽). 아래는 회로도에서 읽은 내용이다.

### 1-1. 부트 모드 배선 (매뉴얼 7-4쪽)

| 핀 | 배선 | 뜻 (같은 쪽의 표) |
|---|---|---|
| XA[1:0] | 둘 다 GND = 00 | **ARM926 Only** (11이면 두 코어 모두) |
| XA2 | GND = 0 | Normal Speed |
| XA[6:3] + HXD[3:0] | 0001 + 0010 | NAND에서 부팅, 실패하면 USB |
| HXD2 | PWR_IN_CPU와 EXT_PWR의 AND | 둘 다 1이면 USB 부팅(FWDN 복구 모드) |

보조 CPU(ARM946)는 꺼진 채로 부팅한다. 펌웨어가 나중에 켤 가능성은 남아 있다 [미확인]. ROM에서 확인할 것.

### 1-2. CPU 핀 연결 (매뉴얼 7-5쪽)

| 기능 | 신호 → 핀 |
|---|---|
| LCD 데이터 | RED LPD17~12, GREEN LPD11~6, BLUE LPD5~0, DE LBIAS, PCLK LCK, HSYNC LHS, VSYNC LVS |
| LCD 제어 | RST CCKO/GPIO9, CS CPWDN, 클럭·데이터 SCLK1·SDA1(I2C1 핀), STATUS MMC1_D5, DETECT MMC1_MS_D3 |
| 백라이트 | LED_CTL GPIO26 → AAT3151 EN/SET |
| 터치 | T_CLK CCK, T_DATA CPD7, T_ACK CVS |
| 전원/홀드 | PWR_IN_CPU EINT2, HOLD(액티브 로우) CHS, 전원 유지 PWR_ON GPIO2 |
| 오디오 | BCLK, LRCK, MCLK, DAO, DAI. 코덱 제어는 I2C0(SCLK0, SDA0), MUTE GPIO4 |
| 이어폰 감지 | HP_DET(액티브 로우) GPIO27 |
| 블루투스 | UART0(흐름 제어 포함), BT_RST CPD5, BT_WAKE MMC1_D4 |
| 시리얼 | UART1 TX/RX → 24핀 커넥터 14/13번. 로그 출력 후보 [추정] |
| 외부 전원 | EXT_PWR EINT3, AIN1, GPIOD22 |
| 배터리 | BATT_LEV AIN0 |
| RTC | RTC_INT EINT0, PMWKUP, CPD2 |
| 클럭 | 12 MHz, 32.768 kHz |

- LCD 패널은 두 종류이며 LCD_DETECT로 구분한다: AUO = 연결 없음(풀업, 1), E-LITECOM = GND(0). 에뮬레이터는 한쪽 값으로 고정하면 된다.
- 터치 패드는 부품표에 `YP-T10, K3, K5` 공용으로 적혀 있다. 터치 칩은 클럭·데이터·ACK 3선이며 통신 규약은 펌웨어에서 알아내야 한다.
- 핀 이름과 GPIO 포트·비트 번호의 대응은 아직 정리하지 않았다.

## 2. 업데이트 파일

- [확인] `T10.ROM`과 `T10.RSC` 두 파일이다. EU판과 KR판이 있고 RSC는 둘이 같다(S1).
- [확인] 배포본에 따라 이름이 `T10J.rom`, `T10J.rsc`다(S7).
- [확인] 파일을 기기 루트에 복사하고 USB를 분리한 뒤 켜면 설치된다. 3~4회 켜야 끝났다는 사용자 글이 있다(S7).
- [확인] V3.06은 암호화되어 있지 않다(2-1절).
- [확인] 설치 중 화면에 Font, Image, AUI Upgrading이 차례로 나온다(S10). 공장용 도구 FWDN은 ROM과 함께 `*.FNT`, `*.AUI`, `*.IMG`를 쓴다(S10).
- [확인] RSC에 글꼴, 그림, 효과음(AUI)이 들어 있다(2-2절).
- [확인] 빈 NAND에도 FWDN으로 ROM과 위 파일들을 넣어 기기를 되살릴 수 있다(S10). 이때 블루투스 주소는 따로 텍스트 파일로 넣는다.

### Telechips "dual CRC" 형식 (S2, S4)

TCC7801을 쓰는 코원 D2의 업데이트 파일은 암호화되지 않은 SDRAM 이미지다(S3). T10 V3.06도 같은 형식이다 [확인].

| 오프셋 | 크기 | 내용 |
|---|---|---|
| 0x00 | 4 | `ldr pc, [pc, #n]`: 엔트리 주소 (SDRAM 0x20000000에 로드) |
| 0x04 | 4 | 매직 0x0106, 0xFFFF |
| 0x08 | 8 | 버전 문자열, 예: `Ver:0071` |
| 0x10 | 4 | CRC (앞 128 KB, 파일이 그보다 작으면 전체) |
| 0x14 | 4 | 0 |
| 0x18 | 4 | CRC (파일 전체. 128 KB 이상일 때) |
| 0x1C | 4 | 파일 전체 길이 |

CRC는 다항식 0x8001801B의 반전 CRC32이고, 0x10~0x17 바이트는 계산에서 뺀다. 0x18을 0으로 두고 전체 CRC를 구해 0x18에 써 넣은 뒤 0x10의 값을 구한다.

`tcctool`에 T10 항목이 있다(S5): 제품 ID 0xB011, 로드 주소 0x20000000, SDCFG 0x62E97080.

### 2-1. T10.ROM V3.06 분석 (2026-12-23)

| 파일 | 크기 | SHA-256 |
|---|---|---|
| T10.ROM | 3,566,536 | d49b97facec233d0832ae2a09bbdae72aeadcd8a7303b5e24ed204e9b11b3a02 |
| T10.RSC | 23,960,576 | 71b34864487960ca6f30c5bbbcc6e0d64ea21c9cd9f860ec63c632530d8ac32c |

출처는 개인 블로그의 재배포본(S11)이다. 지역은 [미확인].

- [확인] 헤더 길이와 CRC 두 개가 모두 맞는다(`tools/t10info.py`). 손상은 없다. CRC는 누구나 다시 계산할 수 있으므로 삼성 원본이라는 증명은 아니다.
- [확인] 파일 날짜(2008-05-29)와 ROM 안의 빌드 날짜 문자열(`May 29 2008`)이 같다.
- [확인] 엔트리는 0x20000064. 평문 ARM/Thumb 코드이고 소스 경로가 남아 있다(`F:\T10PJT\T10_CSPJT\...`).
- [확인] Unicorn에서 임시로 실행하면 GPIO, SDRAM, 클럭, 인터럽트 컨트롤러 초기화까지 진행하고 0x201901DC에서 0x2FE0000C에 쓰다가 멈춘다. 이 주소는 SDRAM의 반복(mirror) 영역이며, 2-3절의 구현에서는 여기를 지나간다.
- [확인] 0xF7000000에 영역 설정값 8개를 쓰고 TTBR도 이 부근을 가리킨다. TCC 고유의 MMU 테이블이므로 구현이 필요하다.

**보조 CPU(ARM946)**
- [확인] ARM946 특유의 MPU 설정 코드가 5곳(0x2009B6E4, 0x20292EE0, 0x2029D7B4, 0x202E7EDC, 0x2032C194)에 있고, 그중 4곳은 앞에 예외 벡터가 있다. 946용 프로그램이 ROM에 내장되어 있다.
- [확인] MPEG4와 WMV 디코더에 `ERROR_ARM946_WAIT` 문자열이 있다. 동영상은 946을 쓴다.
- [미확인] 5곳 각각의 용도, 음악 재생이나 화면 처리에도 946을 쓰는지.

**부트 ROM**
- [확인] 0xE0001FFC(칩 버전)를 읽어 분기한다.
- [확인] 0x20009FD8 함수가 0xE0001E34에서 0x38바이트를 복사하고 0xE0001940을 호출한다. 직접 호출하는 곳은 찾지 못했고 용도는 [미확인].

**기타 단서**
- NAND: `SIGBYAHONG_NANDDRV_TCC78X_V000403`, `SIGBYAHONG_TNFTL_TCC78X_V000476`
- 터치: `tkey_TOUCHINFOSCAN`, `TOUCHKEY` 문자열. RTOS 이름은 문자열로 나오지 않지만 Nucleus PLUS 계열이다(2-3).

### 2-2. T10.RSC 구조

구역 7개가 이어진다. 각 구역은 512바이트 헤더(시작 위치 u32, 헤더를 포함한 크기 u32, 나머지는 대부분 0)로 시작하고, 마지막 구역의 끝이 파일 크기와 일치한다 [확인].

| 시작 | 크기 | 내용 |
|---|---|---|
| 0x0000000 | 0x0B0400 | `FV2.25`: 버전과 문자 변환표, 메뉴 문자열(UTF-16) 등 |
| 0x00B0400 | 0x0D0200 | TrueType `AV_gothic` |
| 0x0180600 | 0x0D1200 | TrueType `AV_script_1_latin` |
| 0x0251800 | 0x0D0200 | TrueType `AV_script_2` |
| 0x0321A00 | 0x583200 | TrueType `AV_gothic_hanja_v` |
| 0x08A4C00 | 0x0D4200 | `v.0.21`, `CV78XAUI`: 효과음 |
| 0x0978E00 | 0xD60E00 | `2.0.7`, `T10IMG`: 그림. 내부 형식은 [미확인] |

ROM은 이를 `T10RES.FNT1`~`FNT4`, `T10RES.AUI`, `T10RES.IMG`라는 이름으로 다룬다.

### 2-3. 부팅에서 확인한 것 (2026-12-23)

`core/`의 C 구현으로 전원 켜기 → OS 시작 → 부팅 화면 → 전체 초기화 → NAND 탐색까지 진행한다. `python core/test/boot_check.py`로 확인한다(4초 분량, 실제 약 5초).

**메모리와 MMU** [확인]
- SDRAM 32 MB가 0x20000000~0x2FFFFFFF에 반복된다. 펌웨어는 0x28000000 이상을 캐시하지 않는 창으로 쓴다(1 MB 풀이 0x2FE00000).
- ITCM 0x0(4 KB, 예외 벡터), DTCM 0xA0000000(8 KB), 스택은 0x00100000대(실제 연결은 [미확인], 별도 RAM으로 둠).
- 0xF7000000의 영역 레지스터 8개: [31:20] 시작 주소, [16:12] 크기 2^(n+1), [11:10] 권한, [9] 사용, [8:5] 도메인, [3:2] C/B. 뒤 번호가 앞 번호를 덮는다. 0xF7008000에 1단계 변환표가 나타난다.

**RTOS**: Nucleus PLUS 계열 [추정]. 객체 ID가 `TASK`, `SEMA`, `QUEU`, `HISR`이고 현재 태스크 포인터는 0x21165448이다.

**칩 확인 블록 0xF3006000**: 라이브러리가 자기 번호를 +0에 쓰고 +0xC에서 8을 기대한다 [확인]. 실제 칩의 전체 동작은 모르며 항상 8을 돌려준다. OS의 태스크 생성도 이 값을 태스크 ID 계산에 쓰므로, 0이면 세마포어가 모두 거절된다.

**GPIO 입력** [확인]

| 핀 | 뜻 |
|---|---|
| B26 | RTC 알람으로 켜짐 (1) |
| B27 | HOLD (0 = 홀드. 켤 때 0이면 스스로 전원을 끔) |
| B28 | 전원 스위치 (1 = 누름) |
| D22 | 외부 전원 (1) |
| A20 | 0이면 공장용 시리얼 포트를 엶. 평소 1 |

**LCD**: 240×320 세로 화면, RGB565 레이어 3개. 레지스터는 0x68 / 0x8C / 0xB0부터 +0 제어, +4 위치, +8 크기, +C 주소. 투명색은 자홍(0xF81F). 0x60 비트 15는 프레임 전송 중 1로 보고 구현했다 [추정].

**디버그 로그**: 0x20050AE0, 0x20050AE4, 0x20050AE8은 비워진 printf다. 인자는 남아 있어 `tools/boot.py`가 가로채 출력한다. 태스크 생성 함수는 0x2003C920.

**인터럽트**: 펌웨어는 처리 중에 ALLMASK(0xF3001044)의 0번 비트를 내려 중첩을 막는다 [확인]. 0번이 IRQ 허용이다.

### 2-4. 저장장치 (2026-12-23)

NAND 칩이 아니라 **펌웨어의 섹터 함수를 대체**한다(512바이트 섹터, `t10mach.c`의 `disk_hle`). 드라이버 기록은 0x2042E768(+0 상태 u16, +4 전체 섹터, +8 실린더, +A 헤드 256, +C 섹터 64, +10 TNFTL 객체).

| 주소 | 함수 | 인자 |
|---|---|---|
| 0x20039F10 | 초기화 | |
| 0x20039FBC / 0x2003A0B4 | 사용자 드라이브 읽기 / 쓰기 | r1 LBA, r2 개수, r3 버퍼 |
| 0x2003A1F0 / 0x2003A28C | 숨은 영역 읽기 / 쓰기 | r0 LBA, r1 개수, r2 버퍼 |
| 0x2003A324 | Ioctl(r0 번호, r1 인자) | 1 = 구조, 24 = 숨은 영역 크기. 2(로우 포맷)는 거부 |
| 0x2003A728 | 공장 일련번호 | 길이 0(없음)을 돌려줌 |

- **사용자 드라이브**: PC 폴더를 FAT32로 보여 준다(`u5folder.c`, u5emu에서 복사, 볼륨 이름만 변경). 펌웨어가 지운 파일은 `trash`로 옮긴다.
- **숨은 영역**: 0x2A20A 섹터(약 84 MB), 파일 `hidden.img`. LBA 0은 설정, 0x18900~0x28100대에 글꼴, 그림, 효과음이 놓인다.
- [확인] 드라이브에 `T10.RSC`를 넣고 켜면 펌웨어가 스스로 숨은 영역에 설치하고 `T10.RSC`를 지운 뒤 "Upgrade completed"를 표시한다(4.1초). 7개 구역의 본문이 그대로 들어간다. 첫 구역의 색인 512바이트만 펌웨어가 다시 쓴다.
- [확인] 다시 켜면 기본 폴더(Music, Playlists 등)를 만들고 "Welcome T10" 화면까지 간다.

### 2-5. 블루투스 칩 (BCM2048)

- [확인] UART0(0xF0055000), HCI H4 규격. 송신은 CTS(MSR 비트 4)를 기다리고 IRQ 18로 이어 보낸다. 수신은 GDMA 채널 1(0xF0040100)이 0x2FF00000의 4 KB 링에 넣고, 펌웨어는 타이머 틱마다 0xF004011C를 보고 확인한다.
- [확인] 시작 순서: Reset → FC2E(다운로드 모드) → FC4C로 패치 전송 → FC4E(실행) → Reset → FC18(속도) → FC01(주소) → 일반 초기화.
- 칩이 없으면 HCI 태스크가 CPU를 독점해 메뉴 태스크가 실행되지 않는다. `core/t10bt.c`가 명령에 응답만 한다. 검색 결과는 항상 없음이고, 연결과 FM은 없다. 버전과 주소 값은 만들어 넣은 것이다.

### 2-6. 터치 칩 (다음 단계)

- [확인] "Welcome" 화면에서 터치 초기화 0x200ECF38(`OT_INIT_start`)이 I2C 주소 0x2C의 응답을 기다린다. 신호선은 0xF005A060의 비트 20, 21, 25로 보인다 [추정].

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

1. ~~ROM 암호화~~: 해소. V3.06은 평문이다.
2. **동영상 가속기**: 공개된 레지스터 자료를 찾지 못했다. 처음에는 제외한다.
3. **보조 CPU(ARM946E-S)**: 꺼진 채로 부팅하므로(1-1) 위험이 줄었다. 다만 946용 프로그램이 ROM에 들어 있고 동영상은 946을 쓴다(2-1). 음악에도 쓰는지 확인해야 한다.
4. **NAND에만 있는 데이터**: 일련번호, DRM 키, 공장 설정, 블루투스 주소 등. 복구 절차(2절)로 보아 부팅에 꼭 필요하지는 않을 것으로 본다 [추정].
5. **부트 ROM 함수**: 호출하는 코드가 한 곳 있다(2-1). 실제로 실행되면 직접 구현해야 한다.
6. **속도**: U5보다 화면이 크고 CPU가 하나 더 있다. 특히 폰에서 확인이 필요하다.

## 5. 다음 할 일

1. 터치 칩(I2C 0x2C)을 구현해 메인 메뉴로 넘어간다(2-6).
2. 터치와 버튼 입력을 PC 창에 연결한다.
3. 시계(RTC)를 PC 시각에 맞춘다.
4. 음악 디코더가 946을 쓰는지 확인한다.

## 6. 확인하지 못한 자료

- GenerationMP3 포럼의 T10 펌웨어 수정 글(`forum.generationmp3.com`, t61666): 2026-12-23에 접속 시간 초과.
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
- S10 YP-T10 서비스 매뉴얼. https://www.rockbox.org/wiki/pub/Main/SamsungYPT10/service_manual_YP-T10.pdf (8,841,596바이트, SHA-256 540bed2bcd17cd1dfdaf50a6a64a0849ff53214bb16e53fe5ff0ebfa801079f1)
- S11 https://m.blog.naver.com/bieemiho92/150035908494 (V3.06 재배포본. 사용자가 제공한 화면과 파일로 확인)
