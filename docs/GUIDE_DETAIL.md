# Project 3 소프트웨어 설치·점검 가이드 (자세한 버전)

> FreeRTOS 큐브위성 산불 감시 테스트베드 · 소프트웨어 1.0.0 · 작성 조연진
> 이 문서만 보고 보드에 올리고, 연결하고, 고장을 찾을 수 있게 썼습니다.
> 막히면 **9장 "AI에게 물어보기"** 방법대로 로그를 그대로 붙여 넣으세요.

---

## 지금 상태와 팀별 할 일 (12/5 기준)

### 어디까지 만들었나 (소프트웨어 담당 조연진)
| 부분 | 만든 것 | 확인한 것 | 아직 안 된 것 |
|---|---|---|---|
| Nucleo | 카메라 촬영·축소·빨강 찾기, FreeRTOS 5 task, super loop 비교 모드, 디버그 명령 | 컴파일 완료 → `prebuilt/p3_nucleo.bin` | 실제 보드 동작 (카메라는 12/8 도착, 그 전엔 가짜 영상 모드로 점검) |
| Uno 지상국·EPS·테스트베드 | FreeRTOS 스케치 3개, 디버그 명령 | 컴파일 완료 → `prebuilt/*.hex` | 실제 보드 동작, 지상국 RAM 여유 (가장 빠듯) |
| Zybo | FreeRTOS 7 task + 2 timer, Vivado/Vitis 자동 빌드 스크립트, 핀 설정 | 소스 문법 검사만 | `build.bat` 첫 실행 (조연진이 Vivado 설치 후), 실제 보드 동작 |
| PL watchdog (Verilog) | 0.5 s watchdog, LD3 직접 구동 | 시뮬레이션 통과 | 보드에서 결함 주입 시연 |
| PC 통합 모니터 | 로그 합치기, 사진 보기, 에러 힌트 | 로그 해석·사진 저장 테스트 | 실제 COM 포트 연결 |

> 즉 **코드는 다 있고, 실제 보드에서 돌려 보는 건 이번 점검이 처음**입니다. 문제가 나오는 게 정상이니 로그를 꼭 남겨 주세요.

### 역할별로 하면 좋은 것
| 팀 | 할 일 | 참고 |
|---|---|---|
| 하드웨어 | 2장 표대로 배선 (회로도와 다른 점은 `PIN_CHANGES.md`), **모든 GND 연결**, EPS→Zybo 분압(1k/2k), 카메라 RST·PWDN·풀업 | AS5600을 축 자석 바로 아래(1~3 mm)에, 패스 폭(`pass D`)은 사진 1장(약 1 s)이 다 내려갈 만큼, 회전 시 USB 선 꼬임 대책 (v1.3은 위성 보드 3개를 보조배터리로) |
| 통합 | Uno·Nucleo 올리기(3장) → 보드 하나씩 점검(4장) → 두 개씩(5장) → 시연 리허설(6장), 측정(6장 마지막) | 점검마다 로그 저장 (`pc_tools/run_monitor.bat`이면 자동) |
| 소프트웨어 (조연진) | Zybo `build.bat` 실행·수정, 점검에서 나온 버그 수정, 수정은 GitHub에 커밋 | GitHub 이슈에 올라온 로그로 수정 |

### 문제 공유 방법 (GitHub)
자세한 방법(용어, 설치, 로그 첨부, 코드 업데이트, 버전 배포)은 **11장**.
1. **이슈 등록**: 저장소 Issues → New issue. 제목은 `[보드] [몇 장 몇 단계] 증상 한 줄` (예: `[Nucleo] [4장 2단계] 사진 첫 줄만 들어옴`).
2. **본문**: 무엇을 했는지, 기대한 결과, 실제 결과. 로그 파일(`pc_tools/logs/session_*.log` 또는 터미널 복사)과 배선 사진을 끌어다 놓아 첨부.
3. **수정**: 고친 사람은 커밋 메시지에 이슈 번호를 적음 (예: `Nucleo: VSYNC 대기 시간 수정 (#12)`). 해결되면 이슈를 닫고 `docs/CHANGELOG.md`에 한 줄 추가.
4. **측정 기록**: 기준값을 정한 측정 로그는 `docs/measurements/`에 커밋.

단톡방은 알림(이슈 링크, 새 버전 zip)만 씁니다. 급하면 9장 방법으로 AI에게 먼저 물어보고, 해결되면 무엇을 바꿨는지 이슈에 댓글로 남깁니다.

---

## 0. 전체 그림

```
 [Nucleo 카메라] --UART 115200--> [Zybo 두뇌 PS+PL] --HC-12 무선 9600--> [지상국 Uno] --USB--> [PC 모니터]
                                        |
                          [EPS 전력 Uno] --UART 9600
 [테스트베드 Uno]  회전판 모터 + 태양 LED 4개 + 산불 LED 3개 (다른 보드와 통신 안 함)
```

| 보드 | 역할 | 올리는 파일 | 디버그 로그 보는 곳 |
|---|---|---|---|
| Zybo Z7-20 | 위성 두뇌: 모드, 경보, 사진 저장·전송, PL watchdog | `zybo/build.bat` → `zybo/run.bat` | Zybo USB(PROG/UART) COM, 115200 |
| Nucleo-F103RB | 카메라 촬영, 32×24로 축소, 빨간 불 찾기 | `prebuilt/p3_nucleo.bin` | Nucleo USB(ST-LINK) COM, 115200 |
| Uno (EPS) | 조도·가상 배터리·전력 토큰 | `prebuilt/uno_eps.hex` | Uno USB COM, 115200 |
| Uno (지상국) | 패스 감지, 경보 수신, 사진 수신, 명령 버튼 | `prebuilt/uno_ground.hex` | Uno USB COM, 115200 |
| Uno (테스트베드) | 회전판, 산불 LED | `prebuilt/uno_testbed.hex` | Uno USB COM, 115200 |

