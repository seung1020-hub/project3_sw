# CHANGELOG

버전마다 보드별로 무엇이 바뀌었는지 기록합니다. 자세한 설계는 `Project3_SW 설계서_v2` 문서를 봐 주세요.

| 버전 | 목적 |
|---|---|
| v1.0 | 팀 원본 (기준) |
| v1.x | 성능 확인 + 기능 변경. 실제 센서·통신 값을 확인하고 기준값을 정함. 대부분 정지 시험(모든 보드 PC USB), 회전 시험은 Zybo USB 하나만 연결하고 한 바퀴씩 |
| v1.2 | (팀 zip, 12/15 조연진) Nucleo 카메라 DMA 읽기 시도 — 실제 보드에서 버그 3개로 아직 미반영 (v1.3 아래 참고) |
| v1.3 | 위성 몸체 조립 + 보조배터리 운용 확인 (브랜치 `v1.3`, 12/15). AS5600 테스트베드, TM 조도 칸, SAT_FAULT 재전송, Zybo QSPI 부팅 |
| v2.0 | 최종 시스템: v1.x와 같은 기능을 PC 선 없이 운용 (연속 회전, 보조배터리, Zybo SD 부팅) |

## v2.0 최종 시스템 (12/16, 시연 영상 버전)

위성 3대(Zybo, Nucleo, EPS)를 **보조배터리로 PC 없이** 운용하고, 지상국 관제 대시보드로 확인하는 시연 버전입니다. 실측값은 `Project3_실측로그_1216/실측_요약_1216.md`.

| 보드 | 바꾼 것 | 이유 |
|---|---|---|
| Zybo | 산불 사진 JPEG 품질 10 → **50** (`zapp.c` `photo_jpeg_if_ready`), QSPI 부팅 이미지 갱신 (`prebuilt/zybo/sd/BOOT.BIN`) | 지상국 사진이 블록 없이 실제 사진처럼 (약 0.9~1.2 KB, 지상국 수신 중앙값 1.3 s) |
| Nucleo | 빨강 판정 기준 **R ≥ 150, 폭 125, 빨간 칸 7개 이상** (`cam.c`) | 흰빛·태양 LED 오탐 줄임 (튜닝 툴로 정함) |
| Nucleo | 카메라 **노출 고정 8** (자동 노출·게인 끔), `exp N` 명령 (0 = 자동) | 주변 밝기와 상관없이 켜진 산불 LED만 보이게 |
| Nucleo | LOWPWR 촬영 1초 → **0.5초** (FreeRTOS·superloop 둘 다) | 회전 중 LED를 놓치지 않게 |
| EPS Uno | 일식 기준 300 → **150** (`uno_eps.ino`) | 무대 태양 LED 밝기에 맞춤 |
| 지상국 Uno | 부저 기본 **켬(2)** | 시연 중 경보음 |
| PC | **관제 대시보드** `p3_dashboard.py` / `run_dashboard.bat` (더블클릭, 포트 자동): 세계지도(지상국 경희대, 통신·일식 구간, 위성 위치·궤적, 산불 위치), 현장 사진(밝기 보정, 90° 회전), 이벤트, 위성 모드, 태양 감지(조도 그래프), 통신 상태(무선 bps 추정, TM 수신률), 원형 궤도, **강제 패스** 버튼(정지 시험용, 지상국 `pol`) | 관제실 화면처럼 한눈에 |
| PC | 위성 위치 = **무대 각도센서 실제 각도** (모니터 로그), 끊기면 예측. `tst run`에 맞춰 출발·정지, 패스로 속도 보정 | 시연마다 GUI를 다시 열지 않게 |
| PC | 산불 아이콘: 같은 지점 경보는 하나로, 다시 지나갔는데 경보 없으면 "꺼짐"으로 지움 | 오래된 경보가 쌓이지 않게 |
| PC | FreeRTOS 측정(SAFE 해제 시간, 경보 지연 등)은 화면 대신 `logs/freertos_meas_날짜.csv`에 기록 | 보고서용 |
| PC | 모니터 `run_monitor.bat`: 로그(검은 창) + **명령 입력 창**(빠른 버튼), 대시보드·Nucleo 포트는 건너뜀, 무대 `ang on` 자동 | 명령과 로그 분리 |
| PC | 튜닝 툴 `cam_tuner.bat`: 더블클릭(포트 자동), **노출 슬라이더**, 창 크기 고정, 재연결 | 시연장에서 바로 조정 |

