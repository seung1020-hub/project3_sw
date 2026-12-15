# Project 3 — FreeRTOS 큐브위성 산불 감시 테스트베드

## ⬇️ 전체 코드 받기

| 버전 | 다운로드 |
|---|---|
| **v1.3 (지금 버전, 12/15)** | **[v1.3 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.3.zip)** |
| v1.1 (12/12) | [v1.1 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.1.zip) |
| v1.0 (중간발표 이전 원본) | [v1.0 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.0.zip) |

누르면 바로 zip이 받아집니다. (위 초록색 **Code** → **Download ZIP** 도 같음. 왼쪽 위 브랜치가 보고 있는 버전)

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

## 인수인계: 작업별로 다시 올려야 하는 보드

| 작업 | 다시 올릴 보드 |
|---|---|
| 태양 LED 배치·조도 기준 | 없음 (EPS `thr`, 테스트베드 `ecl A L`) — 기본값을 바꾸려면 EPS Uno |
| 산불 LED 배치 | Zybo (산불 위치 각도 기본 60/180/300°, `cal A`는 재부팅하면 사라짐) |
| 카메라 학습·인식 | Nucleo(1차 판단), Zybo(2차 판단) |
| 사진 압축률 | Zybo / 해상도까지: Nucleo + Zybo + 지상국 Uno (+ PC) |
| 관제 GUI | 없음 (PC). 새 값 표시 → TM 칸 추가 → Zybo + 지상국 Uno |

Zybo를 바꾸면 **BOOT.BIN을 다시 만들어 QSPI에 다시 써야** 배터리 운용에 반영됩니다.