**모든 디버그 포트는 115200 bps**, 줄 끝은 CR/LF 아무거나.

### 폴더 구조

| 폴더 / 파일 | 내용 |
|---|---|
| `prebuilt/` | 바로 올리는 완성 파일 (Nucleo .bin, Uno .hex 3개, `upload_uno.bat`) |
| `zybo/build.bat`, `zybo/run.bat` | Zybo 자동 빌드 / 보드에 올리고 실행 |
| `zybo/hw/` | Vivado 스크립트, 핀 배치(XDC), PL watchdog Verilog |
| `zybo/sw/src/` | Zybo FreeRTOS 소스 |
| `nucleo/` | Nucleo 소스 + Makefile |
| `uno_eps/`, `uno_ground/`, `uno_testbed/` | Uno 스케치 (Arduino IDE로 열기) |
| `common/` | 모든 보드가 같이 쓰는 통신 규칙 (`p3_proto.h/.c`) |
| `pc_tools/` | 통합 모니터 (`run_monitor.bat`) |
| `docs/` | 이 문서, 요약, 에러 코드 표, 핀 변경 |

---

## 1. 준비 (PC에 한 번만)

| 프로그램 | 용도 | 비고 |
|---|---|---|
| Vivado + Vitis **2022.2** (lecture 13과 같은 버전) | Zybo | Zynq-7000만 선택해서 설치. Digilent **Zybo Z7-20 board file** 설치 (lecture 11) |
| Arduino IDE 2 | Uno 업로드 | 처음 한 번 Uno를 연결해 "Arduino AVR Boards" 설치. 소스로 올릴 때만: 라이브러리 관리자에서 **FreeRTOS** (Richard Barry, Phillip Stevens) + **AltSoftSerial** 설치 |
| 시리얼 터미널 | 로그 보기 | Arduino IDE 시리얼 모니터, PuTTY, Tera Term, Vitis 터미널 중 아무거나 |
| Python 3 (선택) | 통합 모니터 | python.org 설치 시 "Add to PATH" 체크 |
| STM32CubeIDE (선택) | Nucleo 소스 수정할 때만 | 그냥 올릴 때는 필요 없음 |

**드라이버**: Nucleo는 ST-LINK, Zybo는 FTDI(Vivado 설치 시 같이), Uno 호환보드는 CH340일 수 있음.
장치 관리자 → 포트(COM & LPT)에서 COM 번호를 확인하세요.

---

## 2. 배선 (코드 기준 핀 표, v1.3 · 12/15)

> 회로도와 다른 점은 `docs/PIN_CHANGES.md`. **신호선으로 이어진 보드끼리는 GND를 꼭 공통으로** 연결합니다.
> 같은 보조배터리(또는 같은 PC 허브)에 꽂힌 보드는 USB 선으로 GND가 이어지지만, **전원이 다른 보드끼리(배터리 ↔ PC)는 GND 선이 없으면 통신이 안 됩니다** (12/15 실제로 겪음: 한쪽 방향만 되거나 자기 신호가 되돌아옴).
> 위성(Zybo·Nucleo·EPS)과 지상(지상국·테스트베드) 사이는 무선이라 GND를 잇지 않습니다.

### 2.0 Pmod 핀 번호 (Zybo JD, JE)
보드 위 **"JD" 글자를 똑바로 보고**, 커넥터 옆에 **"3V3 GND"** 글씨가 있는 쪽이 전원입니다.
```
 윗줄:  [3V3] [GND] [4] [3] [2] [1]   ← 맨 오른쪽이 1번
 아랫줄: [3V3] [GND] [10] [9] [8] [7]
```
3V3 칸에는 신호선을 꽂지 마세요 (옆 GND와 한 칸 차이라 헷갈리기 쉬움).

### 2.1 Zybo Z7-20 (OBC)
| Zybo 핀 | 연결 | 설명 |
|---|---|---|
| JE1 | HC-12 **RXD** | Zybo가 보냄 |
| JE2 | HC-12 **TXD** | Zybo가 받음 |
| JE3 | HC-12 SET | 평상시 HIGH (코드가 제어) |
| JE 3V3 / GND | HC-12 VCC / GND | 3.3 V |
| JD1 | Nucleo **PA10** (아두이노 헤더 **D2**) | Zybo → Nucleo |
| JD2 | Nucleo **PA9** (아두이노 헤더 **D8**) | Nucleo → Zybo |
| JD3 | EPS Uno **D8** | Zybo → EPS (3.3 V 신호, Uno가 읽을 수 있음) |
| JD4 | EPS Uno **D9 (1 kΩ/2 kΩ 분압 경유)** | EPS → Zybo. **5 V를 그대로 넣으면 Zybo 고장** |
| JD GND | Nucleo GND, EPS GND | 공통 GND |
| PROG/UART USB | PC 또는 보조배터리 | 전원 + (PC면) 프로그램·로그. 전원 점퍼 = USB. 보조배터리도 **이 포트**에 꽂음 |

분압: Uno D9 — 1 kΩ — (가운데 점 → JD4) — 2 kΩ — GND. 가운데 점이 약 3.3 V.

**JP5 (부팅 모드, 보드 위쪽 "SD · QSPI · JTAG" 3칸 점퍼)** — 전원이 들어올 때만 읽음 (PS-SRST 버튼으로는 안 바뀜, 전원을 껐다 켜야 함)
| JP5 | 켜질 때 | 쓰임 |
|---|---|---|
| JTAG | PC가 프로그램을 넣어 주길 기다림 | 개발 (`zybo/run.bat`) |
| **QSPI** (v1.3 운용) | 보드 안 플래시에서 혼자 시작 | 보조배터리 운용. 새로 쓰는 법은 `prebuilt/README.md` |
| SD | 마이크로 SD의 `BOOT.BIN`으로 시작 | SD 리더기가 있을 때 |

