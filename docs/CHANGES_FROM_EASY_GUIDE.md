# 쉬운설명서 → 설계서 v2 변경사항

처음 팀에 공유한 「쉬운설명서(큐브위성 산불감시)」와 최종 「설계서 v2」(`docs/Project3_SW_설계서_v2.pdf`)를 비교해, **달라진 것만** 정리했습니다.
대부분 중간발표(12/10) 피드백과 발표 준비 중 정한 내용입니다. 버전별 코드 변경은 `v1.1` 브랜치의 `docs/CHANGELOG.md`를 보세요.

## 한눈에 보기

1. 회전판: **왕복 → 한 방향 연속 회전** (Zybo 보조배터리 + SD 카드 부팅)
2. 한 바퀴 시간: **40초 가정 → 포토인터럽터로 매 바퀴 측정**
3. 산불 판단: **Nucleo 혼자 → Nucleo 1차 + Zybo 2차** (처리 성능 분배)
4. 위성 상태 보고: **heartbeat만 → TM/TC** (지상국 GUI는 무선 TM만으로 표시)
5. SAFE: **모드 플래그 → task 정지·우선순위 변경**
6. PL: **watchdog 1개 → task별 watchdog + hardware trace**
7. FreeRTOS 효과 비교: **super loop 1가지 → 두 카테고리 (평소 문제 / 드물지만 치명적인 문제)**

## 항목별 비교

### 시험 환경

| 항목 | 쉬운설명서 | 설계서 v2 | 이유 |
|---|---|---|---|
| 회전 | 한 바퀴(약 40초) 돌고 반대로 돌아옴(왕복). Zybo PC 선이 꼬이지 않게 | **한 방향 연속 회전**(최종). v1.x 회전 시험은 Zybo USB만 연결하고 한 바퀴 돈 뒤 반대로 한 바퀴 돌려 선을 풂 | 실제 궤도처럼 계속 돌게. 왕복이면 경도 계산에 방향 부호를 뒤집는 처리가 필요함 |
| Zybo 실행 | PC USB 선으로 전원·프로그램·로그 | **SD 카드 부팅**(BOOT.BIN), 상태는 무선 TM과 GUI로 확인 | 연속 회전 중에는 PC 선을 꽂을 수 없음 |
| 전원 | 보조배터리 → Nucleo·Uno, Zybo는 PC | **보조배터리 → Zybo·Nucleo 직결, EPS Uno는 Nucleo 5V 핀**에서 | 위성에 외부 선이 없어야 함 |
| 한 바퀴 시간 | 40초로 가정, BEACON 받은 시각으로 보정 | **지상국 Uno가 포토인터럽터로 매 바퀴 측정**(한 바퀴 ms, 패스 ms) → BEACON에 실어 Zybo로. 무대 Uno도 같은 신호선을 받음 | 회전 속도가 바뀌어도 경도가 맞게, 무선 재전송 지연 오차 제거 |
| 일식 | 위성이 고정된 태양 LED 쪽을 보면 낮, 반대면 일식 | 태양 LED + 차광판. **무대 Uno가 패스 신호를 기준으로 일식 구간에 태양 LED를 끔**(SunTask) | 일식 길이를 명령(`ecl`)으로 정할 수 있음 |

### 위성 기능