실행 순서: `run_dashboard.bat` → `run_monitor.bat` → (Nucleo USB가 있을 때만) `cam_tuner.bat`.

안 된 것: Nucleo superloop 비교 측정, 고장 주입·강제 SAFE 시간 측정(CSV에 자동 기록되게만 함), 각도센서(AS5600) 배선 접촉 불량(전체의 약 5 % 끊김), 회전 중 모터 시동 때 보드 리셋.

## v1.0 팀 원본

중간발표 이전의 팀 코드입니다. 이후 모든 변경의 기준입니다.

## v1.1 성능 확인 + 기능 변경 (브랜치 `v1.1`, 12/12 보드 확인 반영)

### v1.1 최종 상태 (12/12 21:40, 하드웨어 팀 보드 시험까지)

된 것 (보드 4대에서 확인)
- 보드 4대 링크 양방향 (Zybo↔Nucleo, Zybo↔EPS, 위성↔지상국 무선 CRC 0)
- 실제 카메라 (160x120, 컬러바 정상), 산불 1차·2차 판단 → 경보 → 지상국 ACK (평균 99 ms)
- 고화질 사진: 160x120 → Zybo JPEG → 지상국 GUI (약 550 B, 0.9 s, 빠진 조각 0)
- SAFE·PL watchdog·고장 주입/복구, FreeRTOS 효과 측정 (Mutex/Binary, Counting semaphore, CPU 사용량)
- 무대 Uno 최종 코드 (모터 1개, 태양 LED 4개, 한 바퀴·패스 시간, 궤도 일식 %) — 컴파일까지

안 된 것 (다음 작업)
- 회전판 구동: 바퀴 마찰·유격으로 일정 구간에서 멈춤 (부품 교체 예정)
- 무대 Uno 최종 코드 보드 시험, 포토인터럽터를 무대·지상국 Uno에 같이 연결
- 조도센서 일식 기준값 (EPS `thr`) — 회전 중 일식 구분 미확인
- 카메라 객체 인식 (학습 필요), 노출 조정, 회전 중 산불 감지
- Zybo SD 카드 부팅 + 보조배터리: `prebuilt/zybo/sd/BOOT.BIN`과 `zybo/make_sd.bat` 준비됨 (12/12 23:10), 보드에서 SD 부팅은 아직 확인 안 함
- Nucleo FreeRTOS vs super loop 측정
- 주의: 지상국 Uno RAM 여유 적음, USB 허브가 가끔 끊김 (Nucleo 리셋 → 위성 SAFE)
- 자동 촬영(5초마다 사진)은 시험 브랜치 `test/1212-auto-photo`에만 있음 (v1.1에 안 합침)


코드 작성 완료. 확인한 것: Uno 3대·Nucleo 컴파일, PC 툴 실행(GUI `--demo`, 사진 조립), Zybo 문법 검사(가짜 헤더), PL 시뮬레이션 통과(Icarus Verilog, `tb_pl_watchdog.v`: task별 watchdog·hardware trace).
Zybo 빌드 통과(Vivado/Vitis 2022.2, 12/11): 결과물은 `prebuilt/zybo`. 빌드 수정 3가지: 폴더 이름에 띄어쓰기가 있어도 빌드됨(Vitis 작업 폴더는 `C:\p3_build_vitis`), FreeRTOS 도메인 이름 읽기 수정, BSP에서 `uxTaskGetStackHighWaterMark` 켜기.
아직: 실제 보드 동작.
보드에서 확인되면 `v1.2` 브랜치를 만들어 다음 버전을 시작합니다.

### 보드 시험 (12/11) — 브랜치 `fix/board-test-1211`

확인됨: Zybo 단독(PL watchdog 0.48 s 감지·복구, task별 watchdog, hardware trace), Nucleo↔Zybo(연결, `ping nuc` 1 ms, 사진 전달, 1차·2차 판단, 경보, RLE 768→200 B), EPS↔Zybo(전력 정보, 일식↔해 모드 전환), HC-12(`hc12 at` OK, 지상국 BEACON 수신). 카메라 없이 가짜 사진 모드.

시험에서 찾아 고친 버그

