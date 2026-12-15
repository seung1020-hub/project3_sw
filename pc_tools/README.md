# pc_tools — PC 프로그램 (Python 3, `pip install pyserial pillow`)

| 파일 | 하는 일 | 쓰는 법 |
|---|---|---|
| `p3_gui.py` / `run_gui.bat` | **지상국 관제 GUI**: 위성 모드·배터리·**조도센서**(v1.3)·산불·TM 카드, 궤도 지도(패스·일식·산불 위치), 이벤트 기록, 사진, 명령 버튼(SAFE 해제·강제 SAFE·사진 재요청·고장 주입·ping), FreeRTOS 모니터 탭 | `run_gui.bat COMx` (지상국 Uno 포트), 보드 없이 `--demo`. 받은 줄을 `logs/gui_날짜.log`에 자동 저장 (`P3_GUI_LOG=파일`로 위치 변경) |
| `p3_monitor.py` / `run_monitor.bat` | 연결된 모든 보드 로그를 한 창에 시간순, 에러 힌트, `logs/session_날짜.log`에 저장. 아래 창에 `tst run 100`, `COM6 ang`처럼 명령 | `run_monitor.bat COM10 COM11 …` |
| `p3_photo.py` | 지상국으로 내려온 사진 조각 조립 (RLE, JPEG 머리 다시 만들기) | GUI·모니터가 불러 씀 |
| `cam_dump.py` | 학습용 **160×120 원본 사진** 모으기 (Nucleo `dump`) → `dataset/<label>/` | `python cam_dump.py COMx fire_A` (Enter마다 1장) / `… no_fire 20 1.0` (자동 20장) |
| `cam_tuner.py` / `cam_tuner.bat` | Nucleo `stream on`으로 매 프레임 사진·빨강 판정 표시, 기록(PNG+CSV) → 카메라 기준값·학습 데이터 | `cam_tuner.bat COMx` (Nucleo 포트) |

- 사진은 `photos/`에 저장됩니다 (`gui_photo<id>_<시각>.jpg`).
- GUI에 새 값을 띄우려면 TM 칸을 늘려야 합니다: `common/p3_proto.h` `P3_TM_*` → Zybo `zapp.c` tm_task → 지상국 `uno_ground.ino` TM 출력 → `p3_gui.py` `on_tm` (v1.3 조도값이 예시).
