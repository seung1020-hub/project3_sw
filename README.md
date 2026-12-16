# Project 3 — FreeRTOS 큐브위성 산불 감시 테스트베드

## ⬇️ 전체 코드 받기

| 버전 | 다운로드 |
|---|---|
| **v2.0 (최종, 12/16 시연)** | 이 폴더 (`Project3_SW_v2.0.zip`). 바뀐 점은 `docs/CHANGELOG.md` "v2.0" |
| v1.3 (12/15) | **[v1.3 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.3.zip)** |
| v1.1 (12/12) | [v1.1 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.1.zip) |
| v1.0 (중간발표 이전 원본) | [v1.0 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.0.zip) |

누르면 바로 zip이 받아집니다. (위 초록색 **Code** → **Download ZIP** 도 같음. 왼쪽 위 브랜치가 보고 있는 버전)

> **v2.0 (12/16, 최종)**: 보조배터리 무선 운용 + 관제 대시보드(`pc_tools/run_dashboard.bat`), JPEG 품질 50, 카메라 노출 고정·빨강 기준 150/125/7, EPS 일식 기준 150. 실행: `run_dashboard.bat` → `run_monitor.bat` → `cam_tuner.bat`.

> **v1.3 상태 (12/15)**: 위성 몸체에 보드 3개 배치, **보조배터리로 PC 없이 운용**(Zybo QSPI 부팅, Nucleo는 EPS에서 전원), 회전판 **AS5600 각도 센서**로 패스·일식을 각도 구간으로, 무선으로 TM·조도값·산불 경보·사진이 관제 GUI까지 오는 것 확인.
> 남은 일: 태양·산불 LED 배치와 조도 기준값, 카메라 학습·인식, 사진 해상도·압축률, 관제 GUI 다듬기, Nucleo DMA 카메라 합치기, 5초 자동 촬영(`test/1212-auto-photo`) 합칠지 결정. 자세히는 `docs/CHANGELOG.md` "v1.3".

**처음이면 `docs/GUIDE_QUICK.pdf` (한 장) → 자세히는 `docs/GUIDE_DETAIL.pdf` (2장 = 전체 핀맵).** 그림 안내서 `docs/TEAM_GUIDE.pdf`는 v1.0 기준입니다.

## 시스템 한눈에

```
 [위성 몸체 — 보조배터리]                                  [지상 — PC]
  Zybo (OBC) ──JD1/JD2── Nucleo + 카메라                    지상국 Uno ──USB── PC 관제 GUI
     │  └────JD3/JD4── EPS Uno (조도센서) ─5V→ Nucleo        ▲ D2 (패스 신호) + GND
     └─JE── HC-12 )))  ─────────── 무선 9600 ───────────  HC-12
                                                         테스트베드 Uno: 회전판 모터, AS5600,
                                                         태양 LED 4, 산불 LED 3, 버튼 2
```

## 폴더 (각 폴더 README에 핀맵·올리는 법·명령)

| 폴더 | 보드 / 내용 |
|---|---|
| [`zybo/`](zybo) | Zybo Z7-20 위성 두뇌(OBC): 모드·경보·사진 JPEG·PL watchdog. Vivado(`hw/`), FreeRTOS(`sw/src/`) |
| [`nucleo/`](nucleo) | Nucleo-F103RB 탑재체: OV7670 카메라, 산불 1차 판단, FreeRTOS / Polled loop 비교 |
| [`uno_eps/`](uno_eps) | 위성 전력(EPS) Uno: 조도센서·가상 배터리·전력 토큰, Nucleo 전원 |
| [`uno_ground/`](uno_ground) | 지상국 Uno: 패스 신호 → BEACON/LOS, 무선 수신 → PC, 명령 송신 |
| [`uno_testbed/`](uno_testbed) | 무대 Uno (시스템 밖): 회전판 모터, AS5600, 태양·산불 LED, 버튼 (`WIRING.md` 자세한 배선) |
| [`common/`](common) | 모든 보드 공통 통신 규칙 (프레임, CRC, 메시지, TM 칸) |
| [`pc_tools/`](pc_tools) | 관제 GUI, 로그 모니터, 카메라 튜닝 툴 |
| [`prebuilt/`](prebuilt) | 바로 올리는 완성 파일 (Nucleo .bin, Uno .hex 3개, Zybo bit·elf·**BOOT.BIN**) |
| [`tools/`](tools) | 시험용 단독 코드 (모터 작동 확인) |
| [`docs/`](docs) | 가이드, 핀 변경, 에러 코드, 설계서, CHANGELOG, GitHub 올리는 법 |

## 자주 찾는 것

