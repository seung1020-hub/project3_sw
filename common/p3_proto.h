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
    P3_T_FIRE        = 0x10, /* Nucleo→Zybo: x, y, red_cnt, frame_no(2), photo_id    */
    P3_T_PHOTO_CHUNK = 0x11, /* Nucleo→Zybo, Zybo→지상국: photo_id, idx, data[24]   */
    P3_T_PHOTO_INFO  = 0x12, /* Nucleo→Zybo, Zybo→지상국: photo_id, w, h, chunks    */
    P3_T_MEAS        = 0x13, /* Nucleo→Zybo: 측정값 (super loop 비교)               */
    P3_T_ALERT       = 0x20, /* Zybo→지상국: site, lat_e4(4), lon_e4(4), photo_id    */
    P3_T_SAT_FAULT   = 0x21, /* Zybo→지상국: reason, detail                         */
    P3_T_BEACON      = 0x30, /* 지상국→Zybo: 패스 시작 (판이 포토인터럽터 가림)     */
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
    P3_CMD_CAM_PATTERN  = 6  /* Zybo→Nucleo: arg=1 컬러바 / 0 실제 영상         */
};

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
    P3_FAULT_MANUAL     = 4  /* 지상국 SAFE_ENTER 명령        */
};

/* ---------- 사진: 32x24, 픽셀당 1 B (RGB332) = 768 B = 24 B x 32 조각 ---------- */
#define P3_PHOTO_W        32
#define P3_PHOTO_H        24
#define P3_PHOTO_BYTES    (P3_PHOTO_W * P3_PHOTO_H)
#define P3_CHUNK_DATA     24
#define P3_PHOTO_CHUNKS   (P3_PHOTO_BYTES / P3_CHUNK_DATA)   /* 32 */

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
