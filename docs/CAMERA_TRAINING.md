# 카메라 학습·산불 인식 작업 안내 (인수인계, v1.3 · 12/15)

목표: 회전판 위 위성 카메라가 **산불 LED(A·B·C)만 산불로 잡고**, 태양 LED 반사·조명·붉은 물체는 무시하게 만들기.
핵심: **데이터 모으기와 값 맞춰 보기는 PC + Nucleo(USB)로** 합니다. 코드·보드 프로그램은 코드 담당이 고치니, 모은 데이터와 로그를 보내 주세요 (3-1장).

## 0. 지금 인식이 어떻게 돌아가나

```
카메라 160x120 ─▶ Nucleo: 픽셀마다 빨강 판정, 32x24 칸에 표시 (1차) ─CAND─▶ Zybo: 여러 프레임 보고 확정/기각 (2차) ─▶ 경보·사진
```

| 단계 | 보드·파일 | 판단 기준 (v1.3 기본값) | 실시간 조정 |
|---|---|---|---|
| 1차 | Nucleo `nucleo/src/cam.c` | 160×120 픽셀마다 R ≥ **150**, R ≥ G + **60**, R ≥ B + **60** (228~231줄 `is_red()`) → 빨간 픽셀이 있는 32×24 칸 수(`red_cnt`)가 **1** 이상이면 후보 (15~16줄 `g_red_min`, `g_red_margin`, `g_red_pixels_min`) | Nucleo 콘솔 `thr <min> <margin> [pixels]` |
| 2차 | Zybo `zybo/sw/src/zapp.c` `analysis_task()` (503줄) | 1.5 s 안에 후보 프레임 **3장** 이상, 밝기 흔들림(깜빡임) **12** 이상, 크기 **1~300** 픽셀 (37줄 `g_ana = {켬, 3, 12, 1, 300, 1500}`) | Zybo 콘솔 `ana <frames> <flicker> <area_min> <area_max> <window_ms>`, `ana on` / `ana off` |

- 산불 LED는 테스트베드가 50 ms마다 밝기를 흔들어 줍니다 (`uno_testbed.ino` `showFire()`). 2차 판단의 "깜빡임"이 이것으로 진짜 불과 반사를 가립니다.
- Nucleo → Zybo로 가는 후보 정보(CAND): 중심 x·y, 빨간 픽셀 수, 빨강 합/16, 최대 빨강, 프레임 번호 (`common/p3_proto.h` 0x14).
- **12/15 시연에서 오탐 확인**: 산불 LED를 안 켰는데 1분에 경보 8건. 사진 왼쪽에 아주 밝은 빛(태양 LED·조명이 렌즈에 직접)이 찍힘 → 밝게 포화된 픽셀이 빨강으로 잡히는 것으로 보임. **첫 번째로 고칠 대상.**

## 1. 준비 (한 번)

1. Python 3 + `python -m pip install pyserial pillow`
2. **위성 보드 3개(Zybo, Nucleo, EPS)를 모두 PC 쪽 USB(허브 파란 포트)에** 연결. Nucleo **JP5 = U5V**, EPS에서 E5V로 받던 선은 빼기
3. 장치 관리자에서 Nucleo 포트(STLink Virtual COM Port) 확인 → 아래 `COMx`
4. (2차 판단까지 볼 때) Zybo PROG/UART를 PC에 연결 → 시리얼 115200 (`pc_tools/run_monitor.bat`이 편함)
5. **전원을 섞지 않기**: Nucleo만 PC, Zybo·EPS는 보조배터리처럼 섞으면 GND가 달라 Nucleo ↔ Zybo 통신이 안 됩니다 (12/15: Nucleo 신호가 Zybo에 안 들어가고 자기 신호가 되돌아옴. GND 선만으로 해결되는지는 확인 못 함). 학습 중에는 세 보드 모두 PC 쪽 USB로.

## 2. 데이터 모으기 (PC)

### 2-1. 멈춤 / 회전 나눠서