| 하고 싶은 것 | 볼 곳 |
|---|---|
| 핀맵 전체 | `docs/GUIDE_DETAIL.md` 2장, 보드별은 각 폴더 README, 회로도와 다른 점은 `docs/PIN_CHANGES.md` |
| 보드에 올리기 | Uno: `prebuilt\upload_uno.bat ground COMx` (eps, testbed도 같음) · Nucleo: `prebuilt/p3_nucleo.bin` → NODE_F103RB · Zybo 개발: `zybo/build.bat` → `run.bat` · Zybo 운용(PC 없이): `prebuilt/zybo/sd/README.md` |
| 관제 GUI | `pc_tools\run_gui.bat COMx` (지상국 포트) |
| 로그를 한 화면에 | `pc_tools\run_monitor.bat` |
| 에러 뜻 | `docs/ERROR_CODES.md` |
| 고친 것 올리기·CHANGELOG | `docs/HOW_TO_UPDATE.md` (자세히는 `docs/GUIDE_DETAIL.md` 11장) |
| AI에게 물어보기 | `docs/GUIDE_DETAIL.md` 9장, `docs/SYSTEM_FOR_AI.md` |

## 인수인계

**통합팀 → [`docs/HANDOVER.md`](docs/HANDOVER.md)** (작업별로 할 일, 고칠 파일, 자주 겪은 문제). **Zybo를 뺀 나머지(Nucleo, Uno 3대, 관제 GUI)는 통합팀이 직접 고치고**, Zybo 수정만 코드 담당에게 카톡으로 요청합니다 (Zybo 빌드는 Vivado/Vitis PC에서만 됨). Nucleo 빌드는 [`nucleo/build.bat`](nucleo/build.bat).
카메라 데이터 모으기 자세히: [`docs/CAMERA_TRAINING.md`](docs/CAMERA_TRAINING.md). 로그는 `pc_tools/logs/`(관제 GUI·모니터가 자동 저장), 사진은 `pc_tools/photos/`.

<details>
<summary><b>작업별로 고칠 파일·줄과 다시 올릴 보드 (전체 표)</b> (펼치기)</summary>


줄 번호는 v1.3 기준입니다 (코드가 바뀌면 함수·변수 이름으로 찾으세요).

> **Zybo 빌드는 Vivado/Vitis 2022.2가 설치된 PC에서만** 됩니다 (설치 방법 `docs/GUIDE_DETAIL.md` 1장, 수십 GB). 설치가 어려우면 Zybo 쪽 수정(아래 2번 산불 위치, 3번 2차 판단, 4번 JPEG 품질)은 **고칠 값을 정리해서 Vitis가 있는 PC에 빌드를 부탁**하세요. 빌드 순서: `zybo\build.bat sw` → `zybo\make_sd.bat` → QSPI에 쓰기 (`prebuilt/zybo/sd/README.md`).
> Zybo 빌드 없이 할 수 있는 방법: 산불 LED를 **지금 기본 위치(60°/180°/300°)에 맞춰 배치**하기, 2차 판단은 Zybo 콘솔 `ana`로 시험해 값만 정하기 (재부팅하면 사라짐). **Zybo를 바꾸면 BOOT.BIN을 다시 만들어 QSPI에 다시 써야** 배터리 운용에 반영됩니다 (`prebuilt/zybo/sd/README.md`).

### 1. 태양 LED 배치 · 조도 기준 → 다시 올릴 보드: 없음 (기본값을 바꾸면 EPS Uno)
| 무엇 | 바로 바꾸기 (재부팅하면?) | 코드 기본값 |
|---|---|---|
| 일식 기준 조도 | EPS 시리얼 `thr N` (사라짐) | `uno_eps/uno_eps.ino` 31줄 `thr = 300` |
| 일식 각도 구간 | 테스트베드 `ecl A L` (EEPROM에 남음) | `uno_testbed/uno_testbed.ino` 50줄 `eclStartDeg = 131, eclLenDeg = 126` |
| 패스 폭 | 테스트베드 `pass D` (남음) | `uno_testbed/uno_testbed.ino` 55줄 `passDeg = 27` |
| 태양 LED 핀 | — | `uno_testbed/uno_testbed.ino` 22줄 `SUN_PIN[]` |
| GUI 지도의 일식 표시 | — | `pc_tools/p3_gui.py` 34줄 `ECL` (지금 0.50/0.35 → 테스트베드 131°/126°에 맞추기) |

### 2. 산불 LED 배치 → 다시 올릴 보드: **Zybo** (+ PC GUI)
| 무엇 | 파일 |
|---|---|
| 산불 위치 A/B/C 각도 (Zybo 기준, 0° = 패스 시작 AOS, 시간이 지날수록 커짐) | `zybo/sw/src/zapp.c` 851줄 `g_sat.site_deg[0] = 60; … 180; … 300;` |
| 위치별 위도·경도 (경보에 실리는 좌표) | `zybo/sw/src/zapp.c` 50~51줄 `s_site_lat[]`, `s_site_lon[]` |
| 각도 → A/B/C 고르기 | `zybo/sw/src/zapp.c` `nearest_site()` (201줄) |
| GUI 지도의 산불 위치 | `pc_tools/p3_gui.py` 33줄 `SITE_DEG` (Zybo 값과 같게) |
| 산불 LED 핀 | `uno_testbed/uno_testbed.ino` 23줄 `FIRE_PIN[]` (D9 A, D10 B, D11 C) |