보드 버튼·스위치·LED: BTN0 결함 주입, BTN1 SAFE 해제, BTN2 가짜 산불, BTN3 상태 출력 / SW0 패스 흉내, SW1 자세한 로그 / LED 뜻은 `docs/ERROR_CODES.md` 아래.

### 2.2 Nucleo-F103RB (MB1136) + OV7670(FIFO)
| 카메라 핀 | Nucleo | | 카메라 핀 | Nucleo |
|---|---|---|---|---|
| 3V3 / GND | 3V3 / GND | | D0~D7 | **PC0~PC7** |
| SIOC | PB10 (+4.7 kΩ → 3V3) | | VSYNC | PA0 |
| SIOD | PB11 (+4.7 kΩ → 3V3) | | WRST | PB12 |
| WR (WEN) | PA4 | | RCK (RCLK) | PB13 |
| RRST | PB14 | | OE | PB15 |
| RST | **3V3** | | PWDN | **GND** |
| **HREF** | **PB8** (줄 수 세기, 12/12부터) | | STR | 연결 안 함 |

Nucleo ↔ Zybo: **D8(PA9) → JD2**, **D2(PA10) ← JD1**, GND 공통. D0·D1은 PC USB 콘솔용이라 쓰지 마세요.

**전원 (둘 중 하나, 동시에 쓰지 않기)**
| 방법 | 연결 | JP5 (검은 RESET 버튼 옆 3핀, "E5V · U5V") |
|---|---|---|
| USB | 노란 미니 USB → PC (개발·로그) | **U5V** |
| EPS에서 받기 (v1.3 운용) | EPS Uno **5V → Nucleo E5V**, EPS **GND → Nucleo GND** | **E5V** |

E5V 핀: 왼쪽 긴 헤더 CN7의 **안쪽 줄 6번**(위에서 3번째, "E5V" 글씨) — 같은 줄 바깥쪽은 **VDD(3.3 V)라 5 V를 넣으면 안 됨**. 헷갈리면 아두이노 전원 헤더 CN6의 **5V / GND** 칸에 꽂아도 됨 (JP5 = E5V일 때). 켜지면 빨간 LD3.

### 2.3 EPS Uno
| Uno | 연결 |
|---|---|
| A0 | 조도센서 **S** (모듈 +/VCC → 5V, − → GND) |
| D8 | Zybo JD3 |
| D9 | 분압 → Zybo JD4 |
| D4, D5 | 부하 LED 2개 (220 Ω) — 카메라·무선 전력 표시 |
| D6, D7, D10, D11 | 전력 토큰 LED 4개 (220 Ω) — 남은 토큰 수 (빼도 동작함) |
| 5V / GND | Nucleo E5V / GND (Nucleo를 EPS에서 켤 때) |
| GND | Zybo JD GND |

조도 기준 `thr`(기본 300, 이보다 작으면 일식)은 EPS 시리얼 `thr N`으로 바꿀 수 있음 (껐다 켜면 300). 12/15 측정: 태양 LED를 켜도 ldr 0~116 → **센서 방향·위치와 기준값 조정 필요**.

### 2.4 지상국 Uno
| Uno | 연결 |
|---|---|
| D8 | HC-12 **TXD** |
| D9 | HC-12 **RXD** |
| D12 | HC-12 SET |
| 5V / GND | HC-12 VCC / GND (**VCC 접촉 확인**: 빠지면 가짜 PONG 25 ms) |
| **D2** | **테스트베드 Uno D2** (패스 신호, HIGH = 패스) |
| **GND** | **테스트베드 Uno GND** (꼭 연결) |
| D7 | 부저 (Passive) |
| A1 / A2 / A3 | RGB LED R / G / B (220 Ω) |
| D4 / D6 / A0 | 버튼1 SAFE 해제 / 버튼2 SAFE 진입 / 버튼3 사진 다시 받기 (버튼 반대쪽 GND) |

### 2.5 테스트베드 Uno (v1.3, AS5600 각도 센서)
| Uno | 연결 |
|---|---|
| **D2** | **지상국 Uno D2** — 출력, 패스 중 HIGH (포토인터럽터는 쓰지 않음) |
| D5 | L298N ENA (점퍼 캡 빼고, ENA–GND 10 kΩ 권장) |
| D7 / **A1** | L298N IN1 / IN2 |
| D3, D6, D12, A0 | 태양 LED 4개 (각 330 Ω) |
| D9 / D10 / D11 | 산불 LED A / B / C (각 330 Ω) |
| **D4** | **산불 버튼** → GND: 누를 때마다 A·B·C 중 1~3곳 무작위 |
| **A2** | **소화 버튼** → GND: 산불 모두 끔 |
| **A4 / A5** | AS5600 **SDA / SCL** |
| 5V / GND | AS5600 **VCC** / **GND·DIR** (DIR은 꼭 GND) |
| GND | L298N GND, LED −, 버튼, **지상국 GND** |
| 비워 두기 | D8, D13, **A3** (무작위 값용) |
| 모터 드라이버 전원 | 별도 전원, GND는 Uno와 공통. L298N 5V 단자는 연결하지 않음 |

- AS5600: 원판 축 끝 자석 바로 아래 1~3 mm, 칩 정중앙. 정상 = `MD=1 ML=0`, AGC 60~130. 쇠 받침 위에 두면 각도가 휨.
- 버튼은 4다리면 **대각선** 두 다리 (같은 쪽 먼 두 다리는 늘 붙어 있음).
- 구간 (각도, EEPROM 저장): 패스 0°~27°(`pass D`), 일식 131°~257° = 35 %(`ecl A L`). 기준은 `zero`(지금 위치 = 0°) / `zero mid`(지금 위치 = 패스 한가운데).

무대 Uno 명령: `run N`(모터 + 태양), `speed N`, `jog N`, `stop`, `all off`, `sun on|off`, `s r`(무작위 산불) · `s A` / `s BC` / `s ABC` / `s 0`, `ang` / `ang on|off`, `zero` / `zero mid`, `pass D`, `ecl A L` / `ecl pass`, `lapreset`, `status`, `help`. 자세한 설명은 `uno_testbed/README.md`.

