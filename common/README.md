# common — 공통 통신 규칙

모든 보드가 같이 쓰는 프레임 형식입니다. **수정은 여기서만** 하고, `uno_ground/`, `uno_eps/`, `zybo/sw/src/`의 `p3_proto.*`는 복사본입니다 (Zybo는 `build.bat`이 복사, Uno 폴더는 직접 복사).

- `p3_proto.h`: 프레임 형식, 메시지 종류(TYPE), 명령(CMD), 모드, 타이밍, 사진 크기(`P3_FULL_W/H`, 조각 `P3_CHUNK_DATA`), TM 칸(`P3_TM_*`)
- `p3_proto.c`: CRC-8, 프레임 만들기·해석

| 링크 | 속도 |
|---|---|
| Zybo ↔ Nucleo | 115200 |
| Zybo ↔ EPS | 9600 |
| Zybo ↔ 지상국 (HC-12) | 9600 |

v1.3: TM 23 B (`P3_TM_LIGHT` = EPS 조도/4 추가). 옛 지상국은 22 B까지만 읽어 섞여도 동작합니다.
여기를 바꾸면 그 상수를 쓰는 **모든 보드를 다시 올려야** 합니다.
