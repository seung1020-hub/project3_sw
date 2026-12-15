# uno_eps — 위성 전력(EPS) Uno

조도센서로 낮/일식을 판단하고, 가상 배터리와 **전력 토큰(counting semaphore)**을 계산해 Zybo에 보냅니다. 위성 몸체 1층(v1.3: 보조배터리 옆).
Arduino IDE로 `uno_eps.ino`를 엽니다 (라이브러리: FreeRTOS(feilipu), AltSoftSerial). 바로 올리기: `prebuilt\upload_uno.bat eps COMx`.

## 핀맵 (v1.3)

| Uno 핀 | 연결 | 비고 |
|---|---|---|
| **A0** | 조도센서 **S** | 모듈 +/VCC → 5V, − → GND. 센서는 **태양 LED 쪽을 보게** |
| **D8** | Zybo **JD3** | Zybo → EPS (3.3 V 신호 그대로) |
| **D9** | **1 kΩ → Zybo JD4**, 그 사이 **2 kΩ → GND** | EPS → Zybo. **분압 필수** (5 V를 바로 넣으면 Zybo 고장) |
| D4, D5 | 부하 LED 2개 (220 Ω) | 카메라·무선 전력이라고 가정 |
| D6, D7, D10, D11 | 전력 토큰 LED 4개 (220 Ω) | 남은 토큰 수. 빼도 동작함 |
| 5V / GND | Nucleo E5V / GND | v1.3: Nucleo 전원을 EPS에서 줄 때 (Nucleo JP5 = E5V) |
| GND | Zybo JD GND | 공통 GND |
| USB | 보조배터리 (운용) 또는 PC (로그) | |

```
Uno D9 ── 1kΩ ──┬── Zybo JD4
               2kΩ
                │
               GND
```

## 동작
- 100 ms마다 조도(analogRead) → `thr`(기본 300)보다 작으면 일식. 가상 배터리를 충전/방전하고 POWER 메시지(조도/4, 배터리 %, 토큰, 일식)를 Zybo에 보냄 (Zybo는 이것을 heartbeat로도 씀, 1 s 끊기면 SAFE).
- Zybo가 LOWPWR·SAFE를 알려 오면 부하를 꺼서 토큰 반납.
- v1.3: 조도값이 Zybo TM을 거쳐 지상국 GUI "조도센서" 카드까지 감.

## 시리얼 명령 (115200, "새 줄")
| 명령 | 하는 일 |
|---|---|
| `status` | 조도, 기준, 배터리, 토큰, 부하, 위성 모드, 받은 프레임·CRC 오류, 스택 여유 |
| `thr N` | 일식 기준값 (0~1023). **껐다 켜면 300으로** (영구는 코드 기본값 수정) |
| `sun` / `dark` / `auto` | 조도와 상관없이 낮 / 일식으로 고정 / 센서대로 |
| `batt N` | 가상 배터리 N % |

## 확인할 것
- 켤 때 `SELFTEST ldr=…` → 센서를 손으로 가리면 값이 **내려가야** 정상.
- 12/15 측정: 태양 LED를 켜도 ldr 0~116 → 센서 위치·방향과 `thr` 다시 정해야 함 (인수인계 항목).
