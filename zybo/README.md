# zybo

Zybo Z7-20 위성 두뇌(OBC) 코드입니다.

- `hw/`: Vivado 블록 디자인 스크립트, 핀 배치(XDC), `rtl/` PL watchdog Verilog
- `sw/src/`: FreeRTOS 소스 (`zapp.c` 임무 로직, `zhw.c` 하드웨어, `zcli.c` 명령)
- `build.bat` (처음 1번 빌드) → `run.bat` (보드에 올리고 실행)
