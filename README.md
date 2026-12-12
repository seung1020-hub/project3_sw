# Project 3 — FreeRTOS 큐브위성 산불 감시 테스트베드

> ## 🧪 시험 브랜치 `test/1212-auto-photo` — 기록용, v1.1에 합치지 않음
>
> **무엇**: Zybo **자동 촬영** 시험. 산불 감지와 상관없이 N초마다 Nucleo에 160x120 사진을 요청 → Zybo가 JPEG(약 590 B)로 압축 → 최신 1장만 남겨 **패스마다 1장** 지상국으로 내려보내 GUI에 띄움.
>
> **왜**: 객체 인식(AI) 전에 카메라 화질·무선 사진 전송을 먼저 확인하려고 (12/12 보드 시험).
>
> **기준 브랜치**: `fix/board-test-1211` (12/12 커밋 `978ba33`) + 자동 촬영. 바뀐 파일: `zybo/sw/src/zapp.c`, `zcli.c`, `zybo.h`, `prebuilt/zybo/p3_zybo.elf`
>
> **쓰는 법**: Zybo에 `prebuilt/zybo` 올리기(JTAG) 또는 **`prebuilt/zybo/sd/BOOT.BIN`을 SD 카드에 복사 + JP5 = SD**(PC 없이) → 켜면 5초마다 자동 촬영(`auto 0`으로 끄기) → 패스가 오면 GUI "현장 사진"에 표시
>
> **결과 (12/12 21:11)**: 5초마다 JPEG 580~593 B, 패스 시작 0.92 s 뒤 지상국 도착 (빠진 조각 0)
>
> **주의**: 원본 전송(약 4.8 s) 동안 Nucleo가 촬영을 멈춰서 켜 두면 산불 감지는 거의 쉼 → 산불 시연 때는 `auto 0`
>
> 지금 팀 코드는 **`v1.1`** 브랜치입니다 (아래 다운로드 링크).


## ⬇️ 전체 코드 받기

| 버전 | 다운로드 |
|---|---|
| **v1.1 (지금 버전)** | **[v1.1 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.1.zip)** |
| v1.0 (중간발표 이전 원본) | [v1.0 전체 받기 (zip)](https://github.com/seung1020-hub/project3_sw/archive/refs/heads/v1.0.zip) |

누르면 바로 zip이 받아집니다. (위 초록색 **Code** → **Download ZIP** 도 같음)

**처음이면 `docs/TEAM_GUIDE.pdf` (그림 안내서) 또는 `docs/GUIDE_QUICK.pdf` (한 장) → 자세히는 `docs/GUIDE_DETAIL.pdf`.**
버전별 변경은 `docs/CHANGELOG.md`, 설계는 `docs/Project3_SW_설계서_v2.pdf`, 시험 방법은 `docs/Project3_SW_버전별_실행가이드.pdf`.

## 폴더

| 폴더 | 내용 |
|---|---|
| `zybo/` | Zybo Z7-20 위성 두뇌(OBC): Vivado 스크립트(`hw/`), PL watchdog(`hw/rtl/`), FreeRTOS 소스(`sw/src/`) |
| `nucleo/` | Nucleo-F103RB 탑재체: 카메라 촬영·산불 감지, FreeRTOS / Polled loop 비교 모드 |
| `uno_eps/` | 위성 전력(EPS) Uno: 조도센서·가상 배터리·전력 토큰 |
| `uno_ground/` | 지상국 Uno: 패스 감지·무선 수신·명령 송신 |
| `uno_testbed/` | 무대 Uno (시스템 밖): 회전판 모터·산불 LED |
| `common/` | 모든 보드 공통 통신 규칙 (프레임, CRC, 메시지 종류) |
| `pc_tools/` | PC 로그 모니터, 지상국 GUI, 카메라 튜닝 툴 |
| `prebuilt/` | 바로 올리는 완성 파일 (Nucleo .bin, Uno .hex, Zybo bit·elf) |
| `tools/` | 시험용 단독 코드 (회전판 모터 작동 확인) |
| `docs/` | 가이드, 설계서, CHANGELOG |

## 자주 찾는 것

| 하고 싶은 것 | 볼 곳 |
|---|---|
| 보드에 올리기 | `prebuilt/` (Nucleo .bin, Uno .hex 3개, `upload_uno.bat`), `zybo/build.bat` → `zybo/run.bat` |
| 로그를 한 화면에 | `pc_tools/run_monitor.bat` |
| 에러 뜻 | `docs/ERROR_CODES.md` |
| 회로도 (v2) / 바뀐 점 | `docs/CIRCUIT_v2.pdf`, `docs/PIN_CHANGES.md` |
| 문제 알리기·코드 올리기 | GitHub 이슈·PR (`docs/GUIDE_DETAIL.md` 11장) |
| AI에게 물어보기 | `docs/GUIDE_DETAIL.md` 9장 |

검증 상태(v1.0): Nucleo·Uno는 컴파일 완료(완성 파일 포함), PL watchdog은 시뮬레이션 통과, Zybo 소스는 문법 검사 통과 (Vivado/Vitis 실제 빌드는 `build.bat`으로 처음 실행). 실제 보드 동작은 가이드 4~6장 점검으로 확인합니다.
