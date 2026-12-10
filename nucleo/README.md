# nucleo

Nucleo-F103RB 탑재체 코드입니다. OV7670 카메라로 촬영해 32×24로 줄이고 빨간 점을 찾습니다.

- `src/app_rtos.c`: FreeRTOS 버전 / `src/app_superloop.c`: 비교용 Polled loop 버전 (B1 버튼 누른 채 리셋)
- `src/cam.c`: 카메라, 빨간 점 판단 기준값
- `Makefile`: 빌드 (`prebuilt/p3_nucleo.bin` 생성)
