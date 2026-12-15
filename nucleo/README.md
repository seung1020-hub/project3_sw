# nucleo — Nucleo-F103RB 탑재체 (카메라)

OV7670(FIFO) 카메라로 촬영해 32×24로 줄이고 빨간 점(산불 후보)을 찾아 Zybo에 보냅니다. Zybo가 요청하면 **160×120 원본**을 보내고 Zybo가 JPEG로 압축합니다.
FreeRTOS 버전(`src/app_rtos.c`)과 비교용 Polled loop 버전(`src/app_superloop.c`, 파란 B1 누른 채 리셋).

## 핀맵 (MB1136)

| 카메라 | Nucleo | | 카메라 | Nucleo |
|---|---|---|---|---|
| 3V3 / GND | 3V3 / GND | | D0~D7 | **PC0~PC7** |
| SIOC | PB10 (+4.7 kΩ → 3V3) | | VSYNC | PA0 |
| SIOD | PB11 (+4.7 kΩ → 3V3) | | WRST | PB12 |
| WR (WEN) | PA4 | | RCK | PB13 |
| RRST | PB14 | | OE | PB15 |
| RST | 3V3 | | PWDN | GND |
| **HREF** | **PB8** | | STR | 연결 안 함 |

| Nucleo | Zybo / 전원 |
|---|---|
| **D8 (PA9)** | Zybo **JD2** (Nucleo → Zybo, 115200) |
| **D2 (PA10)** | Zybo **JD1** (Zybo → Nucleo) |
| GND | Zybo JD GND |
| 전원 A: 노란 미니 USB | PC (로그·업로드). **JP5 = U5V** |
| 전원 B (v1.3 운용): CN7 **E5V**(안쪽 줄 6번) 또는 CN6 **5V**, GND | EPS Uno 5V / GND. **JP5 = E5V** (검은 RESET 버튼 옆 3핀). 같은 줄 바깥쪽 VDD(3.3 V)에 5 V 넣지 않기 |

D0·D1(PA3·PA2)은 PC USB 콘솔이라 쓰지 않습니다.

## 올리기
`prebuilt/p3_nucleo.bin`을 **NODE_F103RB** 드라이브에 복사 (USB로 켠 상태, JP5 = U5V).
코드를 고쳤으면 **`build.bat flash`** (STM32CubeIDE를 설치해 두면 그 안의 GCC·make를 찾아 빌드 → NODE_F103RB에 복사). `build.bat` = 빌드만, `build.bat clean`.

## 콘솔 명령 (ST-LINK COM, 115200)
`status` `tasks` `cam`(재초기화) `cam bar on|off`(컬러바) `cam qvga|qqvga` `cam sim on|off` `snap`(한 장) `stream on|off`(매 프레임, `pc_tools/cam_tuner.py`용) `thr <min> <margin> [pixels]`(빨강 기준, 재부팅하면 기본값) `fire`(가짜 산불) `ping` `reg r|w` `log 0..3` `meas reset`

## 상태 (v1.3)
- 12/12 판: 160×120 QQVGA, 비트뱅 읽기 약 47 ms, 프레임 불량 0.
- 팀 v1.2 DMA 판은 실제 보드에서 버그 3개로 보류 (`docs/CHANGELOG.md` v1.3).
- 인식(학습) 작업: 학습용 사진은 무선이 아니라 **USB `stream`/`cam_tuner.py`**로 원본을 받기. 1차 판단은 `src/cam.c`, 2차 판단은 Zybo `zapp.c`(`ana` 명령으로 시험 조정).
