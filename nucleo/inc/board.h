/*
 * board.h — Nucleo-F103RB 핀 배치와 공통 선언
 * 핀을 바꿔야 하면 이 파일만 고치면 됩니다. (회로도: Project3_회로도 / docs)
 *
 *  카메라 OV7670 + AL422B FIFO
 *   D0~D7  : PC0 ~ PC7  (입력, 한 번에 8비트 읽기)
 *   VSYNC  : PA0        (EXTI0, 양쪽 에지)
 *   HREF   : PB8        (EXTI8, 줄 수 세기 → 한 프레임이 120줄 다 들어왔는지 검증)
 *   WRST   : PB12       (FIFO 쓰기 포인터 리셋, active low)
 *   WEN(WR): PA4        (FIFO 쓰기 허용, active high)
 *   RCLK   : PB13       (FIFO 읽기 클럭)
 *   RRST   : PB14       (FIFO 읽기 포인터 리셋, active low)
 *   OE     : PB15       (FIFO 출력 허용, active low)
 *   SIOC   : PB10       (SCCB 클럭, 소프트웨어 구현, 4.7k 풀업)
 *   SIOD   : PB11       (SCCB 데이터, 소프트웨어 구현, 4.7k 풀업)
 *   RST    : 3V3에 연결 / PWDN : GND에 연결 / STR : 연결 안 함
 *
 *  Zybo 링크  USART1 PA9(TX) → Zybo JD2,  PA10(RX) ← Zybo JD1, 115200 8N1
 *  디버그 콘솔 USART2 PA2/PA3 = ST-LINK 가상 COM 포트(USB), 115200 8N1
 *  사용자 LED LD2 = PA5,  사용자 버튼 B1 = PC13 (리셋할 때 누르고 있으면 super loop 모드)
 */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
#include "stm32f1xx.h"
#include "p3_proto.h"

#define FW_VERSION  "1.1.0-dev"

/* ---------- 카메라 핀 ---------- */
#define CAM_DATA_PORT  GPIOC          /* PC0..PC7 */
#define WRST_PORT GPIOB
#define WRST_PIN  12
#define WEN_PORT  GPIOA
#define WEN_PIN   4
#define RCLK_PORT GPIOB
#define RCLK_PIN  13
#define RRST_PORT GPIOB
#define RRST_PIN  14
#define OE_PORT   GPIOB
#define OE_PIN    15
#define SIOC_PORT GPIOB
#define SIOC_PIN  10
#define SIOD_PORT GPIOB
#define SIOD_PIN  11
#define VSYNC_PORT GPIOA
#define VSYNC_PIN  0
#define HREF_PORT  GPIOB
#define HREF_PIN   8
#define CAM_QVGA_DEFAULT 0        /* 0 = 160x120 (컬러바 완벽, 7.5 fps), 1 = 320x240 (오른쪽 끝 1~2칸 어긋남, 3 fps). 'cam qvga|qqvga'로 바꿈 */

#define PIN_HI(port, pin)  ((port)->BSRR = (1u << (pin)))
#define PIN_LO(port, pin)  ((port)->BRR  = (1u << (pin)))
#define PIN_RD(port, pin)  (((port)->IDR >> (pin)) & 1u)

#define LED_PORT GPIOA
#define LED_PIN  5
#define BTN_PORT GPIOC
#define BTN_PIN  13

/* ---------- 동작 모드 ---------- */
typedef enum { RUN_RTOS = 0, RUN_SUPERLOOP = 1 } run_mode_t;
extern run_mode_t g_run_mode;

/* ---------- hw.c ---------- */
void     hw_init(void);
uint32_t millis(void);
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);
void     led_set(int on);
int      btn_pressed(void);

/* 콘솔 (USART2) */
void     con_putc(char c);
void     con_write(const char *s, uint32_t n);
int      con_getc(void);          /* -1 = 없음 */

/* Zybo 링크 (USART1) */
void     link_hw_write(const uint8_t *d, uint32_t n);
int      link_hw_getc(void);      /* -1 = 없음 (super loop 모드 전용 링버퍼) */
extern volatile uint32_t g_link_rx_bytes;
extern volatile uint32_t g_link_rx_overflow;
extern volatile uint32_t g_link_last_rx_ms;   /* 마지막 바이트 도착 시각 (지연 측정용) */
void     link_hw_set_rtos(void *stream_buffer);  /* RTOS 모드: ISR이 stream buffer로 보냄 */

/* VSYNC (EXTI0) */
extern volatile uint32_t g_vsync_count;
void     vsync_irq_enable(int en);
void     vsync_set_callback(void (*cb)(void));   /* VSYNC 상승마다 (측정용) */
void     cam_set_done_callback(void (*cb)(void)); /* 프레임이 FIFO에 다 들어오면 (ISR에서) */