각도 재는 법: 회전 중 LED A가 카메라 정면일 때 Zybo 콘솔 `cal A` → 출력된 deg를 위 851줄과 GUI 33줄에 적기. (테스트베드 각도와 Zybo 각도는 기준·방향이 다름: Zybo deg ≈ 테스트베드 AOS 각도(약 25.7°) − 테스트베드 각도)

### 3. 카메라 학습·인식 → 다시 올릴 보드: **Nucleo**(1차), **Zybo**(2차)

**작업 순서 전체는 [`docs/CAMERA_TRAINING.md`](docs/CAMERA_TRAINING.md)** (데이터 모으기 → 명령으로 값 맞추기 → 마지막에 한 번 빌드). 학습·값 맞추기는 PC + Nucleo USB만으로 되고, Zybo 빌드는 최종 값을 넣을 때 한 번입니다.
| 무엇 | 파일 | 바로 시험 |
|---|---|---|
| 빨강 판정 기준값 | `nucleo/src/cam.c` 15~16줄 `g_red_min = 150, g_red_margin = 60`, `g_red_pixels_min = 1` | Nucleo `thr <min> <margin> [pixels]` |
| 픽셀이 빨강인지 | `nucleo/src/cam.c` 230줄 부근 (판정식) | |
| 프레임 읽기·32×24 줄이기·빨간 점 찾기 | `nucleo/src/cam.c` `cam_read_frame()` (246줄) | |
| 2차 판단 (깜빡임·크기·프레임 수) | `zybo/sw/src/zapp.c` 37줄 `g_ana = {…}`, `analysis_task()` (503줄) | Zybo `ana <frames> <flicker> <area_min> <area_max> <window_ms>` |
| 학습용 사진 모으기 | `pc_tools/cam_tuner.py` (32×24 + 판정 CSV), `pc_tools/cam_dump.py` (160×120 원본 PNG, label별 폴더) | |

### 4. 사진 해상도 · 압축률 → 압축률만: **Zybo** / 해상도까지: **Nucleo + Zybo + 지상국 Uno** (+ PC)
| 무엇 | 파일 |
|---|---|
| JPEG 품질 (q = 10에서 시작, 너무 크면 낮춤) | `zybo/sw/src/zapp.c` `photo_jpeg_if_ready()` 700~702줄 `int q = 10` |
| JPEG 인코더 | `zybo/sw/src/zjpeg.c` |
| 원본 해상도 (160×120), 조각 크기, 최대 조각 수 | `common/p3_proto.h` 142~148줄 `P3_FULL_W/H`, `P3_FULL_CHUNK_DATA`, `P3_NACK_BYTES`(조각 192개까지) — 바꾸면 이 파일을 쓰는 보드 모두 다시 빌드 |
| 카메라 해상도 설정 | `nucleo/inc/board.h` 50줄 `CAM_QVGA_DEFAULT`, 원본 보내기 `nucleo/src/app_rtos.c` `send_full()` (137줄) |
| 지상국 조각 받기·재요청 | `uno_ground/uno_ground.ino` `case P3_T_PHOTO_INFO` (187줄)~NACK (206줄) |
| PC에서 JPEG 머리 다시 만들기·조립 | `pc_tools/p3_photo.py` `jpeg_header()` (42줄) |
| 사진을 언제 찍나 | `zybo/sw/src/zapp.c` 556줄 `full_req = 1` (산불 확정 뒤). 5초마다 자동 촬영은 `test/1212-auto-photo` 브랜치 |

### 5. 관제 GUI → 다시 올릴 보드: 없음 (PC). 새 값을 띄우려면 Zybo + 지상국 Uno
| 무엇 | 파일 |
|---|---|
| 화면 구성 (위 카드, 지도, 버튼) | `pc_tools/p3_gui.py` `_build_ops()` (159줄), 명령 버튼 180줄, `draw_map()` (183줄) |
| TM 받아서 표시 | `pc_tools/p3_gui.py` `on_tm()` (247줄), 36줄 `RE_TM` |
| TM에 새 값 넣기 (예: v1.3 조도) | ① `common/p3_proto.h` `P3_TM_*` 끝에 칸 추가 (109줄 `P3_TM_LIGHT` 참고) ② `zybo/sw/src/zapp.c` `tm_task()` (604줄) ③ `uno_ground/uno_ground.ino` TM 출력 (`" ldr="` 줄) ④ `p3_gui.py` `on_tm()` |

</details>
