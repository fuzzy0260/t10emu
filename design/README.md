# YP-T10 이미지 에셋

실물 사진을 재서 새로 그린 플레이어 그림(검정 모델)입니다. 사진은 들어 있지 않습니다. 배경이 투명한 PNG 조각이라, 겹쳐 그리면 플레이어 한 대가 됩니다. 구성은 u5emu의 `design/assets`와 같습니다.

## 크기

폴더 이름은 기기 화면(240×320)의 점 하나를 몇 픽셀로 그리는지를 뜻합니다: `x1`, `x1.25`, `x1.5`, `x2`, `x3`, `x4`. 그림 전체는 `x1`이 397×826, `x2`가 793×1651입니다. `assets/player.svg`는 크기 제한이 없는 벡터 원본(화면 꺼짐)입니다.

## 그리는 순서

1. `shadow.png` 바닥 그림자
2. `body.png` 몸체, 유리, 화면 창, 워드마크
3. `switch.png` 옆 스위치. 홀드면 `switch_hold.png`(위로), 전원을 밀면 `switch_power.png`(아래로)
4. 기기 화면 (프로그램이 직접 그림)
5. `keys.png` 터치 버튼의 불빛. 꺼져 있으면 그리지 않습니다
6. `key_up.png` 등: 누르는 동안 `keys.png` 위에 겹쳐 그리는 빛
7. `glare.png` 유리 반사

자리는 `assets/layout.json`의 `scales`에 픽셀 단위로 있습니다. `button_map.png`는 누른 자리의 픽셀 값이 버튼 번호입니다. 터치 버튼은 터치 칩의 비트 값(0x02~0x80), 1은 전원, 3은 홀드, 0은 버튼이 아닙니다.

## 실물과 다른 점

- 누를 때 나는 푸른 빛은 어디를 눌렀는지 보이도록 넣은 것입니다. 실물에는 없습니다.
- 사진에서 잰 것이라 1mm 안팎의 차이가 있을 수 있습니다. 옆면 스위치는 정면에서 보이는 부분만 그렸습니다.

## 다시 만들기

`python design/player.py [화면.png]` (Pillow, numpy, 크롬 필요, 약 40초)

## 참고한 자료

- 크기(96×41.5×7.9mm), 정면·옆면 사진, 켜진 버튼 접사: <https://mobile-review.com/mp3/review/samsung-yp-t10-en.shtml>
- 화면이 켜진 사진: <https://www.ixbt.com/multimedia/samsung-t10.shtml>
- `samsung_wordmark.svg`: <https://commons.wikimedia.org/wiki/File:Samsung_wordmark.svg>. 저작권은 퍼블릭 도메인으로 표시되어 있지만 삼성의 상표입니다.
