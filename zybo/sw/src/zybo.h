/*
 * zybo.h — Zybo Z7-20 위성 OBC(두뇌) 공통 선언
 *
 *  PL 주변장치 (build_hw.tcl 에서 만든 것)
 *   uart_hc12 : HC-12 무선 (JE1 TX, JE2 RX), 9600   IRQ_F2P[0] = 61
 *   uart_nuc  : Nucleo    (JD1 TX, JD2 RX), 115200  IRQ_F2P[1] = 62
 *   uart_eps  : EPS Uno   (JD3 TX, JD4 RX), 9600    IRQ_F2P[2] = 63
 *   gpio_io   : ch1 입력 [3:0]=BTN0..3 [7:4]=SW0..3 / ch2 출력 [2:0]=LD0..2 [5:3]=LD5 RGB [8:6]=LD6 RGB [9]=HC-12 SET
 *   gpio_wdt  : ch1 출력 [0]=kick(토글) [1]=clear [9:2]=task별 kick / ch2 입력 [0]=expired [8:1]=task별 expired
 *   pl_watchdog : 0.5 s 안에 kick 없으면 LD3 켜짐 + IRQ_F2P[3] = 64, task별 채널은 어느 task가 멈췄는지 기록
 *   gpio_trace : ch1 출력 [3:0]=실행 중 task 번호 [8:4]=읽을 항목 [9]=clear / ch2 입력 32 bit (pl_trace)
 *  콘솔 : PS UART1 (USB PROG/UART 포트), 115200
 */
#ifndef ZYBO_H
#define ZYBO_H
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "event_groups.h"
#include "stream_buffer.h"
#include "message_buffer.h"
#include "timers.h"
#include "xparameters.h"
#include "p3_proto.h"

#define ZFW_VERSION "1.1.0-dev"

/* ---------- 주소 (xparameters.h 에서 자동) ---------- */
#ifndef XPAR_UART_HC12_BASEADDR
#error "XPAR_UART_HC12_BASEADDR missing: the XSA was not made by build_hw.tcl (IP names must be uart_hc12, uart_nuc, uart_eps, gpio_io, gpio_wdt) -> docs E-ZYB-XPAR"
#endif
#define UART_HC12_BASE  XPAR_UART_HC12_BASEADDR
#define UART_NUC_BASE   XPAR_UART_NUC_BASEADDR
#define UART_EPS_BASE   XPAR_UART_EPS_BASEADDR
#define GPIO_IO_BASE    XPAR_GPIO_IO_BASEADDR
#define GPIO_WDT_BASE   XPAR_GPIO_WDT_BASEADDR
#ifdef XPAR_GPIO_TRACE_BASEADDR
#define GPIO_TRACE_BASE XPAR_GPIO_TRACE_BASEADDR
#else
#define GPIO_TRACE_BASE 0          /* v1.0 비트스트림: trace 없음 */
#endif

/* ---------- task 번호 (trace hook·PL task별 watchdog 채널) ----------
 *  1~8 은 PL task별 watchdog 채널 0~7 과 같음 (채널 = 번호 - 1) */
enum {
    TN_RADIO = 1, TN_NUC, TN_EPS, TN_ALERT, TN_DOWN, TN_CLI, TN_ANA, TN_TC,   /* watchdog 채널 있음 */
    TN_SUP = 9, TN_TM, TN_TIMER, TN_IDLE, TN_TEST1, TN_TEST2, TN_TEST3
};

/* IRQ_F2P[n] = 61 + n (xlconcat 순서) */
#define IRQ_HC12  61
#define IRQ_NUC   62
#define IRQ_EPS   63
#define IRQ_WDT   64

/* ---------- 링크 ---------- */
typedef enum { LINK_HC12 = 0, LINK_NUC = 1, LINK_EPS = 2, LINK_COUNT } link_id_t;
typedef struct {
    const char *name;
    uint32_t base;
    uint32_t irq;
    StreamBufferHandle_t rx_sb;   /* ISR → task (stream buffer) */
    SemaphoreHandle_t    tx_mutex;/* 여러 task가 한 UART에 보낼 때 */
    p3_parser_t parser;
    uint8_t  seq;
    uint32_t rx_bytes, rx_overrun, tx_frames, rx_frames;
    uint32_t last_rx_tick;
} link_t;
extern link_t g_link[LINK_COUNT];

void    link_hw_init(void);                    /* 인터럽트 설치 (스케줄러 시작 후) */
uint8_t link_send(link_id_t id, uint8_t type, const uint8_t *p, uint8_t len);           /* 반환 seq */
void    link_send_seq(link_id_t id, uint8_t type, uint8_t seq, const uint8_t *p, uint8_t len);
void    link_send_ack(link_id_t id, uint8_t type, uint8_t seq);
void    uartlite_isr_write(uint32_t base, const uint8_t *d, uint32_t n);   /* ISR에서 즉시 쓰기 (FIFO 16B) */