| # | 보드 | 증상 | 원인 | 수정 |
|---|---|---|---|---|
| 1 | Zybo | 지상국 ACK가 늦거나 없으면 경보마다 SAFE | ACK 대기(최대 ~1.3 s) 동안 Alert task가 살아 있음 표시를 안 해서 PL watchdog이 멈춤으로 오판 | `radio_send_reliable`: 잠금·ACK를 0.1 s씩 기다리며 `alive_self()` |
| 2 | Zybo | 사진 칸이 차면 `PHOTO_SLOTS_FULL` 14줄 + Nucleo CRC 오류 | 조각마다 로그 → NucRx task가 밀려 UART Lite FIFO 넘침 | 사진 1장당 1번만 기록 |
| 3 | Zybo, Nucleo | LOWPWR에서 산불 확정 불가 (`ANA frames=1~2 -> REJECT`) | Nucleo가 1초에 1장인데 산불은 1~2초면 시야를 지나감, 판단 창은 1.5 s | Zybo: LOWPWR에서는 창을 `min_frames`×1 s + 0.5 s로. Nucleo: 빨간 점을 보면 2초 동안 200 ms 촬영(burst) |
| 4 | Zybo | `hc12 at` → `Assert failed stream_buffer.c 811`로 멈춤 | CLI와 RadioRx가 같은 stream buffer를 동시에 읽음 | 시험 중에는 RadioRx가 응답을 모아 줌, 무선 잠금 |
| 5 | Zybo | 패스 중 CLI 먹통 + watchdog 만료 | 보낼 사진이 없으면 Downlink task(우선순위 2)가 쉬지 않고 돎 | 보낼 사진이 없으면 0.1 s 대기 |
| 6 | Uno 3대 | 지상국 `SELFTEST` 안 나오고 명령 안 됨 | Arduino_FreeRTOS 11이 `delay()`를 `vTaskDelay()`로 바꿈 → 스케줄러 시작 전 setup에서 호출 | setup에서는 `bootWait()`(바쁜 대기) |

무대 Uno (12/12): 회전판 시험(`tools/motor_test`, 모터 2개 시험)에서 정한 것을 `uno_testbed`에 합침 — **모터 2개**(ENB D6, IN3 D12, IN4 D13, 같은 PWM), **킥 스타트 800 ms**, 최소 PWM(`min`, `find`), 자동 부스트(`boost on`), 방향(`dir f|r`), 산불 시나리오 5 = **랜덤**(켤 때 기본, `fire N`초마다). 켜도 모터는 멈춰 있음(`speed N`으로 시작). 배선은 `uno_testbed/WIRING.md`.

남은 것: Nucleo가 Zybo 신호를 못 받으면 SAFE에서 계속 촬영을 멈춤 → JD1→D2 선 접촉 확인 필요(`ping nuc` 응답 없음). 지상국 새 hex로 `ping gnd`·경보 ACK·사진 다운링크 확인. → 12/12에 모두 확인

### 보드 시험 (12/12 18:40~21:05) — 4대 연결, 실제 카메라

시간순 (커밋 시각)

