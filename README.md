# Project 3 — FreeRTOS 큐브위성 산불 감시 테스트베드 (소프트웨어 1.0.0)

**처음이면 `docs/TEAM_GUIDE.pdf` (그림 안내서 8쪽) 또는 `docs/GUIDE_QUICK.pdf` (한 장) → 자세히는 `docs/GUIDE_DETAIL.pdf`.**

| 하고 싶은 것 | 볼 곳 |
|---|---|
| 보드에 올리기 | `prebuilt/` (Nucleo .bin, Uno .hex 3개, `upload_uno.bat`), `zybo/build.bat` → `zybo/run.bat` |
| 로그를 한 화면에 | `pc_tools/run_monitor.bat` |
| 에러 뜻 | `docs/ERROR_CODES.md` |
| 회로도 (v2) / 바뀐 점 | `docs/CIRCUIT_v2.pdf`, `docs/PIN_CHANGES.md` |
| AI에게 물어보기 | `docs/GUIDE_DETAIL.md` 9장 |

| 폴더 | 보드 |
|---|---|
| `zybo/` | Zybo Z7-20: Vivado 스크립트(`hw/`), PL watchdog(`hw/rtl/`), FreeRTOS 소스(`sw/src/`) |
| `nucleo/` | Nucleo-F103RB: 카메라 + FreeRTOS / super loop 비교 모드 |
| `uno_ground/` `uno_eps/` `uno_testbed/` | Arduino Uno 3대 (FreeRTOS) |
| `common/` | 모든 보드 공통 통신 규칙 (frame, CRC, 메시지 종류) |

검증 상태: Nucleo·Uno는 컴파일 완료(완성 파일 포함), PL watchdog은 시뮬레이션 통과, Zybo 소스는 문법 검사 통과 (Vivado/Vitis 실제 빌드는 `build.bat`으로 처음 실행). 실제 보드 동작은 가이드 4~6장 점검으로 확인합니다.