---


## 3. 보드에 올리기 (순서대로)

### 3.1 Uno 3대
**방법 A (추천, 컴파일 없음)**: `prebuilt\upload_uno.bat`
1. Uno를 USB로 PC에 연결 → 장치 관리자에서 COM 번호 확인 (예: COM7)
2. 명령 프롬프트에서 `prebuilt` 폴더로 이동 후
   - `upload_uno.bat ground COM7`
   - `upload_uno.bat eps COM8`
   - `upload_uno.bat testbed COM9`
3. `[UPLOAD] OK`가 나오면 성공. 실패하면 시리얼 모니터를 닫았는지, COM 번호가 맞는지 확인.

**방법 B (소스로)**: Arduino IDE에서 `uno_ground/uno_ground.ino` 열기 → 보드 "Arduino Uno" → 포트 선택 → 업로드. (라이브러리 FreeRTOS, AltSoftSerial 필요. 같은 폴더의 `p3_proto.h/.c`도 같이 열림)

> Uno는 업로드 후 각각 **라벨을 붙여 두세요** (EPS / 지상국 / 테스트베드). 섞이면 증상이 헷갈립니다.

### 3.2 Nucleo
1. Nucleo를 USB로 연결 → 탐색기에 **NOD_F103RB** 드라이브가 생김
2. `prebuilt\p3_nucleo.bin`을 그 드라이브로 **끌어다 놓기** → LED가 빨강/초록으로 깜빡이다 끝나면 완료
3. 안 되면 STM32CubeProgrammer로 0x08000000에 .bin 쓰기

### 3.3 Zybo (Vivado/Vitis 필요)
1. `zybo\build.bat` 더블클릭 (처음 한 번, 15~25분)
   - Xilinx가 `C:\Xilinx`가 아니면 명령 프롬프트에서 `set XILINX_ROOT=D:\Xilinx` 후 실행
   - 끝나면 `zybo\out\`에 `p3_zybo.bit / .xsa / .elf / ps7_init.tcl`
   - 실패하면 `zybo\logs\vivado.log` 또는 `vitis.log`를 9장 방법으로 AI에게
2. 보드: 전원 점퍼 USB, **JP5 = JTAG**, PROG/UART USB 연결, 전원 스위치 ON
3. `zybo\run.bat` 더블클릭 → `P3_RUN_DONE`
4. 시리얼 터미널을 Zybo COM 포트(115200)로 열면 로그가 보임
   - Zybo는 전원을 끄면 프로그램이 지워집니다. **켤 때마다 run.bat**
   - 소스만 고쳤으면 `build.bat sw` (Vivado 단계 건너뜀)

**GUI로 하고 싶으면 (lecture 13 방식)**: Vitis에서 `zybo\out\p3_zybo.xsa`로 platform 생성(freertos10_xilinx) → Empty Application → `zybo\sw\src`와 `common\p3_proto.*`를 src에 복사 → Build → Program Device → Run As Launch Hardware.

---

## 4. 1단계 점검: 보드 하나씩 (다른 보드 연결 전)

각 보드를 USB로만 연결하고 시리얼 터미널(115200)을 연 뒤 **리셋 버튼**을 누릅니다.

| 보드 | 정상 부팅 로그 (일부) | 해 볼 명령 | 정상 결과 |
|---|---|---|---|
| Nucleo (카메라 연결) | `CAM_OK OV7670 PID=0x76 VER=0x73`, `SELFTEST vsync N pulses/300ms (~F fps)`, `RTOS_START 5 tasks` | `status`, `cam bar on` → `snap` | 사진 ASCII가 세로 줄무늬(컬러바). `cam bar off` 후 `snap`에 빨간 LED를 비추면 `#` 표시 |
| Nucleo (카메라 없음) | `CAM_SCCB_NO_ACK ... -> E-NUC-CAM1`, `CAM_FALLBACK_SIM` | `snap` | 가짜 지구 사진이 나옴 (나머지 시스템 점검 가능) |
| EPS | `SELFTEST ldr=...`, LED 전부 한 번 켜짐 | `status`, 센서 가리기 | 가리면 `ECLIPSE (dark)`. 안 바뀌면 `thr 숫자`로 기준 조절 |
| 지상국 | RGB 빨→초→파, 부저 삑, `SELFTEST photointerrupter_pin=` (이름은 옛 것, 테스트베드 D2 신호) | `status` 하면서 원판을 패스 구간(0°~27°)에 넣었다 빼기, `at` | photo_pin 값이 바뀜, `HC12_AT reply='OK'` |
| 테스트베드 | 켜면 모두 꺼짐, 배너 `P3 TESTBED AS5600`, `[ANG] AS5600 OK` | `ang`(MD=1, AGC 60~130), `sun on`, `s r`, `s 0`, `jog 120`, `speed 120`, `stop` | 각도·LED·모터 반응 |
| Zybo | `UART_LITE HC12/NUC/EPS ready`, `APP_START 7 tasks + 2 timers`, LD5 흰색 깜빡 → 초록 | `status`, `hc12 at`, `fault` → `clear` | `HC12_AT_OK`, `fault` 후 0.5초 안에 **LD3 켜짐**, `PL_WATCHDOG_EXPIRED`, `clear`로 꺼짐 |

> Zybo만 켜면 `NUC_NOT_CONNECTED`, `EPS_NOT_CONNECTED` 경고가 10초마다 나옵니다. 정상입니다.

**Nucleo super loop 모드 확인**: 파란 버튼(B1)을 누른 채로 검은 리셋 버튼 → 로그에 `mode=SUPERLOOP`, LED 빠른 깜빡임.

---

## 5. 2단계 점검: 두 보드씩 연결

