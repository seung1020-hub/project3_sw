# tools

시험·확인용 단독 코드 (위성 시스템과 따로 씀)

- `motor_test/`: 회전판 모터 작동 확인 (테스트베드 Uno, 모터 1개). Arduino IDE로 `motor_test.ino`를 열어 업로드 → 시리얼 모니터 115200에서 `find`(최소 PWM 찾기), 속도 숫자, `kick`, `min`, `boost on` 등. 핀: D5 ENA, D7 IN1, **D8 IN2** (테스트베드 v1.3은 IN2 = **A1** — 이 시험 코드를 테스트베드 배선에 쓰려면 IN2 핀을 맞추기)
