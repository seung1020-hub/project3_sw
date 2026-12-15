# 인수인계 — 통합팀 안내 (v1.3 · 12/15)

**원칙: Zybo를 뺀 나머지(Nucleo, Uno 3대, 관제 GUI)는 통합팀이 직접 고치고 올립니다. Zybo 수정이 필요할 때만 코드 담당에게 요청합니다.**
(Zybo 빌드는 Vivado/Vitis가 설치된 PC에서만 되기 때문)

**요청하는 곳: 코드 담당에게 카톡 개인톡.** 보낼 때는 "무엇을 바꾸고 싶은지 + 정한 값" 한 줄이면 됩니다 (아래 각 작업의 **Zybo 요청** 줄). 문제가 생겨 도움이 필요할 때만 로그를 같이 보내 주세요.

바로가기: [zybo](../zybo) · [nucleo](../nucleo) · [uno_eps](../uno_eps) · [uno_ground](../uno_ground) · [uno_testbed](../uno_testbed) · [pc_tools](../pc_tools) · [prebuilt](../prebuilt) · [docs](.) · [CAMERA_TRAINING](CAMERA_TRAINING.md) · [GUIDE_DETAIL](GUIDE_DETAIL.md)

## 0. 준비 (한 번)

1. 이 저장소 받기: 첫 화면 README의 **v1.3 zip** (고친 코드를 올리는 법은 [`HOW_TO_UPDATE.md`](HOW_TO_UPDATE.md))
2. Python 3 → `python -m pip install pyserial pillow`
3. 보드별 프로그램 도구

| 보드 | 고칠 파일 | 빌드·올리기 |
|---|---|---|
| Uno 3대 (EPS, 지상국, 테스트베드) | 각 폴더 `.ino` | **Arduino IDE** (보드 Arduino Uno, 라이브러리 **FreeRTOS(feilipu)**, **AltSoftSerial**) → 업로드. 업로드 전 시리얼 모니터 닫기, 테스트베드는 모터 전원 끄기 |
| Nucleo | [`nucleo/src/`](../nucleo/src) | **STM32CubeIDE 설치**(무료, 툴체인만 씀) → [`nucleo\build.bat flash`](../nucleo/build.bat) (빌드 + NODE_F103RB 드라이브에 복사). Nucleo USB 연결, **JP5 = U5V** |
| 관제 GUI | [`pc_tools/p3_gui.py`](../pc_tools/p3_gui.py) | Python. `pc_tools\run_gui.bat COMx` |
| Zybo | — | **코드 담당에게 요청** |

4. 배선·보드 설명: [`GUIDE_DETAIL.pdf`](GUIDE_DETAIL.pdf) 2장 (전체 핀맵). **보드별 핀맵·명령은 각 폴더 README에도** 있습니다 — [`zybo/`](../zybo), [`nucleo/`](../nucleo), [`uno_eps/`](../uno_eps), [`uno_ground/`](../uno_ground), [`uno_testbed/`](../uno_testbed) (GitHub에서 폴더를 열면 아래에 바로 보임, 테스트베드 자세한 배선은 [`uno_testbed/WIRING.md`](../uno_testbed/WIRING.md))
5. 화면 두 개

| 화면 | 띄우는 법 | 로그 (문제 생기면 이 파일) |
|---|---|---|
| **관제 GUI** (위성 상태·조도·경보·사진) | [`pc_tools\run_gui.bat COMx`](../pc_tools/run_gui.bat) (지상국 Uno 포트) | `pc_tools/logs/gui_날짜.log`, 사진 `pc_tools/photos/` |
| **로그 모니터** (USB로 꽂힌 보드 전부) | [`pc_tools\run_monitor.bat COMa COMb …`](../pc_tools/run_monitor.bat) | `pc_tools/logs/session_날짜.log` |

로그 모니터 아래 입력창에 `tst run 100`, `tst ang`, `eps status`처럼 [보드] + 명령 (또는 `COM6 ang`). COM 번호는 장치 관리자 → 포트. 한 포트는 한 프로그램만 열 수 있습니다.

## 1. 작업별로 할 일

**줄 번호는 v1.3 기준** (코드가 바뀌면 변수·함수 이름으로 찾기).