| 순서 | 연결 | 확인 방법 | 정상 |
|---|---|---|---|
| 1 | Nucleo ↔ Zybo | Zybo 로그 | `NUCLEO_CONNECTED`, LD0 켜짐, 2초마다 `NUC_MEAS ...` |
| | | Zybo `ping nuc` | `NUC_PONG rtt=1~5ms` |
| | | Zybo `nuc snap` | Nucleo 콘솔에 사진 출력, Zybo `PHOTO_STORED id=..` |
| | | Zybo `nuc fire` | Zybo `NUC_FIRE ...` → `FIRE_ALERT site=..` |
| 2 | EPS ↔ Zybo | Zybo 로그 / EPS 로그 | Zybo `EPS_CONNECTED`, LD1 켜짐 / EPS `ZYBO_CONNECTED`, `MODE NOMINAL` |
| | | 조도센서 가리기 | Zybo `MODE NOMINAL -> LOWPWR (eclipse)`, LD5 파랑. EPS 부하 LED 1개 꺼지고 토큰 LED 1개 늘어남 |
| 3 | Zybo ↔ 지상국 (무선) | 양쪽 `hc12 at` / `at` | 둘 다 OK |
| | | 지상국 `ping` | `PONG rtt=...ms` (보통 50~150 ms) |
| | | 지상국 로그 | 1초마다 위성 신호 수신 → `SAT_MODE NOMINAL` |
| | | Zybo `fire` (또는 BTN2) | 지상국 `ALERT site=.. lat=.. lon=..` + 부저 + 빨강 |
| | | 지상국 `beacon` → 잠시 후 `los` | Zybo `PASS_START` / `PASS_END`, LD6 청록 |

---

## 6. 3단계: 전체 시연 리허설

모든 보드를 연결하고 PC에서 `pc_tools\run_monitor.bat` 실행 (모든 COM 로그가 한 화면에, 사진은 창에 표시).

### 시연 1. 산불 즉시 경보
1. 테스트베드 버튼으로 시나리오 1 (산불 A 켜짐), 회전판 동작
2. 카메라가 빨간 LED를 2프레임 연속 보면 Nucleo `FIRE_CONFIRMED`
3. Zybo `FIRE_ALERT site=A ...` → 지상국 `ALERT ...` + 부저
4. 경보까지 시간: 약 0.5초 (무선 재전송이 1번 있으면 약 0.8초)

### 시연 2. 패스 때 사진 전송
1. 원판이 패스 구간(0°~27°)에 들어오면 테스트베드 D2 = HIGH → 지상국 `PASS_START -> BEACON`
2. Zybo `DOWNLINK_START photo=..` → 지상국 `PHOTO_CHUNK ...` 32개 → 모니터 창에 사진
3. 패스 구간을 벗어나면 `LOS` → 남은 조각은 다음 패스에 이어서

### 시연 3. 고장 감지 (PL watchdog)
1. Zybo **BTN0** (결함 주입) → Alert task가 무한 루프
2. 위성 heartbeat는 계속 나가는데(지상국은 정상으로 봄), 0.5초 뒤 **LD3 켜짐**, LD5 빨강
3. 지상국 `SAT_FAULT reason=1` + 경보음
4. 지상국 **버튼1** (SAFE 해제) → 정상 복귀

### 측정: FreeRTOS vs super loop (발표 그래프용)
1. Nucleo 일반 리셋 (FreeRTOS) → 1분 동안 Zybo 로그의 `NUC_MEAS` 기록 (`vsync_missed`, `cmd_lat_max`, `avg`)
2. Nucleo를 B1 누른 채 리셋 (super loop) → 같은 방법으로 1분
3. 그동안 Zybo에서 `ping nuc`를 여러 번 (명령 지연이 커지는지)
4. 모니터의 `pc_tools\logs\session_*.log`에 다 남음 → 표/그래프로

---

## 7. 명령 목록

| 보드 | 명령 |
|---|---|
| Zybo | `help` `status` `tasks` `fault` `clear` `fire` `pass on/off` `nuc snap/fire/bar on/bar off` `ping nuc/gnd` `hc12 at` `wdt stop` `cal A/B/C` `photos` `log 0~3` |
| Nucleo | `help` `status` `tasks` `cam` `cam bar on/off` `cam sim on/off` `snap` `thr <min> <margin> [pixels]` `fire` `ping` `reg r <hex>` `reg w <hex> <hex>` `log 0~3` `meas reset` |
| 지상국 | `help` `status` `beacon` `los` `clear` `safe` `down` `ping` `at` `pol` |
| EPS | `help` `status` `thr <0~1023>` `sun` `dark` `auto` `batt <0~100>` |
| 테스트베드 | `help` `sun on/off` `s r` `s A`·`s BC`·`s ABC`·`s 0` `jog N` `speed 0~255` `run N` `stop` `all off` `status` `ang` `zero`·`zero mid` `pass D` `ecl A L` `lapreset` |
| 통합 모니터 | 보드태그 + 명령: `nuc status`, `zyb fault`, `gnd clear`, `eps dark`, `tst s 1` / `ports` / `quit` |

**v1.1에서 추가된 명령**

| 보드 | 명령 | 뜻 |
|---|---|---|
| Zybo | `feat [hex]` | FreeRTOS 기능 켬/끔 (효과 비교): 1 경보 SendToFront, 2 무선 Mutex, 4 Counting semaphore, 8 PL watchdog, 10 SAFE suspend. `feat 1F` = 모두 켬 |
| Zybo | `ana` / `ana on\|off` / `ana <frames> <flicker> <area_min> <area_max> <window_ms>` | 산불 2차 판단 기준값 (기본 3 12 1 300 1500) |
| Zybo | `trace` / `trace clear` | PL hardware trace: task별 실행 시간(us, %)과 전환 횟수 |
| Zybo | `inv [n]` / `race [n]` | 우선순위 역전 / 공유 값 꼬임 비교 시험 n회 (`feat`의 2 / 4 비트로 켬·끔) |
| Nucleo | `stream on\|off` | 매 프레임 사진 + 빨강 정보를 콘솔로 (카메라 튜닝 툴이 사용) |
| 지상국 | `fault` / `feat XX` / `lapreset` | 무선으로 고장 주입 / 기능 켬·끔 / 한 바퀴 통계 초기화 |
| 무대 Uno | `zero mid` `pass D` `ecl A L` / `ecl pass` `ang on\|off` | 영점 = 패스 한가운데, 패스 폭, 일식 각도 구간, 각도 연속 출력 (모두 v1.3 AS5600) |
| PC | `run_gui.bat COM7` (`--demo`), `cam_tuner.bat COM5` | 지상국 관제 GUI, 카메라 튜닝 툴 |

