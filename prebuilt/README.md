# prebuilt

빌드 없이 바로 보드에 올리는 파일입니다.

- `p3_nucleo.bin`: NUCLEO 드라이브에 끌어 놓기
- `uno_*.hex` + `upload_uno.bat`: Uno 3대 업로드
- `zybo/BOOT.BIN` (v1.3): PC 없이 운용용 부팅 이미지 (fsbl + bit + elf). Zybo **JP5 = JTAG**로 두고 `program_flash -f BOOT.BIN -offset 0 -flash_type qspi-x4-single -fsbl fsbl.elf`로 QSPI에 쓴 뒤 **JP5 = QSPI**, 전원 껐다 켜기 (또는 SD 카드 맨 위에 복사하고 JP5 = SD)
- `zybo/`: Zybo 빌드 결과 (bit, xsa, elf, ps7_init.tcl). `zybo\run.bat`이 `zybo/out`에 없으면 여기 파일을 씀. 올리는 데는 Vitis가 설치돼 있어야 함 (빌드는 안 해도 됨)