### ① 태양 LED 배치 · 조도센서 (Zybo 요청 없음)
- 태양 LED 4개를 회전판 둘레(지도 띠 아래)에 배치하고, EPS 조도센서가 LED를 정면으로 보게.
- `tst run 100`으로 3바퀴 → 관제 GUI "조도센서" 카드 값을 **태양 켜짐 / 일식** 구간에서 읽기 → 그 중간값을 기준으로.
- 고칠 곳:
  - 일식 기준 조도: EPS 시리얼 `thr N`으로 시험 → 정하면 [`uno_eps/uno_eps.ino`](../uno_eps/uno_eps.ino) 31줄 `thr = 300` 고쳐 업로드
  - 일식 각도 구간: 테스트베드 `ecl A L` (EEPROM에 저장, 업로드 필요 없음). 기본값은 [`uno_testbed/uno_testbed.ino`](../uno_testbed/uno_testbed.ino) 50줄
  - 관제 GUI 지도의 일식 표시: [`pc_tools/p3_gui.py`](../pc_tools/p3_gui.py) 34줄 `ECL` (지금 0.50/0.35 → 테스트베드 131°/126°에 맞추기)

### ② 산불 LED 배치 (Zybo 요청 1줄)
- 산불 LED A·B·C를 지도 띠에 배치. 핀은 테스트베드 D9/D10/D11 ([`uno_testbed.ino`](../uno_testbed/uno_testbed.ino) 23줄 `FIRE_PIN`).
- 원판을 손으로 돌려 **각 LED가 카메라 정면일 때** `tst ang` → `deg=○○` 읽기.
- 관제 GUI 지도의 산불 위치: [`p3_gui.py`](../pc_tools/p3_gui.py) 33줄 `SITE_DEG`.
- **Zybo 요청**: "산불 A = ○○°, B = ○○°, C = ○○° (테스트베드 각도)" → 코드 담당이 Zybo 각도로 바꿔 넣음 (`zapp.c` 851줄 `site_deg`, 기본 60/180/300°).
  - 지금 기본 위치에 맞춰 배치하면 요청 필요 없음.

### ③ 카메라 학습 · 산불 인식 (Nucleo는 직접, Zybo 2차 판단 값만 요청)
- 순서 전체: [`CAMERA_TRAINING.md`](CAMERA_TRAINING.md). 데이터는 **회전 우선**(`tst run 100`), 멈춘 사진은 보충.
- 학습 중에는 **위성 보드 3개 모두 PC USB**에 (전원 섞으면 통신 안 될 수 있음). Nucleo **JP5 = U5V**, EPS→E5V 선 빼기.
- **오탐 원인 줄이기 (하드웨어)**: 카메라 시야에 들어오는 **빨강·깜빡이는 LED를 가리기** — 태양 LED 반사(12/15 오탐 원인), 보드의 전원·상태 LED(Nucleo LD1·LD2·LD3, Uno ON·L, EPS 부하·토큰 LED, Zybo LED), 지상국 RGB. 깜빡이는 빨간 LED는 2차 판단(깜빡임)까지 통과할 수 있음. 검은 테이프나 카메라 각도로.
- 1차 판단(Nucleo, 직접): [`nucleo/src/cam.c`](../nucleo/src/cam.c) 15~16줄 기준값(`g_red_min`, `g_red_margin`, `g_red_pixels_min`), 판정식 `is_red()` 228줄, 프레임 처리 `cam_read_frame()` 246줄 → `nucleo\build.bat flash`. 시험은 Nucleo `thr <min> <margin> [pixels]`.
- 2차 판단(Zybo): Zybo 콘솔 `ana <frames> <flicker> <area_min> <area_max> <window_ms>`로 시험 (Zybo USB를 PC에, 재부팅하면 사라짐).
- **Zybo 요청**: 정한 `ana` 값 한 줄 (예: "`ana 3 15 2 200 1500`으로 기본값 바꿔 주세요"). 판단 방식 자체를 바꿔야 하면 무엇을 바꾸고 싶은지 설명.

