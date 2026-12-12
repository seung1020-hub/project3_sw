# Zybo SD 카드 부팅 (PC 없이 켜자마자 실행)

`BOOT.BIN` = FSBL + 비트스트림 + 위성 앱 (v1.1, 12/12 빌드). JTAG(`run.bat`) 없이 전원만 넣으면 돕니다.

1. SD 카드를 **FAT32**로 포맷 (32 GB 이하 권장)
2. 이 폴더의 `BOOT.BIN`을 SD 카드 **맨 위(루트)**에 복사 (폴더 안에 넣으면 안 됨)
3. SD 카드를 Zybo에 꽂고, 부팅 점퍼 **JP5를 SD**로 (JTAG ↔ QSPI ↔ SD 중 SD)
4. 전원 선택 점퍼를 쓰는 전원에 맞게 (USB 단자로 받으면 USB, 배럴잭이면 WALL), 보조배터리는 포트당 2 A 이상
5. 전원을 켜면 초록 **DONE LED**가 켜지고(비트스트림 로드) 몇 초 뒤 위성 앱 시작
   - 확인: 지상국 GUI에 TM(위성 모드)이 오거나, Zybo USB를 PC에 꽂으면 시리얼 115200에 배너
6. 다시 PC에서 JTAG로 올릴 때는 JP5를 **JTAG**로 되돌림

다시 만들기: `zybo\make_sd.bat` (빌드했으면 `zybo\out`, 아니면 `prebuilt\zybo` 파일로 만듦 → `zybo\out\sd\BOOT.BIN`)
자동 촬영(5초마다 사진) 버전은 `test/1212-auto-photo` 브랜치의 같은 폴더에 있습니다.