**자주 쓰는 조정**
- 빨간 불을 못 찾을 때: Nucleo `snap`으로 사진 확인 → `thr 120 40` (기준 낮추기) / 오탐이 많으면 `thr 180 80 3`
- 산불 위치 A/B/C 맞추기: 산불 LED가 카메라 정면에 왔을 때 Zybo `cal A` (B, C도 같은 방법)
- 지상국이 계속 패스 중으로 봄: 테스트베드 D2 ↔ 지상국 D2 선, **두 Uno GND** 연결 확인 (선이 없으면 풀업으로 늘 HIGH). 극성이 반대면 지상국 `pol`

---

## 8. 문제 찾기 순서 (공통)

1. **로그를 먼저 본다**: `[ERR]` 줄과 끝의 `-> E-코드` → `docs/ERROR_CODES.md` 표대로 확인
2. **보드 하나씩**: 4장 점검을 다시. 혼자 정상인데 연결하면 문제 → 선/GND/속도
3. **선 확인 3가지**: TX↔RX 교차, GND 공통, 전압(5 V → Zybo 금지, 분압)
4. **status 명령**: 숫자가 늘고 있는지 (rx_bytes가 0이면 선이 안 들어옴, crc_err만 늘면 노이즈/속도)
5. 모르겠으면 **9장**

| 증상 | 먼저 볼 것 |
|---|---|
| 로그가 하나도 안 나옴 | COM 번호, 115200, 다른 프로그램이 포트를 잡고 있지 않은지, 리셋 |
| 글자가 깨져 나옴 | 속도 115200 |
| Zybo `NUC_NOT_CONNECTED` 계속 | JD1/JD2 ↔ PA10/PA9 교차, GND, Nucleo 켜짐 |
| Zybo가 계속 SAFE로 감 | 어떤 HB_LOST인지 → 그 보드 전원·선 |
| 경보가 안 감 | 양쪽 `at`, 지상국 `ping`, 안테나 |
| 사진이 안 옴 | Zybo `photos`(저장됐나) → 지상국 `beacon`(패스) → 테스트베드 `ang`(AS5600 OK?) → 패스 폭 `pass D` |
| LD3가 혼자 켜짐 | 결함 주입 안 했으면 버그 → Zybo 로그 전체를 AI에게 |

---

## 9. AI에게 물어보기 (개발자가 없을 때)

1. **로그 파일**: `pc_tools\logs\session_*.log` (모니터 사용 시) 또는 시리얼 터미널 내용을 전부 복사
2. 아래 틀을 AI 채팅에 붙여 넣고, 관련 소스 파일도 같이 첨부 (예: 카메라 문제면 `nucleo/src/cam.c`, `nucleo/inc/board.h`)

```
우리는 FreeRTOS 큐브위성 산불감시 테스트베드(Zybo Z7-20, Nucleo-F103RB, Arduino Uno 3대)를 점검 중이야.
코드는 docs/GUIDE_DETAIL.md 와 docs/ERROR_CODES.md 기준으로 만들어져 있어 (첨부).
[무엇을 했는지]: 예) Nucleo와 Zybo를 JD1/JD2로 연결하고 둘 다 리셋함
[기대한 것]: 예) Zybo에 NUCLEO_CONNECTED
[실제 결과]: 예) NUC_NOT_CONNECTED 만 반복
[배선 사진/설명]: ...
[로그]:
(여기에 로그 전체 붙여넣기)
원인 후보를 가능성 높은 순서로, 각각 확인 방법과 함께 알려줘. 코드를 고쳐야 하면 파일명과 바꿀 줄을 알려줘.
```

3. AI가 코드 수정을 제안하면: 수정 → 다시 빌드(10장) → 같은 점검 반복. **고친 내용은 GitHub 이슈 댓글과 커밋으로 공유** (11장)

---

## 10. 소스 고친 뒤 다시 빌드

| 보드 | 방법 |
|---|---|
| Uno | Arduino IDE에서 `.ino` 열고 업로드 (`common/p3_proto.*`를 고쳤으면 각 Uno 폴더에 복사) |
| Nucleo | **(쉬움) STM32CubeIDE를 설치해 두고 `nucleo\build.bat flash`** (그 안의 GCC·make로 빌드 → NODE_F103RB에 복사, v1.3) / (a) STM32CubeIDE: File → Import → C/C++ → Existing Code as Makefile Project → `nucleo` 폴더, Toolchain "MCU ARM GCC" → Build → `build/p3_nucleo.bin` 드래그 (b) arm-none-eabi-gcc가 있으면 `nucleo` 폴더에서 `make` |
| Zybo | `zybo\build.bat sw` (소스만) / `zybo\build.bat` (핀·하드웨어 바꿨을 때) → `run.bat` |
| 핀 바꾸기 | Nucleo `nucleo/inc/board.h`, Zybo `zybo/hw/p3_zybo.xdc`, Uno 각 `.ino` 맨 위 `#define` |

---

## 11. GitHub로 공유하기 (문제·로그·코드 업데이트)

저장소: https://github.com/seung1020-hub/project3_sw

### 11.1 무엇을 어디에

