# zybo — Zybo Z7-20 위성 두뇌(OBC)

FreeRTOS(10 task + 2 timer) 임무 로직: 모드(BOOT/NOMINAL/LOWPWR/SAFE), 산불 2차 판단·경보, 사진 JPEG 압축·하향, PL watchdog(고장 감지·복구), TM 1초마다.

- `hw/`: Vivado 블록 디자인 스크립트, 핀 배치(`p3_zybo.xdc`), `rtl/` PL watchdog·hardware trace Verilog
- `sw/src/`: FreeRTOS 소스 (`zapp.c` 임무, `zhw.c` 하드웨어, `zcli.c` 명령, `zjpeg.c` JPEG, `ztest.c` 측정)
- `build.bat` (처음 1번, `build.bat sw` = 소프트웨어만, GitHub에서 새로 받아도 됨) → `run.bat` (JTAG로 올리고 실행) / `make_sd.bat` (PC 없이 부팅용 BOOT.BIN) → `flash_qspi.bat` (BOOT.BIN을 QSPI에, JP5 = JTAG에서)

## 핀맵
Pmod 번호: **"JD" 글자를 똑바로 볼 때 윗줄 `[3V3][GND][4][3][2][1]`** (맨 오른쪽이 1번, 옆에 "3V3 GND" 인쇄).

| Zybo | 연결 |
|---|---|
| JE1 / JE2 / JE3 | HC-12 RXD / TXD / SET (9600) |
| JE 3V3 / GND | HC-12 VCC / GND |
| JD1 / JD2 | Nucleo D2(PA10) / D8(PA9) (115200) |
| JD3 / JD4 | EPS D8 / EPS D9(1k/2k 분압) (9600) |
| JD GND | Nucleo·EPS GND |
| PROG/UART USB | PC(로그·JTAG) 또는 보조배터리 (전원 점퍼 = USB) |
| JP5 | **JTAG** 개발 / **QSPI** v1.3 운용 / SD |

## PC 없이 운용 (v1.3)
`make_sd.bat`로 만든 BOOT.BIN(없으면 `prebuilt/zybo/sd/BOOT.BIN`)을 **`flash_qspi.bat`**로 QSPI에 씀 (JP5 = JTAG, 전원 껐다 켠 상태에서. 끝나면 JP5 = QSPI, 전원 껐다 켜기). 자세히는 `prebuilt/zybo/sd/README.md`. **코드를 바꾸면 BOOT.BIN을 다시 만들어 QSPI에 다시 써야** 반영됩니다.

## 콘솔 명령 (PROG/UART COM, 115200)
`status` `tasks` `fault` `clear` `fire` `pass on|off` `nuc snap|fire|bar on|bar off` `ping nuc|gnd` `hc12 at` `wdt stop` `cal A|B|C`(지금 각도를 산불 위치로, 재부팅하면 기본 60/180/300°) `photos` `feat [hex]` `ana …`(2차 판단 기준) `trace [clear]` `inv [n]` `race [n]` `log 0..3`
보드 버튼: BTN0 고장 주입, BTN1 SAFE 해제, BTN2 가짜 산불, BTN3 상태 / SW0 패스 흉내, SW1 자세한 로그.

## 사진
- 산불이 확정되면 Nucleo에 160×120 원본 요청 → JPEG(q 10부터, 4.6 KB 넘으면 낮춤) → 패스 때 하향 (약 400~600 B, 0.9 s).
- **5초마다 자동 촬영은 `test/1212-auto-photo` 브랜치에만** 있습니다 (v1.3에 없음).
- 해상도·압축률: `zapp.c`의 `q`, `common/p3_proto.h`의 `P3_FULL_W/H`, `P3_DL_MAX_*`.