/* ---------- log.c ---------- */
enum { LOG_ERR = 0, LOG_WRN = 1, LOG_INF = 2, LOG_DBG = 3 };
extern int g_log_level;
void log_init(void);
void log_lock(void);
void log_unlock(void);
void p3_logf(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void con_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOGE(...) p3_logf(LOG_ERR, __VA_ARGS__)
#define LOGW(...) p3_logf(LOG_WRN, __VA_ARGS__)
#define LOGI(...) p3_logf(LOG_INF, __VA_ARGS__)
#define LOGD(...) p3_logf(LOG_DBG, __VA_ARGS__)

/* ---------- cam.c ---------- */
typedef struct {
    int      ok;            /* SCCB로 카메라 확인됨 */
    int      sim;           /* 1 = 카메라 없이 가짜 영상 */
    int      colorbar;      /* 1 = 카메라 내장 컬러바 */
    uint8_t  pid, ver;      /* 0x76, 0x73 이면 정상 OV7670 */
    uint32_t frames_ok, frames_bad, timeouts;
    uint32_t rejected;      /* 줄 수가 120이 아니라 버린 프레임 (VSYNC 잡음 등) */
    uint32_t last_lines;    /* 마지막으로 센 HREF 줄 수 */
    uint16_t src_w, src_h;  /* 카메라 해상도 (320x240 또는 160x120) */
    uint32_t last_read_ms;  /* FIFO 읽는 데 걸린 시간 */
} cam_state_t;
extern cam_state_t g_cam;

int  cam_init(void);                           /* 0 = 성공 */
int  sccb_write(uint8_t reg, uint8_t val);     /* 0 = ACK */
int  sccb_read(uint8_t reg, uint8_t *val);
void cam_set_colorbar(int on);
int  cam_set_exposure(uint8_t e);   /* 0 = 자동, 1~255 = 고정 (12/16) */
extern uint8_t g_cam_exp;
int  cam_set_profile(int qvga);               /* 1 = 320x240, 0 = 160x120. 0 = 성공 */
void cam_full_begin(void);                    /* FIFO 처음부터 다시 읽기 (같은 프레임, 캡처 멈춘 동안) */
void cam_full_read(uint8_t *buf, uint32_t n); /* FIFO에서 n 바이트 (RGB565 [상위, 하위] 순서 그대로) */
extern volatile uint8_t g_full_req, g_full_id;
/* 캡처 상태 기계 (VSYNC 때 호출) */
void cam_arm(void);           /* 다음 프레임 잡기 시작 */
int  cam_capture_done(void);
int  cam_vsync_isr(int level);  /* VSYNC 에지마다 (level = 지금 핀 값). 1 = 한 프레임 다 씀 */
int  cam_debug_state(uint16_t *lines);   /* 0 IDLE 1 ARMED 2 RESET 3 WRITING 4 GUARD_WAIT 5 GUARD 6 DONE */
int  cam_href_isr(int level);   /* HREF 에지마다. 1 = 한 프레임 다 씀 */
/* FIFO에서 한 프레임 읽어 32x24 RGB332 + 빨강 분석. 0 = 성공 */
typedef struct {
    uint8_t  img[P3_PHOTO_BYTES];
    uint16_t red_cnt;
    uint8_t  cx, cy;          /* 빨간 영역 중심 (0..31, 0..23) */
    uint32_t red_sum;         /* 빨간 샘플들의 R 값 합 (밝기, 2차 판단 재료) */
    uint8_t  red_max;         /* 빨간 샘플 중 가장 밝은 R 값 */
} frame_result_t;
int  cam_read_frame(frame_result_t *r);
void cam_sim_frame(frame_result_t *r, uint32_t t);
extern uint8_t g_red_min, g_red_margin;   /* 빨강 판정 기준 (thr 명령으로 변경) */
extern uint16_t g_red_pixels_min;         /* 산불로 보는 최소 빨간 픽셀 수 */

/* ---------- link.c (Zybo와 frame 송수신) ---------- */
void link_init(void);
int  link_send(uint8_t type, const uint8_t *payload, uint8_t len);  /* 반환 seq */
void link_send_ack(uint8_t type, uint8_t seq);
extern p3_parser_t g_link_parser;
extern uint32_t g_link_tx_frames;

/* ---------- app ---------- */
void app_rtos_start(void);       /* 돌아오지 않음 */
void app_superloop_run(void);    /* 돌아오지 않음 */
void app_handle_frame(const p3_frame_t *f, uint32_t rx_ms);  /* 공통 명령 처리 */
void app_print_status(void);
void cli_feed(int c);            /* 콘솔 한 글자 */
void photo_print_ascii(const uint8_t *img);
void photo_print_hex(uint8_t id, const uint8_t *img);

/* 측정 (super loop vs FreeRTOS) */
typedef struct {
    uint32_t vsync_seen;     /* 캡처 로직이 실제로 본 VSYNC */
    uint32_t vsync_missed;   /* 놓친 VSYNC (super loop에서 주로 발생) */
    uint32_t cmd_count;
    uint32_t cmd_lat_max;    /* 명령 바이트 도착 → 처리까지 ms */
    uint32_t cmd_lat_sum;
} meas_t;
extern meas_t g_meas;
extern uint8_t g_sat_mode;   /* Zybo가 알려준 위성 모드 */
#endif