| 하고 싶은 것 | 어디에 | 누가 |
|---|---|---|
| 문제 알리기 | **Issues** 에 새 이슈 → 「문제 보고」 양식 | 누구나 |
| 문서·설계·시연 방식 의견 | **Issues** 에 새 이슈 → 「의견 (문서·설계)」 양식 | 누구나 |
| 문제 로그·배선 사진 | 그 **이슈 본문/댓글에 첨부** | 누구나 |
| 기준값을 정한 측정 로그 | `docs/measurements/` 에 **커밋** | 측정한 사람 |
| 코드 수정 | **수정 브랜치 → Pull request(PR) → 지금 버전 브랜치** | 수정한 사람 |
| 새 버전 시작 (v1.2 등) | **새 버전 브랜치** + 기본 브랜치 변경 | 노승연 |
| 버전별 변경 내용 | `docs/CHANGELOG.md` | PR 올린 사람 |

단톡방은 알림만 씁니다 (이슈 링크, PR 링크, 새 버전 알림).

#### 브랜치 = 버전

| 브랜치 | 내용 |
|---|---|
| `v1.0` | 중간발표 이전 팀 원본 (잠금, 수정 불가) |
| `v1.1` | **지금 버전** (저장소 첫 화면 = 기본 브랜치) |
| `v1.2`, `v2.0` … | 다음 버전이 시작될 때 하나씩 생김 |

저장소에 들어가면 항상 지금 버전이 보입니다. 예전 버전은 첫 화면 왼쪽 위 브랜치 버튼에서 고릅니다.

#### 용어

