/*
 * p3_proto.h  —  Project 3 공통 통신 규칙 (모든 보드가 같은 파일 사용)
 *
 *  Zybo, Nucleo, Uno(EPS/지상국) 모두 이 파일을 그대로 씁니다.
 *  (Uno는 빌드 스크립트가 sketch 폴더로 복사합니다. 수정은 common/ 에서만!)
 *
 *  Frame (최대 32 B, HC-12 한 번에 전송 가능한 크기)
 *  +------+------+-----+-----+-----------------+------+
 *  | 0xAA | TYPE | SEQ | LEN | PAYLOAD (0..26) | CRC8 |
 *  +------+------+-----+-----+-----------------+------+
 *   CRC8 = 다항식 0x07, 초기값 0x00, TYPE..PAYLOAD 끝까지 계산
 *
 *  규칙
 *   - ACK가 필요한 메시지(P3_NEEDS_ACK)는 300 ms 안에 ACK가 없으면 재전송, 최대 3회
 *   - 같은 SEQ를 다시 받으면 "실행하지 않고" ACK만 다시 보냄 (중복 방지)
 *   - 경보(ALERT)는 half-duplex 충돌 대비로 재전송 전 랜덤 대기(backoff)
 */
#ifndef P3_PROTO_H
#define P3_PROTO_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P3_START        0xAA
#define P3_MAX_PAYLOAD  26
#define P3_MAX_FRAME    (P3_MAX_PAYLOAD + 5)   /* 31 B */

/* ---------- 보드 ID (로그 태그와 HEARTBEAT에 사용) ---------- */
enum {
    P3_BOARD_ZYBO    = 1,
    P3_BOARD_NUCLEO  = 2,
    P3_BOARD_EPS     = 3,   /* 위성 전력 Uno */
    P3_BOARD_GROUND  = 4,   /* 지상국 Uno */
    P3_BOARD_TESTBED = 5    /* 테스트베드 Uno (통신 없음) */
};

/* ---------- 메시지 TYPE ---------- */
enum {
    P3_T_HEARTBEAT   = 0x01, /* 모든 보드: board, mode, uptime_s(2), flags          */
    P3_T_FIRE        = 0x10, /* Nucleo→Zybo: 산불 후보(1차). x, y, red_cnt, frame_no(2), photo_id */
    P3_T_PHOTO_CHUNK = 0x11, /* Nucleo→Zybo, Zybo→지상국: photo_id, idx, data[24]   */
    P3_T_PHOTO_INFO  = 0x12, /* Nucleo→Zybo, Zybo→지상국: photo_id, w, h, chunks [, codec, bytes(2)] */
    P3_T_MEAS        = 0x13, /* Nucleo→Zybo: 측정값 (super loop 비교)               */
    P3_T_CAND        = 0x14, /* Nucleo→Zybo: 빨간 점이 보이는 프레임마다 (2차 판단 재료)
                                x, y, red_cnt(2), red_sum(2), red_max, frame_no(2) = 9 B */
    P3_T_FULL_CHUNK  = 0x15, /* Nucleo→Zybo: 160x120 RGB565 원본. photo_id, idx(2), data[23] (12/12) */
    P3_T_PHOTO_END   = 0x16, /* Zybo→지상국: photo_id. 조각을 연달아 다 보냈음 → 지상국이 NACK으로 답 */
    P3_T_PHOTO_NACK  = 0x17, /* 지상국→Zybo: photo_id, 빠진 조각 bitmap[24] (bit i = 조각 i 없음) */
    P3_T_ALERT       = 0x20, /* Zybo→지상국: site, lat_e4(4), lon_e4(4), photo_id    */
    P3_T_SAT_FAULT   = 0x21, /* Zybo→지상국: reason, detail                         */
    P3_T_TM          = 0x22, /* Zybo→지상국: 1초마다 상태 보고 (아래 P3_TM_* 위치)   */
    P3_T_BEACON      = 0x30, /* 지상국→Zybo: 패스 시작 (판이 포토인터럽터 가림)
                                [lap_ms(4), pass_ms(2)]  0 = 아직 모름 (첫 바퀴)    */
    P3_T_LOS         = 0x31, /* 지상국→Zybo: 패스 끝                                */
    P3_T_CMD         = 0x32, /* 지상국/Zybo/PC → 대상: cmd, arg                     */
    P3_T_POWER       = 0x40, /* EPS→Zybo: light(2), batt_pct, tokens, eclipse       */
    P3_T_MODE        = 0x41, /* Zybo→EPS/Nucleo: 위성 모드 알림                      */
    P3_T_PING        = 0x50, /* 왕복 지연 측정: t_ms(4)                             */
    P3_T_PONG        = 0x51, /* PING 응답: t_ms(4) 그대로 되돌림                     */
    P3_T_ACK         = 0x7F  /* acked_type, acked_seq                               */
};

