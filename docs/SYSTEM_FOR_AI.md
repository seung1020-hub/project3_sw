# SYSTEM_FOR_AI — AI에게 질문할 때 같이 첨부하는 시스템 설명

## 하드웨어
- Zybo Z7-20 (xc7z020clg400-1), Vivado/Vitis 2022.2, FreeRTOS `freertos10_xilinx`, tick 1 ms
  - PL: axi_uartlite `uart_hc12`(9600, JE1 TX/JE2 RX, IRQ 61), `uart_nuc`(115200, JD1 TX/JD2 RX, IRQ 62), `uart_eps`(9600, JD3 TX/JD4 RX, IRQ 63)
  - axi_gpio `gpio_io`: ch1 in [3:0] BTN0-3, [7:4] SW0-3 / ch2 out [2:0] LD0-2, [5:3] LD5 RGB, [8:6] LD6 RGB, [9] HC-12 SET(JE3)
  - axi_gpio `gpio_wdt`: ch1 out [0] kick toggle, [1] clear / ch2 in [0] expired
  - `pl_watchdog.v`: 0.5 s timeout, drives LD3 directly, IRQ 64 (level)
  - 콘솔: PS UART1 115200
- Nucleo-F103RB, 64 MHz HSI PLL, 레지스터 직접 제어(HAL 미사용), FreeRTOS V10.6.2 ARM_CM3, heap_4 10 KB
  - OV7670 + AL422B FIFO: D0-7=PC0-7, VSYNC=PA0(EXTI0 rising), WRST=PB12, WEN=PA4, RCLK=PB13, RRST=PB14, OE=PB15, SCCB bit-bang SIOC=PB10 SIOD=PB11
  - USART1 PA9/PA10 ↔ Zybo 115200, USART2 = ST-LINK VCP 콘솔 115200, TIM2 = millis
  - QVGA RGB565 → 10x10 블록 → 32x24 RGB332 (768 B), 빨강 판정 r>=min, r-g>=margin, r-b>=margin
  - B1(PC13) 누르고 리셋 → super loop 비교 모드
- Arduino Uno x3, Arduino_FreeRTOS(feilipu 11.x, WDT tick 15 ms), AltSoftSerial D8 RX / D9 TX
  - 지상국: HC-12 9600, 포토인터럽터 D2(INT0), 부저 D7, RGB A1-A3, 버튼 D4/D6/A0
  - EPS: Zybo 9600 (D9 TX는 1k/2k 분압), LDR A0, 부하 LED D4/D5, 토큰 LED D6/D7/D10/D11
  - 테스트베드: 모터 ENA D5, IN1 D7, IN2 D8, 산불 LED D9/D10/D11, 버튼 D4 (통신 없음)

## 통신 (common/p3_proto.h)
- frame: `0xAA TYPE SEQ LEN PAYLOAD(0-26) CRC8(poly 0x07, TYPE..PAYLOAD)`, 최대 31 B
- ACK 필요: ALERT, SAT_FAULT, PHOTO_CHUNK(무선), CMD, BEACON, LOS → 300 ms 안에 ACK 없으면 재전송 최대 3회 (ALERT는 랜덤 backoff)
- 흐름: Nucleo HB 100 ms·MEAS 2 s·FIRE·PHOTO_INFO+32 CHUNK → Zybo / Zybo MODE 500 ms → Nucleo, EPS / EPS POWER 100 ms → Zybo / Zybo 위성 HB 1 s, ALERT, SAT_FAULT, 사진 → 지상국 / 지상국 BEACON·LOS·CMD·PING → Zybo
- Zybo 규칙: 연결됐던 보드의 HB가 끊기면 SAFE, 모든 task alive bit가 모일 때만 PL watchdog kick, BTN0 = Alert task 무한 루프(결함 주입)

## Task 구성
- Zybo: RadioRx 5, NucRx 4, Alert 4, Supervisor 3 (100 ms), EpsRx 3, Downlink 2, Cli 1, timer task 7 (위성 HB, MODE)
- Nucleo: LinkRx 5, Capture 4 (200 ms), Report 3, Process 2, Cli 1, timer (HB 100 ms, MEAS 2 s)
- 지상국: Radio 2, Pass 2, timer 3 / EPS: Power 2, Link 2 / 테스트베드: Motor 2, Btn 2, Fire 1

## 로그 형식
`[ZYB|NUC|GND|EPS|TST][ERR|WRN|INF|DBG][t=ms] MESSAGE key=value ... -> E-CODE`
에러 코드 뜻: docs/ERROR_CODES.md