| 용어 | 뜻 | 비유 |
|---|---|---|
| 저장소 (repository) | 프로젝트 폴더 + 모든 변경 기록 | 공유 폴더 |
| 커밋 (commit) | 지금까지 고친 내용을 **메시지와 함께 한 번 저장**한 것. 누가, 언제, 무엇을, 왜 바꿨는지 남고 언제든 그 시점으로 돌아갈 수 있음 | 게임 세이브 포인트 |
| 푸시 (push) | 내 PC의 커밋을 GitHub에 올림 | 업로드 |
| 풀 (pull) | GitHub의 새 커밋을 내 PC로 받음 | 다운로드 |
| 클론 (clone) | 저장소를 처음 내 PC로 통째로 복사 | 처음 다운로드 |
| 브랜치 (branch) | 따로 움직이는 작업 줄기. 우리는 버전마다 하나(`v1.1`), 수정할 때 잠깐 하나(`fix/…`) | 사본 |
| PR (pull request) | "내 수정 브랜치를 지금 버전에 합쳐 주세요" 요청. 바뀐 줄을 보고 확인 후 합침 | 결재 요청 |
| 머지 (merge) | 수정 브랜치를 지금 버전 브랜치에 합침 | 결재 승인 |
| 이슈 (issue) | 문제·할 일을 적는 게시글. 번호(#12)로 커밋·PR과 연결 | 게시판 글 |

흐름: **수정 → 커밋 (PC에 저장) → 푸시 (GitHub에 올림) → PR → 머지 (지금 버전에 반영)**


### 11.2 처음 한 번

1. GitHub 가입 → 아이디를 노승연에게 알려 주기 → 메일로 온 **초대 수락** (Collaborator)
2. **GitHub Desktop** 설치: https://desktop.github.com → GitHub 계정으로 로그인
3. File → Clone repository → `seung1020-hub/project3_sw` → 내 PC 폴더 선택 → Clone

> 명령어가 편하면 `git clone https://github.com/seung1020-hub/project3_sw.git` 도 같습니다.
> 보기·이슈 등록만 할 거면 1번(초대)만 하면 됩니다.


### 11.3 문제 알리기 (Issue)

1. 저장소 → **Issues** → **New issue** → "문제 보고" 양식 선택
2. 제목: `[보드] [몇 장 몇 단계] 증상 한 줄`
   - 예: `[Nucleo] [4장 2단계] 사진 첫 줄만 들어옴`
3. 본문 양식 채우기: 한 일 / 기대 결과 / 실제 결과 / 버전(브랜치 이름) / 배선 변경 여부
4. **로그 첨부**: 로그 파일을 본문 입력칸에 **끌어다 놓기** (업로드되면 링크가 자동으로 들어감)
   - 로그 위치: `pc_tools/logs/session_*.log` (run_monitor 사용 시 자동 저장)
   - 터미널에서 복사한 로그는 `.txt` 로 저장해서 첨부. 짧으면 본문에 아래처럼 붙여 넣기

     ````
     ```
     (로그 붙여넣기)
     ```
     ````
   - 25 MB 넘으면 zip 으로 묶어서 첨부
5. **배선 사진**도 같은 방법으로 끌어다 놓기
6. 해결되면: 무엇을 바꿨는지 댓글 남기고 **Close issue** (PR로 고쳤으면 자동으로 닫힘, 11.5 참고)

#### 로그 파일 이름 규칙

`날짜_보드_시험.log` — 예: `20261212_nucleo_T3.log`, `20261212_zybo_safe.log`


### 11.4 측정 로그 올리기 (기준값 정할 때)

문제 보고용이 아니라 **값을 정한 근거**가 되는 로그는 저장소에 남깁니다. (`pc_tools/logs/` 는 저장소에 안 올라가게 막혀 있어서 복사해야 합니다.)

1. 로그를 `docs/measurements/logs/` 로 복사 (이름 규칙 위와 같음)
2. `docs/measurements/v1_결과.md` 에 결과 표 한 줄 추가: 시험 번호, 값, 로그 파일 이름, 어디에 반영했는지
3. 커밋 메시지: `측정: T3 카메라 빨강 기준값 (red_min=170)`
4. Push (11.5의 5번과 같은 방법)


### 11.5 소프트웨어 업데이트 (코드 수정)

**지금 버전 브랜치(`v1.1`)에 바로 올리지 않습니다.** 수정 브랜치에서 고치고 PR 로 합칩니다.

| 단계 | GitHub Desktop | 명령어 |
|---|---|---|
| 1. 최신 받기 | Current branch = `v1.1` → **Fetch origin** → **Pull** | `git switch v1.1` → `git pull` |
| 2. 수정 브랜치 만들기 | Current branch → **New branch** → 이름 입력 (`v1.1`에서 만들기) | `git switch -c fix/nucleo-vsync` |
| 3. 수정·빌드·시험 | (평소대로) | |
| 4. 커밋 | 왼쪽 아래 Summary 에 메시지 → **Commit** | `git add .` → `git commit -m "..."` |
| 5. 올리기 | **Publish branch** (두 번째부터 **Push origin**) | `git push -u origin 브랜치이름` |
| 6. PR 만들기 | **Create Pull Request** → 브라우저에서 양식 채우기 | GitHub 웹에서 Compare & pull request |
| 7. 합치기 | 노승연이 확인 후 **Merge** | |

#### 이름·메시지 규칙

- **브랜치**: 버전은 `v1.1`, `v1.2`, `v2.0` (노승연이 만듦). 수정할 때는 `fix/보드-내용` (예: `fix/nucleo-vsync`)을 만들어 PR로 지금 버전에 합치고, 합친 뒤 수정 브랜치는 지움
- **커밋**: `보드: 무엇을` — 예: `nucleo: 연속 사진 전송 명령 추가`
  - 이슈를 고친 커밋이면 끝에 번호: `nucleo: VSYNC 대기 시간 수정 (#12)`
- **PR 본문**: 양식(무엇을 / 왜 / 어떻게 확인했나 / 다른 보드 영향)을 채우고, 이슈를 고쳤으면 `Fixes #12` 를 적음 → 합치면 이슈가 자동으로 닫힘
- **CHANGELOG**: PR 안에서 `docs/CHANGELOG.md` 의 다음 버전 표에 한 줄 추가

#### 올리면 안 되는 것

- 빌드 결과물(`build/`, `Debug/`, `.elf`, `.o` 등) — `.gitignore` 로 대부분 막혀 있음. 커밋 전 변경 목록에 이상한 파일이 없는지 확인
- 비밀번호, 개인 연락처

#### 충돌이 나면

같은 파일의 같은 줄을 두 사람이 고치면 PR 에 "conflict" 가 뜹니다. 혼자 해결하기 어려우면 PR 댓글로 알리고 노승연과 같이 정리합니다.


### 11.6 새 버전 시작 (노승연)

1. 지금 버전(`v1.1`)에 들어갈 PR 을 모두 합치고, `docs/CHANGELOG.md` 에 확인 날짜를 적음
2. 저장소 첫 화면 브랜치 버튼 → `v1.2` 입력 → **Create branch v1.2 from v1.1**
3. Settings → General → **Default branch** 를 `v1.2` 로 바꿈 (첫 화면이 새 버전이 됨)
4. Settings → Branches → 끝난 버전(`v1.1`)에 수정 금지 규칙 추가
5. 단톡방에 "v1.2 시작" 알림

팀원은 원하는 버전 브랜치를 고르고 초록색 **Code** → **Download ZIP** 을 누르면 그 버전 코드 전체가 나옵니다.


### 11.7 자주 하는 질문

- **예전 버전 코드를 보고 싶어요** → 저장소 첫 화면 브랜치 선택 버튼 → `v1.0`
- **누가 언제 이 줄을 바꿨나요?** → 파일 열기 → **Blame**
- **내가 고친 걸 되돌리고 싶어요 (아직 커밋 전)** → GitHub Desktop 에서 파일 우클릭 → Discard changes
- **Git 을 안 쓰고 파일만 올리고 싶어요** → 저장소에서 Add file → Upload files 도 되지만, 지금 버전 브랜치에 바로 들어가니 **로그·문서만** 이 방법을 쓰고 코드는 11.5 방법으로

---

## 부록 A. FreeRTOS 기능이 어디에 쓰였나 (발표·보고서용)

| 기능 | 보드 · 위치 | 왜 필요한가 |
|---|---|---|
| Task 우선순위 · preemption | 전 보드 | 급한 일(VSYNC, 무선 수신)이 무거운 일(사진 처리)을 끊고 먼저 |
| vTaskDelayUntil | Zybo Supervisor 100 ms, Nucleo Capture 200 ms, EPS 100 ms | 주기가 밀리지 않는 정확한 주기 |
| Mutex (priority inheritance) | Zybo 무선 transaction·UART 송신, Nucleo UART, 로그, Uno 송신 | 한 자원(UART)을 여러 task가 공유 |
| Binary semaphore | Zybo·지상국 ACK 대기, 지상국 패스 신호(D2) ISR | 사건 알림 |
| Counting semaphore | Zybo 사진 칸 4개, EPS 전력 토큰 4개 | 같은 자원 N개 관리 |
| Queue (SendToFront) | Zybo 경보 큐, Nucleo 송신 큐 | 산불 경보는 맨 앞으로 |
| Queue Overwrite / Peek (mailbox) | Zybo 전력 상태, 테스트베드 시나리오 | 최신 값만 필요 |
| Event group | Zybo 패스 상태·task 생존 확인(WaitBits), Nucleo 촬영 허용·2프레임 확인 | 여러 조건 동시 대기 |
| Task notification FromISR | Nucleo VSYNC → Capture | 가장 빠른 ISR→task 알림 |
| Stream buffer | 모든 UART 수신 ISR → task | 바이트 흐름 |
| Software timer | Zybo 위성 HB·MODE 송신, Nucleo HB·측정, 지상국 부저·신호 감시 | 주기 작업을 task 없이 |
| Critical section | Zybo seq 증가, GPIO 출력 | 짧은 공유 변수 보호 |
| Watchdog | **PL watchdog (Verilog)** + 모든 task 생존 확인 후 kick | task 하나만 멈춘 고장도 감지 |