/* 무선(HC-12) 신뢰 전송: ACK 받을 때까지 재전송. 1 = 성공 */
void    radio_init(void);
int     radio_send_reliable(uint8_t type, const uint8_t *p, uint8_t len, int backoff);
void    radio_send_plain(uint8_t type, const uint8_t *p, uint8_t len);   /* ACK 없음, 무선 transaction 사이에 끼워 보냄 (TM) */
void    radio_on_ack(uint8_t type, uint8_t seq);
void    radio_lock_test(int take);     /* 효과 비교 시험용: 무선 잠금(Mutex 또는 Binary semaphore) 잡기/놓기 */
void    hc12_set_pin(int level);

/* ---------- GPIO ---------- */
uint32_t gpio_buttons(void);     /* bit0..3 = BTN0..3 */
uint32_t gpio_switches(void);    /* bit0..3 = SW0..3 */
void     gpio_led(int idx, int on);          /* LD0..LD2 */
void     gpio_rgb(int which, int r, int g, int b);   /* which 5 = LD5, 6 = LD6 */
void     wdt_kick(void);
void     wdt_task_kick(int taskno);       /* task별 채널 kick (TN_RADIO..TN_TC) */
void     wdt_clear(void);
int      wdt_expired(void);
uint32_t wdt_task_expired(void);          /* bit i = task 번호 i+1 채널 만료 */
void     wdt_irq_init(void);

/* ---------- PL hardware trace ---------- */
void     p3_trace_switched_in(unsigned long n);   /* FreeRTOS traceTASK_SWITCHED_IN 에서 호출 */
uint32_t trace_read(int sel);             /* 0..15 = task 번호별 실행 시간(us), 16 = 전환 횟수, 17 = 전체 시간(us) */
void     trace_clear(void);