/* ---------- CMD 코드 ---------- */
enum {
    P3_CMD_SAFE_CLEAR   = 1, /* 지상국 버튼1: SAFE 해제 (watchdog clear 포함)  */
    P3_CMD_SAFE_ENTER   = 2, /* 지상국 버튼2: 강제 SAFE                        */
    P3_CMD_DOWNLINK_REQ = 3, /* 지상국 버튼3: 저장된 사진 다시 보내기          */
    P3_CMD_CAPTURE_NOW  = 4, /* Zybo→Nucleo: 즉시 촬영 후 사진 전송            */
    P3_CMD_TEST_FIRE    = 5, /* Zybo→Nucleo: 가짜 산불 감지 (점검용)           */
    P3_CMD_CAM_PATTERN  = 6, /* Zybo→Nucleo: arg=1 컬러바 / 0 실제 영상         */
    P3_CMD_FAULT_INJECT = 7, /* 지상국→Zybo: arg=고장 종류 (1 = Alert task 무한 루프) */
    P3_CMD_FEATURE_SET  = 8, /* 지상국→Zybo: arg=P3_FEAT_* 비트 (효과 비교용 켬/끔) */
    P3_CMD_FULL_PHOTO   = 9  /* Zybo→Nucleo: arg=photo_id. 다음 프레임을 160x120 원본으로 보냄 (12/12) */
};

/* ---------- 효과 비교용 기능 비트 (P3_CMD_FEATURE_SET, TM features) ---------- */
enum {
    P3_FEAT_ALERT_FRONT = 0x01, /* 경보 Queue SendToFront          (끔 = SendToBack) */
    P3_FEAT_MUTEX       = 0x02, /* 무선 공유 Mutex                 (끔 = Binary semaphore) */
    P3_FEAT_COUNT_SEM   = 0x04, /* 사진 칸 Counting semaphore      (끔 = 보호 없는 정수) */
    P3_FEAT_PL_WDT      = 0x08, /* PL watchdog으로 SAFE            (끔 = heartbeat만) */
    P3_FEAT_SUSPEND     = 0x10, /* SAFE에서 vTaskSuspend·PrioritySet (끔 = 모드 플래그만) */
    P3_FEAT_ALL         = 0x1F
};

/* ---------- TM payload 위치 (P3_T_TM, 22 B) ---------- */
enum {
    P3_TM_MODE = 0,        /* 위성 모드                                  */
    P3_TM_BATT,            /* 배터리 %                                   */
    P3_TM_FLAGS,           /* bit0 일식, bit1 패스 중, bit2 Nucleo 연결, bit3 EPS 연결 */
    P3_TM_SLOTS,           /* 사진 저장 칸 사용 수                        */
    P3_TM_FAULT,           /* 마지막 고장 원인 (0 = 없음)                 */
    P3_TM_FAULT_DETAIL,    /* 고장 상세 (멈춘 task 번호 등)               */
    P3_TM_LAST_CMD,        /* 마지막 명령 코드                            */
    P3_TM_LAST_CMD_SEQ,    /* 그 명령의 SEQ                              */
    P3_TM_LAST_CMD_RES,    /* 0 성공, 1 실패, 2 무시 (SAFE 중 등)         */
    P3_TM_FIRE_COUNT,      /* 확정 산불 수                               */
    P3_TM_RETRY,           /* 2 B: 무선 재전송 누적                       */
    P3_TM_CRC_ERR = P3_TM_RETRY + 2,   /* 2 B: 무선 CRC 오류 누적          */
    P3_TM_UPTIME  = P3_TM_CRC_ERR + 2, /* 2 B: 가동 시간 s                 */
    P3_TM_ORBIT   = P3_TM_UPTIME + 2,  /* 2 B: 현재 경도각 deg            */
    P3_TM_ALERT_MAX = P3_TM_ORBIT + 2, /* 2 B: 경보 최대 지연 ms          */
    P3_TM_FEATURES = P3_TM_ALERT_MAX + 2, /* P3_FEAT_* 비트               */
    P3_TM_PHOTO_NEXT,      /* 이어 보낼 사진 조각 번호 (0 = 처음부터)     */
    P3_TM_LIGHT,           /* EPS 조도센서 값 / 4 (0~255, ×4 = analogRead 값). 12/15 추가 */
    P3_TM_LEN              /* = 23                                       */
};

