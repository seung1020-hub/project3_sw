/*
 * zybo.h — Zybo Z7-20 위성 OBC(두뇌) 공통 선언
 *
 *  PL 주변장치 (build_hw.tcl 에서 만든 것)
 *   uart_hc12 : HC-12 무선 (JE1 TX, JE2 RX), 9600   IRQ_F2P[0] = 61
 *   uart_nuc  : Nucleo    (JD1 TX, JD2 RX), 115200  IRQ_F2P[1] = 62
 *   uart_eps  : EPS Uno   (JD3 TX, JD4 RX), 9600    IRQ_F2P[2] = 63
 *   gpio_io   : ch1 입력 [3:0]=BTN0..3 [7:4]=SW0..3 / ch2 출력 [2:0]=LD0..2 [5:3]=LD5 RGB [8:6]=LD6 RGB [9]=HC-12 SET
 *   gpio_wdt  : ch1 출력 [0]=kick(토글) [1]=clear / ch2 입력 [0]=expired
 *   pl_watchdog : 0.5 s 안에 kick 없으면 LD3 켜짐 + IRQ_F2P[3] = 64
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
#include "timers.h"
#include "xparameters.h"
#include "p3_proto.h"

#define ZFW_VERSION "1.0.0"

/* ---------- 주소 (xparameters.h 에서 자동) ---------- */
#ifndef XPAR_UART_HC12_BASEADDR
#error "XPAR_UART_HC12_BASEADDR missing: the XSA was not made by build_hw.tcl (IP names must be uart_hc12, uart_nuc, uart_eps, gpio_io, gpio_wdt) -> docs E-ZYB-XPAR"
#endif
#define UART_HC12_BASE  XPAR_UART_HC12_BASEADDR
#define UART_NUC_BASE   XPAR_UART_NUC_BASEADDR
#define UART_EPS_BASE   XPAR_UART_EPS_BASEADDR
#define GPIO_IO_BASE    XPAR_GPIO_IO_BASEADDR
#define GPIO_WDT_BASE   XPAR_GPIO_WDT_BASEADDR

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
int     radio_send_reliable(uint8_t type, const uint8_t *p, uint8_t len, int backoff);
void    radio_on_ack(uint8_t type, uint8_t seq);
void    hc12_set_pin(int level);

/* ---------- GPIO ---------- */
uint32_t gpio_buttons(void);     /* bit0..3 = BTN0..3 */
uint32_t gpio_switches(void);    /* bit0..3 = SW0..3 */
void     gpio_led(int idx, int on);          /* LD0..LD2 */
void     gpio_rgb(int which, int r, int g, int b);   /* which 5 = LD5, 6 = LD6 */
void     wdt_kick(void);
void     wdt_clear(void);
int      wdt_expired(void);
void     wdt_irq_init(void);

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
} sat_state_t;
extern sat_state_t g_sat;

/* 사진 저장 칸 (counting semaphore로 빈 칸 수 관리) */
#define PHOTO_SLOTS 4
typedef struct {
    uint8_t  used, complete, id;
    uint32_t got_mask;            /* 받은 조각 bit */
    uint8_t  img[P3_PHOTO_BYTES];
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
#define EV_ALIVE_ALL   (EV_ALIVE_RADIO | EV_ALIVE_NUC | EV_ALIVE_EPS | EV_ALIVE_ALERT | EV_ALIVE_DOWN | EV_ALIVE_CLI)

typedef struct {
    uint8_t type;       /* P3_T_ALERT / P3_T_SAT_FAULT */
    uint8_t len;
    uint8_t p[P3_MAX_PAYLOAD];
} alert_msg_t;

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
