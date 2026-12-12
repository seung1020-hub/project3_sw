# CHANGELOG

버전마다 보드별로 무엇이 바뀌었는지 기록합니다. 자세한 설계는 `Project3_SW 설계서_v2` 문서를 봐 주세요.

| 버전 | 목적 |
|---|---|
| v1.0 | 팀 원본 (기준) |
| v1.x | 성능 확인 + 기능 변경. 실제 센서·통신 값을 확인하고 기준값을 정함. 대부분 정지 시험(모든 보드 PC USB), 회전 시험은 Zybo USB 하나만 연결하고 한 바퀴씩 |
| v2.0 | 최종 시스템: v1.x와 같은 기능을 PC 선 없이 운용 (연속 회전, 보조배터리, Zybo SD 부팅) |

## v1.0 팀 원본

중간발표 이전의 팀 코드입니다. 이후 모든 변경의 기준입니다.

## v1.1 성능 확인 + 기능 변경 (브랜치 `v1.1`, 보드 확인 전)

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

남은 것: Nucleo가 Zybo 신호를 못 받으면 SAFE에서 계속 촬영을 멈춤 → JD1→D2 선 접촉 확인 필요(`ping nuc` 응답 없음). 지상국 새 hex로 `ping gnd`·경보 ACK·사진 다운링크 확인.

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
