# prebuilt

빌드 없이 바로 보드에 올리는 파일입니다.

- `p3_nucleo.bin`: NUCLEO 드라이브에 끌어 놓기
- `uno_*.hex` + `upload_uno.bat`: Uno 3대 업로드
- `zybo/sd/BOOT.BIN` (v1.3): PC 없이 운용용 부팅 이미지 (fsbl + bit + elf). QSPI에 쓰거나(v1.3 운용) SD 카드에 복사. 방법은 `zybo/sd/README.md`
- `zybo/`: Zybo 빌드 결과 (bit, xsa, elf, ps7_init.tcl). `zybo\run.bat`이 `zybo/out`에 없으면 여기 파일을 씀. 올리는 데는 Vitis가 설치돼 있어야 함 (빌드는 안 해도 됨)