| 시각 | 내용 | 커밋 |
|---|---|---|
| 18:43 | 무대 Uno 모터 2개 버전 (이후 21:05에 팀 최종 코드로 바뀜) | 5568c3e |
| 18:50~19:45 | 보드 4대 연결, 업로드, 링크 점검 (HC-12 한쪽 방향 CRC 오류 → 지상국 HC-12 전원 접촉 불량, Zybo JD1→Nucleo D2 선) | |
| 20:08 | Zybo·Nucleo·지상국 버그 수정 (#7, #8, #11, #12, #14~#16), Zybo 성능 측정 | 212832f |
| 20:34 | 카메라 FireCamera 방식(#9, #10), Zybo SAFE 해제 순서(#13), 지상국 부저 끔 | f5e07b4 |
| 20:40 | 32x24 칸 평균, GUI 부드러운 확대 | ae92914 |
| 20:57 | 고화질 사진 (160x120 → Zybo JPEG → 연달아 보내기 + NACK), 보드에서 0.89 s 확인 | 9d53d90 |
| 21:01 | 이 CHANGELOG | 80c3fd5 |
| 21:05 | 무대 Uno를 팀 최종 코드로 교체 (아래) | |

확인됨: 보드 4대 모든 링크 양방향(Zybo↔Nucleo `ping nuc` 1~4 ms, Zybo↔EPS, 위성↔지상국 무선 PING 95 ms·CRC 0), 실제 카메라(OV7670 컬러바 8색), 산불 1차·2차 판단 → 경보 → 지상국 ACK(평균 99 ms), 위성→지상국 사진(고화질 JPEG, 아래).
배선에서 찾은 것: 지상국 HC-12 전원 접촉 불량(위성→지상국만 CRC 오류), Zybo JD1→Nucleo D2 선, 지상국 HC-12 VCC/GND는 빵판 말고 Uno 핀에 바로. USB 허브가 가끔 통째로 끊김(Nucleo 리셋 → 위성 SAFE).

시험에서 찾아 고친 버그

| # | 보드 | 증상 | 원인 | 수정 |
|---|---|---|---|---|
| 7 | Nucleo | 카메라를 꽂으면 SELFTEST 직후 멈춤 | 스케줄러 시작 전 mutex 생성 → BASEPRI로 TIM2(millis) 막힘 → `cam_init`의 `delay_ms` 무한 대기 (카메라 없을 땐 안 탐) | `selftest()`를 `log_init`·`link_init`보다 먼저 |
| 8 | Nucleo | 프레임 타임아웃 로그를 찍는 순간 `STACK_OVERFLOW Capture` | Capture 스택 128 words | 256 words, 프레임 대기 400→600 ms |
| 9 | Nucleo | 사진 대부분이 이전 프레임, 컬러바가 한두 줄만 | VSYNC 선 잡음(초당 ~100번, 실제 7.5번) → FIFO 쓰기가 몇 줄 만에 끝남 | 보드로 검증된 FireCamera 방식: 160x120 레지스터, VSYNC 양쪽 에지 + **HREF(PB8) 줄 수가 120일 때만** 받음, 보호 줄 2줄, RRST 클럭 여러 번 |
| 10 | Nucleo | 한 번 걸러 프레임 타임아웃 | FIFO를 다 읽은 뒤 상태를 무조건 IDLE로 덮어 그사이 걸어 둔 다음 촬영이 지워짐 (원래 코드) | DONE일 때만 IDLE |
| 11 | Zybo | `tasks` 명령에 `Assert failed tasks.c` | `xTaskGetHandle("Supervisor")` 이름 10자 > 한도 | 저장된 handle 사용 |
| 12 | Zybo | `hc12 at` 중 watchdog SAFE / AT 응답 ERROR | 무선 잠금 무한 대기, 1초 HB가 AT 명령에 섞임 | 0.1 s씩 기다리며 alive, 시험 중 HB 멈춤. `hc12 AT+RX`처럼 아무 AT 명령 가능 |
| 13 | Zybo | SAFE 해제 0.5 s 뒤 다시 SAFE | task를 먼저 깨우면 Downlink가 아직 SAFE인 것을 보고 다시 멈춤 | 모드를 먼저 바꾸고 깨움 |
| 14 | Zybo | `race` 시험이 보호 없이도 늘 OK | Cli(1)가 RaceA(2)를 만들면 끝까지 돌아 RaceB와 겹치지 않음 | 둘 다 만든 뒤 출발 |
| 15 | 지상국 | 받은 hex(다른 PC 빌드)가 SELFTEST 뒤 멈춤 / 위성 재시작 때 `STACK_OVERFLOW IDLE` 1회 | 라이브러리 버전 차이로 보임 (11.1 → 11.3.3에서 다시 빌드하니 정상) | 이 PC에서 다시 빌드, 스택 넘침·malloc 실패를 시리얼로 출력 |
| 16 | 지상국 | 버튼2(SAFE)가 혼자 눌림 | HC-12 송신 때 D6이 튐 | 버튼 60 ms 디바운스 |

측정 (Zybo, `docs/measurements`에 올릴 값)

| 항목 | 결과 |
|---|---|
| task별 CPU (PL trace 30 s) | Analysis 0.3 %, NucRx 0.3 %, 나머지 ~0 → **99.1 % 여유** |
| 우선순위 역전 `inv 20` (마감 300 ms) | Mutex 평균 177 ms, 놓침 0/20 / Binary semaphore 489 ms, 놓침 20/20 |
| 공유 값 꼬임 `race 10` | Counting semaphore 0/10 / 보호 없는 정수 5/10 |
| 고장 감지 `fault` | 470~529 ms (watchdog 0.5 s), 지상국 알림까지 431~512 ms, 해제 10 ms |
| 산불 경보 지연 `fire` | 평균 99 ms (5/5, 재전송 0) |

기능 변경 (12/12)

| 보드 | 변경 전 | 변경 후 | 이유 |
|---|---|---|---|
| Nucleo | 320x240, 가운데 1픽셀로 32x24 | **160x120**(FireCamera 레지스터, `cam qvga`로 320x240 가능), 칸 평균으로 32x24 | 컬러바 정상, 7.5 fps, 읽기 53→29 ms |
| Nucleo→Zybo→지상국 | 사진 32x24 RGB332(768 B), 조각마다 ACK (약 220 B/s) | 산불 확정 뒤 Zybo가 **160x120 원본을 요청**(`FULL_PHOTO`, 115200 bps 4.8 s) → **Zybo가 JPEG 압축**(`zjpeg.c`, q=10, 39 ms) → 무선은 JPEG 본문만(~550 B, 머리 607 B는 PC가 다시 만듦) → **조각을 연달아 보내고 PHOTO_END/NACK으로 빠진 것만 다시** | 패스 약 6초 안에 사람이 알아볼 사진. 시험: 554 B를 **0.89 s**, 빠진 조각 0. 압축을 Zybo가 맡음(처리 성능 분배) |
| 지상국 | 부저 | `buz 0|1|2` (기본 0 끔) | 시험 중 소음 |
| PC | GUI 사진 네모 확대 | JPEG 표시·저장, 32x24는 부드럽게 확대 | |

무대 Uno 최종 코드 (21:05, 팀에서 받은 `uno_testbed_A1_D2_log.ino`로 교체): 모터 1개(ENA D5, IN1 D7, **IN2 A1**), 태양 LED 4개(D3/D6/D12/A0), 산불 LED 3개(D9/D10/D11, `s 0~4`, 버튼 D4), 포토인터럽터 D2가 가려지면 태양 LED만 끔. Task 4개(Motor·Sun·Fire·USB) + queue 3개. 명령 `run N` / `speed N` / `jog N` / `stop` / `sun on|off` / `all off` / `status`. 컴파일 확인(플래시 12 KB, RAM 447 B), `prebuilt/uno_testbed.hex` 갱신. 보드 동작은 아직 이 PC에서 확인 안 함. `uno_testbed/WIRING.md`도 새 배선으로 다시 씀.

남은 것: 노출(OV7670 AEC 목표 `reg w 24/25/26`)은 어두운 무대에서 다시 맞춤. 지상국 Uno RAM 여유가 적음(부팅 후 ~460 B, Pass 스택 여유 35 B) → 지상국에 기능 추가 시 주의. USB 허브 점검. `project3_sw_boards`(다른 PC 묶음)에는 Nucleo 카메라 수정까지만 반영됨.

기능 변경 (최종 시스템에도 그대로 들어감)

| 보드 | 변경 전 (v1.0) | 변경 후 | 이유 |
|---|---|---|---|
| Nucleo | 연속 2프레임 빨강이면 산불로 확정해 보고 | 빨간 점이 있으면 **후보 사진**만 Zybo로 전송 (1차 감지) | 처리 성능 분배: 카메라 타이밍만 Nucleo가 지킴 |
| Zybo | 경보 위치 계산·송신만 (영상 처리 없음) | **분석 task**: 후보 사진 여러 장으로 확정 판단(LED 밝기 흔들림, 빨간 영역 크기), **사진 압축** | 중간발표 피드백: Zybo 계산 성능 활용 |
| Zybo | 명령 3종, 상태 보고는 heartbeat뿐 | **TC task**(명령 실행·결과 기록) + **TM task**(배터리, 일식, 모드, 사진 칸, 명령 결과, 통신 오류 1초마다), Message buffer로 TM 전달 | 무선 TM만으로 위성 상태 확인 |
| Zybo | SAFE는 모드 플래그로 촬영·송신을 건너뛰기만 | 고장 task·사진 송신 task 정지(vTaskSuspend), 감시 task 우선순위 3→6(vTaskPrioritySet), 해제 시 복구 | 모드에 따라 스케줄링 자체를 바꿈 |
| Zybo PL | watchdog 1채널 | **task별 watchdog**(멈춘 task 기록), **hardware trace**(task 전환 시각 기록, trace hook) | 어느 task가 멈췄는지, CPU 부담 없는 측정 |
| Zybo | 패스가 끊기면 다음 패스에서 사진 처음부터 | 중단된 조각부터 **이어 보내기** | 짧은 패스에서도 끝까지 받기 |
| Zybo | BEACON 수신 간격으로 한 바퀴 시간 추정 | BEACON에 실려 온 한 바퀴 시간으로 경도 계산 (첫 바퀴는 40초) | 무선 재전송 지연 오차 제거 |
| 지상국 Uno | 포토인터럽터로 패스 시작·끝만 감지 | 한 바퀴 시간·패스 길이를 ms로 계산, BEACON에 6바이트(한 바퀴 ms 4 B, 패스 ms 2 B)로 실어 보냄, PC에 `LAP period=… pass=…` 출력. TM 수신·TC 송신 | 회전판 속도가 달라도 정확한 값 사용 |
| Nucleo | 촬영이 멈춰도 tick 동작 | SAFE·LOWPWR에서 **tickless idle** | 절전 |
| Nucleo | 산불 상태 비트 2개를 event group으로 | 지역 변수 | 한 task만 쓰므로 불필요한 객체 제거 |
| 무대 Uno | 태양 LED 제어 없음 (일식은 EPS 조도센서가 방향으로 판단) | **SunTask**: 포토인터럽터 신호 기준으로 일식 구간에 태양 LED 끔 (binary semaphore FromISR + vTaskDelayUntil) | 궤도 일식 구간과 맞추기 |
| PC | p3_monitor: USB 로그 디버그 화면 | **지상국 GUI**: 위성 관제(요약 카드, 궤도 지도, 이벤트, 명령 버튼) + FreeRTOS 모니터. 무선 TM만 사용 (p3_monitor는 디버그용으로 유지) | 실제 관제처럼 TM 중심 |
| 전체 | Nucleo Polled loop 비교 모드 | 두 카테고리 비교: 평소 문제(Nucleo Polled loop ↔ FreeRTOS) / 드물지만 치명적인 문제(Zybo 기능 끔 ↔ 켬) | FreeRTOS 적용 효과를 기능별로 보임 |

성능 확인 도구 (설정으로 끌 수 있음)

| 보드 | 변경 전 (v1.0) | 변경 후 | 이유 |
|---|---|---|---|
| 무대 Uno | 한 방향 연속 회전만 | `lap`(차광판이 다시 지나가면 정지), `back`(반대로 한 바퀴) 명령 | USB를 꽂은 채 측정할 때 선이 감기지 않게 |
| Nucleo | `snap`으로 사진 한 장씩 | 연속 사진 전송 명령 | 카메라 기준값을 실시간으로 맞추기 |
| PC | 로그 모니터 | 카메라 튜닝 툴 (실시간 사진, 빨간 판정 표시, 기준값 슬라이더, 기록 저장) | 센서 값 확인 시간 단축 |

v1.x 시험: 카메라 기준값·오탐률, EPS 조도값 한 바퀴 기록, HC-12 성능, Nucleo Polled loop ↔ FreeRTOS, Zybo 기능 끔 ↔ 켬 (FreeRTOS 적용 효과 측정)

## v1.3 위성 조립 + 보조배터리 운용 (브랜치 `v1.3`, 12/15)

완성본 아님 (조도 기준값·카메라 DMA·사진 화질 남음). 아래 12/14 Flatsat, 12/15 보조배터리 시험에서 확인.

| 보드 | 12/12 판에서 바뀐 것 |
|---|---|
| Zybo | PL watchdog 고장 알림(SAT_FAULT)을 Supervisor가 ACK·재전송으로 한 번 더 보냄 (ISR 알림은 다른 프레임과 섞여 1/3 놓침 → 10/10). TM 23번째 바이트 = EPS 조도값/4. **QSPI 부팅** (`prebuilt/zybo/BOOT.BIN`, JP5 = QSPI) |
| 지상국 Uno | TM 줄 끝에 `ldr=` (조도값). 옛 22 B TM도 받음 |
| 테스트베드 Uno | **AS5600 각도 센서**로 교체: 패스 0°~27°, 일식 131°~257°(35 %) 각도 구간, `zero` / `zero mid`(지금 위치 = 패스 한가운데), `pass D`, `ecl A L`(EEPROM 저장). 산불 버튼 D4 = 1~3곳 무작위, 소화 버튼 A2. I2C 버스 복구. D2 = 지상국으로 패스 신호 출력 |
| PC 관제 GUI | "조도센서" 카드. `P3_GUI_LOG=파일`이면 받은 줄을 로그로 남김 |
| Nucleo | 변경 없음 (12/12 판). 팀 v1.2 DMA 코드는 실제 보드에서 ① 스케줄러 전 mutex로 1 ms 타이머 멈춤(12/12에 고친 버그) ② guard 2줄 세기가 안 끝나 정상 프레임 버림 ③ Capture 스택 128 부족 → 고화질 전송과 함께 다시 합칠 예정 |

### Flatsat 시험 (12/14 21:45~22:16) — 4대 연결, 10분 연속 운용

결과: `action item/측정_1214/flatsat_성능검증_1214.md`. 링크·경보·고장 복구·inv·race 모두 12/12과 같음, 10분 동안 리셋·메모리 누수 0. Zybo CPU 여유 94 % (5초마다 전체 사진 수신으로 NucRx 4.5 %).

| # | 보드 | 증상 | 원인 | 수정 |
|---|---|---|---|---|
| 1 | Zybo | PL watchdog 고장 알림(SAT_FAULT)을 지상국이 3번 중 1번 못 받음 (`RX_CRC_ERR`) | WDT ISR이 SAT_FAULT를 HC-12 FIFO에 ACK 없이 한 번만 씀 → 다른 task가 보내던 프레임과 섞이는 것으로 보임 | `zapp.c`: ISR 즉시 알림은 그대로, Supervisor가 무선 잠금을 잡고 `radio_send_reliable`로 한 번 더 (ACK·재전송). 10회 시험 10/10 ACK, 1번은 재전송으로 받음 |
| 2 | 지상국 | HC-12 VCC가 빠지면 가짜 PONG(25 ms)·`RX_UNEXPECTED BEACON` | 전원 없는 HC-12를 거쳐 TX가 RX로 되돌아옴 | 배선 문제 (코드 변경 없음). `at` 응답이 비면 VCC 확인 |

### 보조배터리 운용 (12/15)

- Zybo: JP5 = QSPI로 혼자 부팅 (`action item/sd_build/v13_1215_ldr/BOOT.BIN`, `program_flash`는 JP5 = JTAG일 때만 됨).
- TM에 조도센서 칸 추가 (`P3_TM_LIGHT`, 23번째 바이트 = EPS analogRead / 4). 지상국 TM 줄 끝 `ldr=`, 관제 GUI 위쪽 "조도센서" 카드. 옛 지상국은 이 칸을 무시하므로 서로 섞여도 동작.
- 위성 보드끼리 통신이 안 되던 원인: EPS Uno 쪽 GND 선이 GND 핀이 아니었음. 전원이 다른 보드(배터리 ↔ PC)끼리는 GND 선이 꼭 있어야 함.
- Nucleo 전원: EPS 5V → Nucleo E5V, JP5 = E5V.

## 예정

### v2.0 최종 시스템 (v1.x에서 달라지는 것만)

| 항목 | v1.x | v2.0 | 이유 |
|---|---|---|---|
| 회전 | `lap`으로 한 바퀴만 돌고 멈춤 | 한 방향 연속 회전 | PC 선이 없으므로 계속 돌 수 있음 |
| Zybo 실행 | PC(JTAG)로 올려 실행 | SD 카드 부팅 이미지(BOOT.BIN) | 회전 중 PC 선을 꽂을 수 없음 |
| 전원 | 정지 시험은 모든 보드 PC USB, 회전 시험은 Zybo만 PC USB (Nucleo 보조배터리, EPS는 Nucleo 5V) | 보조배터리 (Zybo·Nucleo 직결, EPS는 Nucleo 5V에서) | 위성에 선이 없어야 함 |
| 기준값 | 코드 기본값 + 실시간 조정 | v1.x 측정값을 코드 기본값으로 고정 | 전원만 켜면 바로 동작 |
| 성능 확인 도구 | 켬 | 끔 (설정 하나로 다시 켤 수 있음) | 불필요한 송신·부하 제거 |
| 상태 확인 | USB 콘솔(회전 시험은 Zybo 콘솔) + 무선 TM | 무선 TM + 지상국 GUI만 | 회전 중 USB 콘솔 없음 |