| 항목 | 쉬운설명서 | 설계서 v2 | 이유 |
|---|---|---|---|
| 산불 판단 | Nucleo가 연속 2프레임 빨강이면 확정 | **Nucleo 1차**: 빨간 점이 있으면 후보 사진만 Zybo로 / **Zybo 2차**: 후보 여러 장으로 LED 밝기 흔들림·빨간 영역 크기를 보고 확정 | 중간발표 피드백: Zybo 계산 성능 활용. 카메라 타이밍은 Nucleo, 무거운 판단은 Zybo |
| 사진 | 32×24(768 B) 그대로, 저장 칸 N개 | **Zybo가 압축**, 저장 칸 **4개**, 패스가 끊기면 **중단된 조각부터 이어 보내기** | 짧은 패스에서도 끝까지 받기 |
| 상태 보고 | heartbeat(살아 있음)만 | **TM task**가 1초마다 배터리·일식·모드·사진 칸·명령 결과·통신 오류 전송, **TC task**가 명령 실행·결과 기록 | 지상국이 무선만으로 위성 상태를 봄 |
| SAFE 동작 | 모드를 SAFE로 바꿔 기능을 건너뜀 | **고장 task·사진 송신 task 정지**(vTaskSuspend), **감시 task 우선순위 3→6**(vTaskPrioritySet), 해제 시 복구 | 모드에 따라 스케줄링 자체를 바꿈 |
| 보드 끊김 | heartbeat 3번 누락 → SAFE | Nucleo heartbeat 0.35초 끊김 → **촬영만 중단, 나머지 기능 유지** | 카메라 고장으로 위성 전체를 멈추지 않음 |
| 재전송 | 경보가 겹치면 랜덤 시간(backoff) 뒤 재전송, software timer | ACK를 300 ms 기다리고 없으면 **최대 3번 재전송**(binary semaphore 타임아웃) | 구조 단순화 |

### PL (FPGA)

| 항목 | 쉬운설명서 | 설계서 v2 |
|---|---|---|
| watchdog | 1채널 (모든 task가 살아 있을 때만 kick) | 그대로 + **task별 watchdog**: 어느 task가 멈췄는지 PL이 기록 |
| 측정 | (선택) 타임스탬프 측정기 | **hardware trace**: task가 바뀔 때마다(trace hook) PL이 시각 기록. CPU 부담 없이 스케줄링 측정 |

### FreeRTOS 기능

| 추가·변경 | 어디에 |
|---|---|
| Message buffer | 여러 task → TM task (길이가 다른 TM 메시지) |
| vTaskSuspend · vTaskPrioritySet | SAFE 동작 |
| Trace hook macro | task 전환 → PL hardware trace |
| Tickless idle | Nucleo: SAFE·LOWPWR에서 촬영이 멈추면 tick도 끄고 절전 |
| Binary semaphore(FromISR) · vTaskDelayUntil | 무대 Uno: 포토인터럽터 → SunTask, 일식 시각에 태양 LED 제어 |
| Event group 사용처 변경 | 산불 확정 조건(빨강 AND 2프레임)은 빠짐(Nucleo 지역 변수로) → task 생존 확인, 패스 상태, 카메라 켬 |

### FreeRTOS 효과 비교

| 쉬운설명서 | 설계서 v2 |
|---|---|
| super loop 버전과 FreeRTOS 버전 비교 그래프 (고장 반응 시간, 놓친 명령 수, 깨진 프레임 수) | **두 카테고리**로 비교. ① 평소에 계속 생기는 문제: Nucleo Polled loop ↔ FreeRTOS (프레임 손실, 명령 응답 지연, CPU 쉬는 시간, 주기 흔들림) ② 가끔 생기지만 치명적인 문제: Zybo 기능 끔 ↔ 켬 (사진 송신 중 산불 경보 지연, 무한 루프 고장 감지·복구 시간, 우선순위 역전 Mutex ↔ Binary semaphore, 공유 값 꼬임 정수 ↔ Counting semaphore). 측정은 PL hardware trace와 GUI |

### 지상국 GUI

| 쉬운설명서 | 설계서 v2 |
|---|---|
| PC 화면에 사진과 위도·경도 표시 | 탭 2개: **① 위성 관제**(요약 카드, 궤도 지도, 배터리 추이, 통신 상태, 이벤트 기록, 명령 버튼) **② FreeRTOS 모니터**(실시간 지표, 기능 켬/끔 버튼) |

### 개발 방식

| 쉬운설명서 | 설계서 v2 |
|---|---|
| (없음) | GitHub 저장소로 관리. **v1.0** 팀 원본(중간발표 이전) → **v1.x** 성능 확인 + 기능 변경(정지 시험, 한 바퀴 회전 시험) → **v2.0** 최종 시스템(연속 회전, PC 선 없음) |