/* PHOTO_INFO codec */
enum { P3_CODEC_RAW = 0, P3_CODEC_RLE = 1,
       P3_CODEC_JPEG = 2 };  /* 12/12: JPEG 본문만 (머리는 표준 표로 PC가 다시 붙임). PHOTO_INFO [7] = 품질 */

/* ---------- 위성 모드 ---------- */
enum {
    P3_MODE_BOOT    = 0,
    P3_MODE_NOMINAL = 1, /* 평상: 촬영·감시               */
    P3_MODE_LOWPWR  = 2, /* 저전력(일식, 배터리 부족)     */
    P3_MODE_SAFE    = 3  /* 고장: 최소 기능만, 명령 대기  */
};

/* ---------- SAT_FAULT 원인 ---------- */
enum {
    P3_FAULT_WDT        = 1, /* PL watchdog 만료 (task 멈춤)  */
    P3_FAULT_NUC_HB     = 2, /* Nucleo heartbeat 3회 누락     */
    P3_FAULT_EPS_HB     = 3, /* EPS heartbeat 3회 누락        */
    P3_FAULT_MANUAL     = 4, /* 지상국 SAFE_ENTER 명령        */
    P3_FAULT_TASK_WDT   = 5  /* task별 watchdog 만료, detail = task 번호 */
};

/* ---------- 사진: 32x24, 픽셀당 1 B (RGB332) = 768 B = 24 B x 32 조각 ---------- */
#define P3_PHOTO_W        32
#define P3_PHOTO_H        24
#define P3_PHOTO_BYTES    (P3_PHOTO_W * P3_PHOTO_H)
#define P3_CHUNK_DATA     24
#define P3_PHOTO_CHUNKS   (P3_PHOTO_BYTES / P3_CHUNK_DATA)   /* 32 */

/* ---------- 고화질 사진 (12/12): Nucleo→Zybo 160x120 RGB565, Zybo가 JPEG로 압축해 지상국으로 ---------- */
#define P3_FULL_W          160
#define P3_FULL_H          120
#define P3_FULL_BYTES      (P3_FULL_W * P3_FULL_H * 2)                         /* 38400 */
#define P3_FULL_CHUNK_DATA 23
#define P3_FULL_CHUNKS     ((P3_FULL_BYTES + P3_FULL_CHUNK_DATA - 1) / P3_FULL_CHUNK_DATA)   /* 1670 */
#define P3_NACK_BYTES      24                                                  /* bitmap → 조각 최대 192개 */
#define P3_DL_MAX_CHUNKS   (P3_NACK_BYTES * 8)                                 /* 192 */
#define P3_DL_MAX_BYTES    (P3_DL_MAX_CHUNKS * P3_CHUNK_DATA)                  /* 4608 */

/* ---------- 타이밍 ---------- */
#define P3_HB_PERIOD_MS     100
#define P3_HB_MISS_LIMIT    3
#define P3_ACK_TIMEOUT_MS   300
#define P3_MAX_RETRY        3

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint8_t len;
    uint8_t payload[P3_MAX_PAYLOAD];
} p3_frame_t;

/* 수신 파서 (바이트를 하나씩 넣으면 frame이 완성될 때 1 반환) */
typedef struct {
    uint8_t  state;
    uint8_t  idx;
    uint8_t  crc;
    p3_frame_t f;
    /* 통계 (디버깅용) */
    uint16_t ok_count;
    uint16_t crc_err;
    uint16_t len_err;
    uint16_t sync_skip;   /* START 전에 버려진 바이트 수 */
} p3_parser_t;

uint8_t p3_crc8(const uint8_t *d, size_t n);
uint8_t p3_crc8_step(uint8_t crc, uint8_t b);

/* frame → 바이트열. 반환값 = 바이트 수 (out은 최소 P3_MAX_FRAME) */
size_t  p3_encode(uint8_t *out, uint8_t type, uint8_t seq, const uint8_t *payload, uint8_t len);

void    p3_parser_init(p3_parser_t *p);
/* 1 = frame 완성 (p->f 사용 가능), 0 = 아직, -1 = 오류(CRC/LEN, 통계 증가) */
int     p3_parser_feed(p3_parser_t *p, uint8_t b);

/* 메시지 이름 (로그용) */
const char *p3_type_name(uint8_t type);
const char *p3_mode_name(uint8_t mode);

/* ACK가 필요한 메시지인지 */
int     p3_needs_ack(uint8_t type);

/* little-endian 헬퍼 */
static inline void     p3_put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void     p3_put_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint16_t p3_get_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static inline uint32_t p3_get_u32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

#ifdef __cplusplus
}
#endif
#endif /* P3_PROTO_H */