| 데이터 | 방법 | 왜 |
|---|---|---|
| 색 기준(1차 판단)용 대부분 | 원판을 **손으로 돌려 멈춘 상태**에서 각도·상황별로 찍기 | 빠르고 많이 모을 수 있음. 카메라가 보는 색은 회전과 거의 같음 |
| 흔들림·번짐 | **모터로 회전** (`run 60`~`run 100`) | 움직이는 LED·반사는 멈췄을 때와 다르게 찍힘 |
| 2차 판단(Zybo)용 | **모터로 회전**, 실제 운용 속도로 | "1.5초 안에 3장 이상, 깜빡임 12 이상"은 LED가 시야를 몇 프레임 동안 지나가는지 = 회전 속도에 달림 |
| 오탐 (태양 LED 반사) | **모터로 회전**, 태양 켬(`run N`) | 12/15 오탐은 태양 LED가 렌즈 앞을 지날 때 |

회전 중 USB 선 (위성 보드 3개가 원판 위에 있어 선 3가닥이 같이 돎, 한 묶음으로):
- **원판 중심 바로 위(스탠드 등)에서 USB 선을 늘어뜨리기** → 선이 둘레로 감기지 않고 꼬이기만 해서 여러 바퀴 버팀. 2~3바퀴마다 멈추고 원판을 손으로 반대로 돌려 풀기.
- 테스트베드는 한 방향으로만 돕니다. 왕복(정방향 한 바퀴 ↔ 역방향 한 바퀴)이 필요하면 코드 담당에게 요청 (`uno_testbed.ino` `setMotor()`의 IN1/IN2만 바꾸면 됨).
- 값을 다 정한 뒤 **마지막 확인**(경보가 맞게 뜨는지)은 선 없이 위성 전체를 보조배터리로 돌리고 관제 GUI로 봅니다 (경보는 무선).

### 2-2. 상황(label)

**상황(label)을 나눠서** 모읍니다. 최소한 아래는 꼭:

| label 예 | 상황 | 정답 |
|---|---|---|
| `fire_A`, `fire_B`, `fire_C`, `fire_AB` … | 산불 LED 켬 (`s A` 등), 카메라 정면 | 산불 |
| `fire_far` | 산불 LED가 화면 가장자리·멀리 | 산불 |
| `no_fire` | 산불 LED 끔, 평소 회전판 | 아님 |
| `sun_glare` | 태양 LED가 렌즈에 직접 (**12/15 오탐 원인**) | 아님 |
| `room_light`, `dark` | 실내등 켬 / 끔 | 아님 |
| `red_object` | 빨간 물체·옷·지도 빨간 부분 | 아님 |
| `rotating` | 회전 중 (흔들림·번짐) — 위 상황마다 | 각각 |

두 가지 도구:

| 도구 | 저장 | 쓰임 |
|---|---|---|
| `pc_tools/cam_tuner.bat COMx` | 32×24 PNG + `frames.csv` (빨간 픽셀 수, 중심, 합, 최대, 기준값) → `pc_tools/tuning/<시각>/` | 지금 판정 방식(1차)의 기준값 정하기, 상황별 "잡힌 프레임 / 전체" 바로 보기, 슬라이더로 `thr` 실시간 변경 |
| `python pc_tools/cam_dump.py COMx <label> [장수] [간격s]` | **160×120 원본 PNG** → `pc_tools/dataset/<label>/` | 새 판정 방식·모델 학습용 원본 (한 장 약 2초). v1.3 새 도구, 보드 시험은 아직 |

팁: label마다 50~200장 (멈춤 + 회전 섞어서). 카메라 위치를 **고정한 뒤** 모으기 (위치가 바뀌면 다시).

## 3. 값 맞추기 (빌드 없음)

1. `cam_tuner`로 상황별 결과를 보면서 Nucleo `thr`를 바꿈 → **산불 label은 높게, 나머지는 0에 가깝게**.
    - 포화 반사 막기 예: R만 보지 말고 G·B와의 차(`margin`)를 키우거나, 너무 밝은(R·G·B 모두 큰) 픽셀을 빼는 규칙 (→ 판정식 수정은 5장).
