# uno_ground — 지상국 Uno

테스트베드 Uno가 D2로 보내는 **패스 신호**(v1.3: AS5600 각도, 예전: 포토인터럽터)를 받아 위성에 BEACON/LOS를 보내고, HC-12로 TM·경보·사진을 받아 PC(관제 GUI)로 넘기며, 버튼·시리얼로 명령을 보냅니다.
Arduino IDE로 `uno_ground.ino`를 엽니다 (FreeRTOS(feilipu), AltSoftSerial). 바로 올리기: `prebuilt\upload_uno.bat ground COMx`.

## 핀맵

| Uno 핀 | 연결 | 비고 |
|---|---|---|
| D8 | HC-12 **TXD** | 무선 받기 |
| D9 | HC-12 **RXD** | 무선 보내기 |
| D12 | HC-12 **SET** | HIGH = 평상 |
| 5V / GND | HC-12 VCC / GND | **VCC 접촉 확인** (빠지면 `ping`에 25 ms 가짜 PONG, `RX_UNEXPECTED BEACON`) |
| **D2** | **테스트베드 Uno D2** | 입력(내부 풀업). HIGH = 패스 |
| **GND** | **테스트베드 Uno GND** | 꼭 연결 (없으면 늘 "패스 중") |
| D7 | 부저 (Passive) + | − → GND. 기본 꺼짐 (`buz 1`·`buz 2`) |
| A1 / A2 / A3 | RGB LED R / G / B (220 Ω) | 공통 − → GND |
| D4 | 버튼1 → GND | **SAFE 해제** |
| D6 | 버튼2 → GND | **SAFE 진입** |
| A0 | 버튼3 → GND | **사진 다시 받기** |
| USB | PC | 관제 GUI (`pc_tools/run_gui.bat COMx`) |

## 시리얼 명령 (115200, "새 줄")
`help` `status` `beacon` `los` `lapreset` `clear`(SAFE 해제) `safe` `down`(사진 재요청) `fault`(고장 주입) `feat XX` `ping` `at` `atrx` `raw` `buz 0-2` `pol`(패스 신호 극성 반대로)

## 출력 (GUI가 읽음)
- `TM mode=… batt=… flags=… … next=… ldr=…` (1초마다, v1.3부터 `ldr` = EPS 조도값)
- `PASS_START … -> BEACON` / `PASS_END -> LOS` / `LAP period=… pass=…`
- `ALERT site=A lat=… lon=… photo=…`, `PHOTO_INFO …` / `PHOTO_CHUNK …` / `PHOTO_END id=… missing=…`

## 주의
- RAM 여유가 작습니다 (전역 826 B, 스택 여유 수십 B). 기능을 넣을 때는 문자열을 `F()`로.
- 시리얼을 새로 열면 Uno가 리셋됩니다 (DTR).
