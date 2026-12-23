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
- [미확인] ROM이 암호화되어 있는지.
- [확인] 설치 중 화면에 Font, Image, AUI Upgrading이 차례로 나온다(S10). 공장용 도구 FWDN은 ROM과 함께 `*.FNT`, `*.AUI`, `*.IMG`를 쓴다(S10).
- [추정] 따라서 RSC에는 글꼴, 그림, 효과음(AUI)이 들어 있을 가능성이 높다.
- [확인] 빈 NAND에도 FWDN으로 ROM과 위 파일들을 넣어 기기를 되살릴 수 있다(S10). 이때 블루투스 주소는 따로 텍스트 파일로 넣는다.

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
2. **동영상 가속기**: 공개된 레지스터 자료를 찾지 못했다. 처음에는 제외한다.
3. **보조 CPU(ARM946E-S)**: 꺼진 채로 부팅하므로(1-1) 위험이 줄었다. 펌웨어가 나중에 켜면 두 CPU의 실행과 통신을 함께 재현해야 한다.
4. **NAND에만 있는 데이터**: 일련번호, DRM 키, 공장 설정, 블루투스 주소 등. 복구 절차(2절)로 보아 부팅에 꼭 필요하지는 않을 것으로 본다 [추정].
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
- S10 YP-T10 서비스 매뉴얼. https://www.rockbox.org/wiki/pub/Main/SamsungYPT10/service_manual_YP-T10.pdf (8,841,596바이트, SHA-256 540bed2bcd17cd1dfdaf50a6a64a0849ff53214bb16e53fe5ff0ebfa801079f1)