### ④ 사진 해상도 · 압축률 (대부분 Zybo 요청)
- 관제 GUI로 내려온 사진(`pc_tools/photos/gui_photo*.jpg`)과 같은 장면 원본([`cam_dump.py`](../pc_tools/cam_dump.py))을 비교해 필요한 화질 정하기.
- **Zybo 요청**: "JPEG 품질 ○○로" (Zybo `zapp.c` `int q = 10`). 해상도(160×120)를 바꾸려면 Nucleo·Zybo·지상국을 같이 바꿔야 해서 코드 담당과 상의.
- 참고: 화질을 올리면 전송 시간이 늘어 패스 폭(테스트베드 `pass D`)도 늘려야 함.

### ⑤ 관제 GUI 다듬기 (직접)
- [`pc_tools/p3_gui.py`](../pc_tools/p3_gui.py): 화면 구성 `_build_ops()` 159줄, 명령 버튼 180줄, 지도 `draw_map()` 183줄, TM 표시 `on_tm()` 247줄. `run_gui.bat --demo`로 보드 없이 화면 확인.
- 참고할 레퍼런스: 실제 위성 관제 화면, NASA **Open MCT**, **SatNOGS**, **Yamcs**·**COSMOS**, 마음에 드는 대시보드.
- 위성이 보내지 않는 새 값을 띄우려면 TM 칸 추가가 필요 → **Zybo 요청** ("TM에 ○○ 추가"). 지상국 출력([`uno_ground.ino`](../uno_ground/uno_ground.ino) `" ldr="` 줄 참고)과 GUI `on_tm()`은 직접.

### 공통 주의
- [`common/p3_proto.h`](../common/p3_proto.h)(통신 규칙)를 바꾸면 Zybo도 다시 빌드해야 합니다 → 바꾸기 전에 코드 담당과 상의. Uno 폴더의 `p3_proto.*`는 이 파일 복사본.
- 고친 코드는 [`HOW_TO_UPDATE.md`](HOW_TO_UPDATE.md)대로 GitHub에 올리고 `CHANGELOG.md`에 한 줄.

## 2. 도움이 필요할 때 보낼 것 (카톡 개인톡)

| 상황 | 보낼 것 |
|---|---|
| 무엇이든 이상함 | `pc_tools/logs/` 최신 파일 (gui, session) + 무엇을 하다가 그랬는지 한 줄 |
| 보드 하나가 응답 없음 | 그 보드 USB를 PC에 꽂고 로그 모니터로 켤 때 나오는 줄 (배너, `[ERR]`) |
| 배선 확인 | 꽂힌 곳이 글씨까지 보이게 찍은 사진 |

## 3. 자주 겪은 문제 (12/14~15)

| 증상 | 원인·해결 |
|---|---|
| 보드끼리 통신이 한쪽만 되거나 안 됨 | **GND**: 위성 보드끼리는 **같은 전원**에 (모두 보조배터리, 또는 모두 PC 허브). 배터리 ↔ PC를 섞으면 GND 선을 이어도 안 될 수 있음 (12/15 미해결). GND 선은 핀 이름을 글씨로 확인 |
| 지상국이 늘 "패스 중" | 테스트베드 D2 ↔ 지상국 D2 선, 두 Uno GND |
| 테스트베드 `no I2C`, `MD=0` | AS5600 점퍼 다시 꽂기, 자석 바로 아래 1~3 mm, 쇠 받침 피하기. VCC·GND가 바뀌면 Uno까지 멈춤 |
| 지상국 `ping`에 25 ms PONG, `RX_UNEXPECTED BEACON` | 지상국 HC-12 VCC 빠짐 |
| USB를 꽂았는데 PC에 안 잡힘 | 허브 **빨간 포트는 충전 전용**(데이터 안 됨), 파란 포트 쓰기 |
| Zybo가 안 켜짐 / 프로그램이 없음 | JP5가 **QSPI**인지, 전원을 껐다 켰는지 (리셋 버튼으로는 부팅 모드 안 바뀜) |
| Nucleo 전원 안 들어옴 (EPS에서 받을 때) | JP5 = E5V, 5V 선이 CN7 "E5V" 칸(안쪽 줄) 또는 CN6 "5V", **EPS 쪽 GND 선이 진짜 GND 핀인지** |
| 위성이 SAFE (GUI 빨강) | 관제 GUI **SAFE 해제** 버튼. 시리얼 포트를 새로 열면 Uno가 리셋돼 SAFE가 날 수 있음 |
