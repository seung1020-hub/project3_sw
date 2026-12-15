# Project 3 소프트웨어 — 요약 가이드 (한 장)

> 자세한 설명은 `docs/GUIDE_DETAIL.md`, 에러 뜻은 `docs/ERROR_CODES.md`. 모든 시리얼 로그 **115200**. **모든 GND 연결.**

## 지금 상태
- 코드 전부 완성. Nucleo·Uno는 **컴파일 완료**(완성 파일 포함), Zybo는 **문법 검사까지** (첫 빌드는 조연진), PL watchdog **시뮬레이션 통과**
- **실제 보드에서 돌리는 건 이번 점검이 처음** → 문제 나오면 로그 남기기
- 하드웨어 팀: 배선·GND·분압·AS5600 자석 간격(1~3 mm) / 통합 팀: 아래 점검 순서 + 로그 저장 / 조연진: Zybo 빌드·버그 수정
- 문제 공유: GitHub 이슈 (제목 `[보드][단계][증상]`, 로그 파일·배선 사진 첨부), 수정 커밋에 이슈 번호. 단톡방은 알림만 (방법: `GUIDE_DETAIL.md` 11장)

## 어디에 무엇을 올리나
| 보드 | 파일 | 방법 |
|---|---|---|
| Uno 지상국 | `prebuilt/uno_ground.hex` | `prebuilt\upload_uno.bat ground COMx` |
| Uno 전력(EPS) | `prebuilt/uno_eps.hex` | `prebuilt\upload_uno.bat eps COMx` |
| Uno 테스트베드 | `prebuilt/uno_testbed.hex` | `prebuilt\upload_uno.bat testbed COMx` |
| Nucleo | `prebuilt/p3_nucleo.bin` | NOD_F103RB 드라이브에 끌어다 놓기 |
| Zybo (개발) | `zybo/build.bat` (처음 1번) → `zybo/run.bat` (켤 때마다) | JP5=JTAG, 전원 점퍼 USB |
| Zybo (운용, v1.3) | `prebuilt/zybo/BOOT.BIN` → QSPI (`prebuilt/README.md`) | JP5=QSPI, 보조배터리를 PROG/UART 포트에 |
| PC | `pc_tools/run_monitor.bat` | 모든 로그 한 화면 + 사진 창 |

## 바뀐 배선 (회로도 대비)
- EPS Uno ↔ Zybo: **JD3 → D8**, **D9 → 분압(1k/2k) → JD4** · 토큰 LED **D6, D7, D10, D11**
- 카메라: **RST → 3V3, PWDN → GND**, SIOC/SIOD에 **4.7 kΩ 풀업**, **HREF → PB8**
- Nucleo ↔ Zybo: **D8 → JD2**, **D2 ← JD1** (JD는 글자 똑바로 볼 때 맨 오른쪽이 1번) · Nucleo 전원은 USB(JP5=U5V) 또는 EPS 5V → E5V(JP5=E5V)
- 테스트베드 (v1.3): 포토인터럽터 대신 **AS5600** (A4 SDA, A5 SCL, DIR→GND), **D2 → 지상국 D2** 패스 신호 + 두 Uno GND, 산불 버튼 **D4**·소화 버튼 **A2**
- **신호선으로 이어진 보드끼리 GND 공통** (전원이 다른 보드끼리는 특히)

## 점검 순서
1. **보드 하나씩** 켜고 로그 확인 → `[ERR]` 없으면 통과
   - Nucleo `CAM_OK` · EPS `SELFTEST ldr=` · 지상국 `at` → OK · 테스트베드 `[ANG] AS5600 OK`, `s ABC` · Zybo `APP_START`, `hc12 at` → OK
2. **두 개씩 연결**: Nucleo↔Zybo `NUCLEO_CONNECTED` → EPS↔Zybo `EPS_CONNECTED` → 무선 지상국 `ping` → PONG
3. **시연 3개**: 산불 LED → 지상국 경보 / 원판 회전(패스) → 사진 수신 / Zybo BTN0 → LD3 + 지상국 경보 → 지상국 버튼1로 해제

## 보드 버튼
- **Zybo**: BTN0 결함 주입 · BTN1 SAFE 해제 · BTN2 가짜 산불 · BTN3 상태 · SW0 패스 흉내 · SW1 자세한 로그
- **Nucleo**: B1 누른 채 리셋 = super loop 비교 모드
- **지상국**: D4 SAFE 해제 · D6 SAFE 진입 · A0 사진 다시
- **테스트베드**: D4 시나리오 (0 끔 → A → B → C → 전부)

## 막히면
1. 로그 끝 `-> E-코드` → `docs/ERROR_CODES.md`
2. TX↔RX 교차 · GND 공통 · 5 V를 Zybo에 직접 넣지 않기
3. `status` 명령으로 숫자가 느는지 확인
4. 로그 전체 + `docs/GUIDE_DETAIL.md` 9장 질문 틀 → AI에게
