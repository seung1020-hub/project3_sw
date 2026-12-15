# 에러 코드 표 (로그 끝의 `-> E-XXXX`)

로그는 모두 `[보드][수준][t=ms] 내용 -> 에러코드` 형식입니다.
- 보드: `ZYB` Zybo, `NUC` Nucleo, `GND` 지상국 Uno, `EPS` 전력 Uno, `TST` 테스트베드 Uno
- 수준: `ERR` 고장(반드시 해결), `WRN` 주의(상황 따라 정상), `INF` 정보, `DBG` 자세한 정보

| 코드 | 어디서 | 증상 (로그 예) | 원인 | 확인·해결 순서 |
|---|---|---|---|---|
| E-NUC-CAM1 | Nucleo | `CAM_SCCB_NO_ACK`, `CAM_REG_WRITE_FAIL` | 카메라가 설정 통신(SCCB)에 응답 없음 | ① 카메라 3V3·GND ② SIOC→PB10, SIOD→PB11 (바뀌지 않았나) ③ SIOC·SIOD에 4.7 kΩ 풀업(3V3) 2개 ④ 콘솔 `reg r 0A` → `0x76`이면 정상 |
| E-NUC-CAM2 | Nucleo | `CAM_WRONG_ID PID=0x..` | OV7670이 아니거나 SCCB 선이 바뀜 | ① SIOC/SIOD 서로 바꿔보기 ② 모듈 이름 확인 (OV7725 등은 안 됨) |
| E-NUC-CAM3 | Nucleo | `CAM_NO_VSYNC`, `CAM_VSYNC_TIMEOUT` | 프레임 신호가 안 옴 / FIFO 쓰기 제어 안 됨 | ① VSYNC→PA0 ② 카메라 RST→3V3, PWDN→GND ③ WEN(WR)→PA4, WRST→PB12 ④ 모듈에 크리스털 있는 FIFO 버전인지 |
| E-NUC-Q | Nucleo | `OUTQ_FULL` | 보낼 메시지가 밀림 | 사진 보낼 때 잠깐 나오면 정상. 계속 나오면 Zybo 링크(PA9/PA10) 확인 |
| E-NUC-FAULT | Nucleo | `FATAL HARDFAULT`, `STACK_OVERFLOW`, `MALLOC_FAILED` | 소프트웨어 멈춤 | LED가 빠르게 깜빡임. 리셋 후 재현되면 로그 전체를 AI/개발자에게 |
| E-LINK-CRC | 모든 보드 | `..._RX_CRC_ERR` | 받은 데이터가 깨짐 | ① **GND 공통 연결** (보드끼리 GND 선) ② 선 접촉 ③ 속도: Nucleo↔Zybo 115200, EPS↔Zybo 9600, HC-12 9600 ④ 처음 연결 순간 1~2번은 정상 |
| E-ZYB-HB | Zybo | `NUC_HB_LOST`, `EPS_HB_LOST` → SAFE | 연결됐던 보드의 신호가 끊김 | ① 해당 보드 전원·리셋 여부 ② Nucleo: JD1→PA10, JD2←PA9 ③ EPS: JD3→D8, D9→분압→JD4 ④ 해결 후 `clear` 또는 지상국 버튼1 |
| E-ZYB-WDT | Zybo | `PL_WATCHDOG_EXPIRED` → LD3 켜짐 | task가 멈춤 (결함 주입 시연이면 정상) | 시연 중이면 정상 동작. 지상국 버튼1(SAFE 해제) 또는 `clear`. 결함 주입 안 했는데 나오면 로그를 AI에게 |
| E-ZYB-PHOTO | Zybo | `PHOTO_SLOTS_FULL` | 사진 4장이 쌓였는데 패스가 없어 못 보냄 | 패스가 들어오는지: 테스트베드 `ang`(AS5600 OK) → 원판이 패스 구간일 때 지상국 `status`의 photo_pin = 1 (D2 선·두 Uno GND) |
| E-ZYB-FAULT | Zybo | `MALLOC_FAILED`, `STACK_OVERFLOW`, 멈춤 | 소프트웨어 문제 | `run.bat` 다시 실행. 재현되면 로그를 AI/개발자에게 |
| E-ZYB-BOARD | build.bat | `board file not found` | Zybo Z7-20 보드 파일 미설치 | lecture 11대로 Digilent board file 설치 후 다시 build.bat |
| E-ZYB-BIT | build.bat | `implementation failed` | Vivado 합성/배치 실패 | `zybo/logs/vivado.log`에서 `ERROR:` 줄을 AI에게 |
| E-ZYB-XSA | build.bat | `xsa not found` | 하드웨어 단계 실패 | 위 E-ZYB-BIT 먼저 해결 |
| E-ZYB-SW | build.bat | `Vitis build failed` | 소스 컴파일 실패 | `zybo/logs/vitis.log`에서 `error:` 줄을 AI에게 |
| E-ZYB-XPAR | Vitis 빌드 | `XPAR_UART_HC12_BASEADDR missing` | 블록 디자인의 IP 이름이 다름 | build.bat로 만든 XSA를 써야 함 (직접 만들면 이름을 uart_hc12, uart_nuc, uart_eps, gpio_io, gpio_wdt로) |
| E-ZYB-RUN / JTAG | run.bat | `no JTAG`, `missing ...` | 보드 연결·빌드 결과 없음 | ① PROG/UART USB 연결 ② 전원 스위치 ON ③ JP5 점퍼 = JTAG ④ build.bat 먼저 |
| E-RADIO-ACK | Zybo, 지상국 | `RADIO_NO_ACK` | 무선 응답 없음 | ① 상대 보드 켜짐 ② 양쪽 `hc12 at` / `at` 명령으로 모듈 확인 ③ TX↔RX 교차 연결 ④ 안테나 ⑤ 1~2번 재시도 후 성공이면 정상(충돌) |
| E-RADIO-AT | Zybo, 지상국 | `HC12_AT_FAIL` | HC-12 모듈 응답 없음 (VCC가 빠지면 지상국 `ping`에 25 ms 가짜 PONG·`RX_UNEXPECTED BEACON`) | ① VCC/GND ② Zybo: JE1→RXD, JE2←TXD, JE3→SET / 지상국: D9→RXD, D8←TXD, D12→SET ③ 모듈 속도가 9600이 아니면 공장 초기화 필요 |
| E-UNO-RAM | Uno | `OUT_OF_RAM` | Uno 메모리 부족 | 원본 .hex로 다시 업로드 (코드 수정했다면 배열·문자열 줄이기) |

## LED 의미

| 보드 | LED | 뜻 |
|---|---|---|
| Zybo | LD0 / LD1 | Nucleo / EPS 연결됨 |
| Zybo | LD2 | 무선 송신할 때 깜빡 |
| Zybo | **LD3** | **PL watchdog 만료 = SAFE** (하드웨어가 직접 켬) |
| Zybo | LD5 (RGB) | 모드: 초록 평상, 파랑 저전력, 빨강 SAFE, 흰색 깜빡 부팅 |
| Zybo | LD6 (RGB) | 청록 = 패스 중, 빨강 = 산불 경보 보내는 중 |
| Nucleo | LD2 (초록) | 1초 깜빡 = FreeRTOS 정상 / 빠른 깜빡 = super loop 모드 / 아주 빠름 = 카메라 없음 / 계속 켜짐 = SAFE |
| 지상국 | RGB | 청록 = 패스 중, 빨강 = 경보·위성 이상 |
| EPS | D6,D7,D10,D11 | 남은 전력 토큰 수 |