2. 회전시키며 Zybo `ana` 값을 바꿔 오탐·미탐 확인. 결과는 관제 GUI 경보, Zybo 로그 `ANA frames=… flicker=… area=… -> CONFIRM|REJECT`, `FIRE_ALERT`, `FIRE_REJECTED`.
3. 평가: label별 **검출률**(산불 label에서 경보 난 비율)과 **오탐률**(산불 아닌 label에서 경보 난 비율)을 표로 기록 → `docs/measurements/`에 올리기.

명령으로 바꾼 값은 **재부팅하면 기본값으로 돌아갑니다.** 정한 값을 꼭 적어 두세요.

## 3-1. 보낼 것

| 보낼 것 | 위치 |
|---|---|
| 32×24 사진 + 판정 값 | `pc_tools/tuning/<날짜>/` 폴더 zip (`frames.csv` 포함) |
| 160×120 원본 | `pc_tools/dataset/` 폴더 zip (label별 폴더) |
| 경보가 맞게/엉뚱하게 뜬 기록 | `pc_tools/logs/` 의 gui·session 로그 + "상황별로 경보 떴다/안 떴다" 표 |
| 명령으로 찾은 값 | 예: "`thr 170 70 2`, `ana 3 15 2 200 1500`일 때 오탐 0, 검출 9/10" |

## 4. (코드 담당 참고) 정한 값 넣기

| 보드 | 고칠 곳 | 빌드·올리기 | 누가 |
|---|---|---|---|
| Nucleo | `nucleo/src/cam.c` 15~16줄 기본값 | `nucleo`에서 `make` (STM32CubeIDE 툴체인) → `build/p3_nucleo.bin`을 NODE_F103RB에 복사, `prebuilt/p3_nucleo.bin`도 교체 | 직접 (1~2분) |
| Zybo | `zybo/sw/src/zapp.c` 37줄 `g_ana` | `zybo\build.bat sw` → `zybo\make_sd.bat` → QSPI 쓰기 (`prebuilt/zybo/sd/README.md`) | **Vivado/Vitis 있는 PC에 부탁** |

## 5. (코드 담당 참고) 판정 방식을 바꿀 때

- **Nucleo 쪽(추천: 직접 빌드 가능)**: `cam.c` `cam_read_frame()` (246줄)에서 FIFO를 한 픽셀씩 읽으며(268~282줄) 판정하고 32×24 RGB332 사진도 만듦. 판정식은 `is_red()` (228줄).
  - 제약: STM32F103 **RAM 20 KB** (v1.3에서 약 17 KB 사용, FreeRTOS 힙 포함), 프레임마다 처리 시간 수십 ms. → 신경망 모델은 어렵고 **색 범위·밝기 포화 제외·크기·모양 규칙**이 현실적. PC에서 `dataset`으로 규칙을 먼저 만들어 보고 옮기기.
- **Zybo 쪽**: `analysis_task()`에서 여러 프레임의 CAND를 모아 판단. ARM A9라 계산 여유는 크지만 고칠 때마다 Vitis 빌드 필요 (개발 중에는 JP5 = JTAG, `build.bat sw` → `run.bat` 반복, 최종만 QSPI).
- CAND에 새 값을 실어야 하면 `common/p3_proto.h`(CAND 0x14)와 Nucleo·Zybo를 같이 고칩니다.

## 6. 참고
- 카메라 기본 해상도: `nucleo/inc/board.h` `CAM_QVGA_DEFAULT` (0 = 160×120). 노출·화이트밸런스 레지스터는 Nucleo `reg r|w <hex>`로 시험.
- 무선으로 내려온 사진(JPEG 품질 10, 약 0.5 KB)은 화질이 낮아 **학습용으로 쓰지 않기**. 학습은 USB 원본으로.
- 산불 위치 각도·좌표(경보 내용)는 인식과 별개: README 인수인계 2번.