/* ---------- 로그 ---------- */
enum { LOG_ERR = 0, LOG_WRN, LOG_INF, LOG_DBG };
extern int g_log_level;
void zlog(int lv, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void zprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOGE(...) zlog(LOG_ERR, __VA_ARGS__)
#define LOGW(...) zlog(LOG_WRN, __VA_ARGS__)
#define LOGI(...) zlog(LOG_INF, __VA_ARGS__)
#define LOGD(...) zlog(LOG_DBG, __VA_ARGS__)
void log_init(void);
uint32_t ms_now(void);

/* ---------- 앱 상태 ---------- */
typedef struct {
    uint8_t  mode;              /* P3_MODE_* */
    uint8_t  fault_reason;
    volatile uint8_t fault_inject;   /* 1 = AlertTask 무한 루프 (결함 주입) */
    uint8_t  in_pass;
    uint32_t pass_start_ms, last_pass_period_ms;
    uint16_t pass_len_ms;          /* 지상국이 잰 지난 패스 길이 (BEACON) */
    uint8_t  lap_from_ground;      /* 1 = 한 바퀴 시간을 지상국 BEACON 값으로 받음 */
    uint32_t nuc_last_hb_ms, eps_last_hb_ms;
    uint8_t  nuc_seen, eps_seen;
    uint32_t alerts_sent, alerts_failed, photos_rx, photos_down;
    uint32_t wdt_kicks, wdt_expire_count;
    uint16_t site_deg[3];       /* 산불 LED A/B/C 위치 (회전각, cal 명령으로 학습) */
    uint8_t  power_light_hi, power_batt, power_tokens, power_eclipse;
    /* v1.1 */
    uint8_t  features;          /* P3_FEAT_* (효과 비교용 켬/끔, 기본 모두 켬) */
    uint8_t  fault_detail;      /* 멈춘 task 번호 (task별 watchdog) */
    uint32_t fault_t0_ms;       /* 고장 주입 시각 → SAFE까지 걸린 시간 측정 */
    uint32_t cand_count, fire_count, reject_count;
    uint32_t alert_max_ms;      /* 경보: 큐에 넣은 뒤 지상국 ACK까지 최대 */
    uint32_t radio_retry;
    uint8_t  last_cmd, last_cmd_seq, last_cmd_res;
    EventBits_t suspended;      /* SAFE에서 멈춘 task의 alive bit (감시에서 뺌) */
} sat_state_t;

/* 2차 판단 기준값 (ana 명령으로 변경, T4 시험에서 결정) */
typedef struct {
    uint8_t  enabled;           /* 0 = 후보를 바로 확정 (v1.0처럼) */
    uint8_t  min_frames;        /* 모아야 할 CAND 수 */
    uint8_t  flick_min;         /* 밝기 흔들림 최소 (최대-최소) */
    uint16_t area_min, area_max;/* 빨간 영역 크기 평균 범위 */
    uint16_t window_ms;         /* 후보가 온 뒤 CAND를 모으는 시간 */
} ana_param_t;
extern ana_param_t g_ana;
extern sat_state_t g_sat;

/* 사진 저장 칸 (counting semaphore로 빈 칸 수 관리) */
#define PHOTO_SLOTS 4
typedef struct {
    uint8_t  used, complete, id;
    uint8_t  confirmed, rejected; /* 2차 판단 결과: 확정된 사진만 내려보냄 */
    uint8_t  codec, packed;       /* P3_CODEC_*, 1 = 압축 끝남 */
    uint8_t  next_chunk;          /* 이어 보내기: 다음 패스에서 보낼 조각 번호 */
    uint16_t bytes;               /* 보낼 바이트 수 (압축 후) */
    uint32_t got_mask;            /* 받은 조각 bit */
    uint8_t  img[P3_PHOTO_BYTES];
    uint8_t  comp[P3_PHOTO_BYTES];/* 압축본 (원본보다 작을 때만 사용) */
    /* 12/12 고화질: 확정 뒤 Nucleo에 160x120 요청 → 다 오면 JPEG → 연달아 보내고 NACK으로 빠진 것만 다시 */
    uint8_t  full_req, full_rx, full_done, jpeg_q, dl_started;
    uint8_t  is_auto;             /* 1 = 자동 촬영 사진 (산불과 상관없이 N초마다, 최신 1장만) */
    uint16_t full_got, jpeg_hdr;
    uint32_t full_req_ms, full_t0_ms;
    uint8_t  full_mask[(P3_FULL_CHUNKS + 7) / 8];
    uint8_t  miss[P3_NACK_BYTES];  /* 지상국이 아직 못 받은 조각 bit */
    uint8_t  jpeg[P3_DL_MAX_BYTES + 1024];
} photo_slot_t;
extern photo_slot_t g_photo[PHOTO_SLOTS];
extern SemaphoreHandle_t g_photo_free;   /* counting semaphore: 빈 칸 수 */

/* 공유 객체 */
extern QueueHandle_t      g_alert_q;     /* 경보 (산불은 SendToFront) */
extern QueueHandle_t      g_power_mbox;  /* EPS 최신 전력 상태 (길이 1, Overwrite/Peek) */
extern EventGroupHandle_t g_ev;
#define EV_PASS        (1u << 0)   /* 지상국 위 (BEACON~LOS) */
#define EV_ALIVE_RADIO (1u << 1)
#define EV_ALIVE_NUC   (1u << 2)
#define EV_ALIVE_EPS   (1u << 3)
#define EV_ALIVE_ALERT (1u << 4)
#define EV_ALIVE_DOWN  (1u << 5)
#define EV_ALIVE_CLI   (1u << 6)
#define EV_ALIVE_ANA   (1u << 7)
#define EV_ALIVE_TC    (1u << 8)
#define EV_ALIVE_ALL   (EV_ALIVE_RADIO | EV_ALIVE_NUC | EV_ALIVE_EPS | EV_ALIVE_ALERT | EV_ALIVE_DOWN | EV_ALIVE_CLI | EV_ALIVE_ANA | EV_ALIVE_TC)

/* task가 한 바퀴 돌 때마다: event group bit + PL task별 watchdog 채널 kick */
void alive(EventBits_t bit, int taskno);
void alive_self(void);                    /* 현재 task의 살아 있음 표시 (긴 대기 중에 씀) */
extern volatile uint8_t g_at_mode;        /* hc12 at 시험 중: RadioRx가 받은 글자를 g_at_buf로 */
extern char g_at_buf[64];
extern volatile uint8_t g_at_pause_hb;   /* hc12 AT 시험 중 HB 송신 멈춤 */
extern volatile uint8_t g_at_len;

typedef struct {
    uint8_t type;       /* P3_T_ALERT / P3_T_SAT_FAULT */
    uint8_t len;
    uint8_t p[P3_MAX_PAYLOAD];
    uint32_t t0;        /* 큐에 넣은 시각 (경보 지연 측정) */
} alert_msg_t;

/* TM으로 모을 사건 (여러 task → TM task, message buffer). 첫 바이트 = 종류 */
enum { TMEV_CMD = 1, TMEV_FIRE = 2, TMEV_FAULT = 3 };
void tm_post(const uint8_t *rec, uint8_t len);
void app_set_features(uint8_t f);
extern uint8_t g_auto_photo_sec;  /* 자동 촬영 간격 s (0 = 끔), CLI 'auto N' */
void app_test_inversion(int n);   /* ztest.c: 우선순위 역전 비교 */
void app_test_race(int n);        /* ztest.c: 공유 값 꼬임 비교 */
extern TaskHandle_t g_task[16];   /* task 번호 → handle */

void app_start(void);
void app_set_mode(uint8_t mode, const char *why);
void app_enter_safe(uint8_t reason);
void app_clear_safe(const char *who);
void app_handle_radio(const p3_frame_t *f);
void app_handle_nuc(const p3_frame_t *f);
void app_handle_eps(const p3_frame_t *f);
void app_fake_fire(void);
void app_print_status(void);
uint16_t app_orbit_deg(void);
void cli_task(void *arg);
#endif
