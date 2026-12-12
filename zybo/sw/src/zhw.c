/* zhw.c — Zybo 하드웨어: AXI UART Lite 3개, AXI GPIO, PL watchdog, 로그 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "zybo.h"
#include "xil_io.h"
#include "xil_printf.h"
#include "xscugic.h"

extern XScuGic xInterruptController;      /* FreeRTOS Zynq port가 만든 GIC */

/* ---------------- 로그 ---------------- */
int g_log_level = LOG_INF;
static SemaphoreHandle_t s_log_mutex;
static const char *const s_lv[] = { "ERR", "WRN", "INF", "DBG" };

uint32_t ms_now(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

void log_init(void) { s_log_mutex = xSemaphoreCreateMutex(); }

static void out_str(const char *s)
{
    if (s_log_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreTake(s_log_mutex, portMAX_DELAY);
    xil_printf("%s", s);
    if (s_log_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreGive(s_log_mutex);
}

void zlog(int lv, const char *fmt, ...)
{
    char buf[200];
    int n;
    va_list ap;
    if (lv > g_log_level) return;
    n = snprintf(buf, sizeof(buf), "[ZYB][%s][t=%lu] ", s_lv[lv], (unsigned long)ms_now());
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof(buf) - (size_t)n - 3, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 3) n = (int)sizeof(buf) - 3;
    buf[n++] = '\r'; buf[n++] = '\n'; buf[n] = 0;
    out_str(buf);
}

void zprintf(const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out_str(buf);
}

/* ---------------- AXI UART Lite ---------------- */
#define UL_RX    0x00
#define UL_TX    0x04
#define UL_STAT  0x08
#define UL_CTRL  0x0C
#define ST_RXV   0x01
#define ST_TXF   0x08
#define ST_OVR   0x20

link_t g_link[LINK_COUNT] = {
    { "HC12", UART_HC12_BASE, IRQ_HC12 },
    { "NUC",  UART_NUC_BASE,  IRQ_NUC  },
    { "EPS",  UART_EPS_BASE,  IRQ_EPS  },
};

static void uartlite_isr(void *ref)
{
    link_t *l = (link_t *)ref;
    BaseType_t woken = pdFALSE;
    uint32_t st;
    while ((st = Xil_In32(l->base + UL_STAT)) & ST_RXV) {
        uint8_t c = (uint8_t)Xil_In32(l->base + UL_RX);
        if (st & ST_OVR) l->rx_overrun++;
        l->rx_bytes++;
        l->last_rx_tick = xTaskGetTickCountFromISR();
        if (xStreamBufferSendFromISR(l->rx_sb, &c, 1, &woken) != 1) l->rx_overrun++;
    }
    portYIELD_FROM_ISR(woken);
}

void uartlite_isr_write(uint32_t base, const uint8_t *d, uint32_t n)
{
    while (n--) {
        int spin = 100000;
        while ((Xil_In32(base + UL_STAT) & ST_TXF) && --spin) { }
        Xil_Out32(base + UL_TX, *d++);
    }
}

static void ul_write(link_t *l, const uint8_t *d, uint32_t n)
{
    while (n--) {
        while (Xil_In32(l->base + UL_STAT) & ST_TXF) vTaskDelay(1);   /* FIFO(16B) 가득 → 잠깐 양보 */
        Xil_Out32(l->base + UL_TX, *d++);
    }
}

void link_hw_init(void)
{
    int i;
    for (i = 0; i < LINK_COUNT; i++) {
        link_t *l = &g_link[i];
        l->rx_sb = xStreamBufferCreate(256, 1);
        l->tx_mutex = xSemaphoreCreateMutex();
        p3_parser_init(&l->parser);
        configASSERT(l->rx_sb && l->tx_mutex);
        Xil_Out32(l->base + UL_CTRL, 0x03);          /* FIFO 리셋 */
        XScuGic_SetPriorityTriggerType(&xInterruptController, l->irq, 0xA0, 0x3);   /* 상승 에지 */
        xPortInstallInterruptHandler((uint8_t)l->irq, uartlite_isr, l);
        vPortEnableInterrupt((uint8_t)l->irq);
        Xil_Out32(l->base + UL_CTRL, 0x10);          /* 인터럽트 허용 */
        LOGI("UART_LITE %s base=0x%08lX irq=%lu ready", l->name, (unsigned long)l->base, (unsigned long)l->irq);
    }
}

void link_send_seq(link_id_t id, uint8_t type, uint8_t seq, const uint8_t *p, uint8_t len)
{
    link_t *l = &g_link[id];
    uint8_t buf[P3_MAX_FRAME];
    size_t n = p3_encode(buf, type, seq, p, len);
    xSemaphoreTake(l->tx_mutex, portMAX_DELAY);
    ul_write(l, buf, (uint32_t)n);
    l->tx_frames++;
    xSemaphoreGive(l->tx_mutex);
    if (id == LINK_HC12) gpio_led(2, (int)(l->tx_frames & 1));
}

uint8_t link_send(link_id_t id, uint8_t type, const uint8_t *p, uint8_t len)
{
    uint8_t seq;
    taskENTER_CRITICAL();                 /* seq 증가는 짧게 critical section */
    seq = ++g_link[id].seq;
    taskEXIT_CRITICAL();
    link_send_seq(id, type, seq, p, len);
    return seq;
}

void link_send_ack(link_id_t id, uint8_t type, uint8_t seq)
{
    uint8_t p[2] = { type, seq };
    link_send(id, P3_T_ACK, p, 2);
}

/* ---------------- 무선 신뢰 전송 ---------------- */
static SemaphoreHandle_t s_radio_txn;     /* 한 번에 한 transaction (mutex, priority inheritance) */
static SemaphoreHandle_t s_radio_bsem;    /* 효과 비교용: 같은 역할의 binary semaphore (우선순위 상속 없음) */
static SemaphoreHandle_t s_ack_sem;       /* ACK 도착 알림 (binary semaphore) */

void radio_init(void)                     /* app_start에서 task 만들기 전에 한 번 */
{
    s_radio_bsem = xSemaphoreCreateBinary();
    xSemaphoreGive(s_radio_bsem);
    s_ack_sem = xSemaphoreCreateBinary();
    s_radio_txn = xSemaphoreCreateMutex();
    configASSERT(s_radio_bsem && s_ack_sem && s_radio_txn);
}
/* P3_FEAT_MUTEX 켬 = mutex(우선순위 상속), 끔 = binary semaphore. 잡은 객체를 돌려줌 */
static SemaphoreHandle_t radio_lock(TickType_t wait)
{
    SemaphoreHandle_t s;
    s = (g_sat.features & P3_FEAT_MUTEX) ? s_radio_txn : s_radio_bsem;
    return xSemaphoreTake(s, wait) == pdTRUE ? s : NULL;
}
void radio_lock_test(int take)
{
    static SemaphoreHandle_t held;
    /* 0.1초씩 기다리며 살아 있음 표시: Alert가 ACK를 기다리며 잠금을 ~1.3 s 쥐고 있으면 'hc12 at'(Cli)가 PL watchdog에 걸려 SAFE (12/12) */
    /* 지역 변수로 기다림: held에 바로 넣으면 기다리는 task가 NULL로 덮어써서 잠금을 쥔 task가 반납 못 함 (inv 시험에서 assert) */
    if (take) { SemaphoreHandle_t s; while ((s = radio_lock(pdMS_TO_TICKS(100))) == NULL) alive_self(); held = s; }
    else if (held) { xSemaphoreGive(held); held = NULL; }
}
void radio_send_plain(uint8_t type, const uint8_t *p, uint8_t len)
{
    SemaphoreHandle_t s = radio_lock(pdMS_TO_TICKS(400));   /* 사진 조각의 ACK 대기 중에는 끼어들지 않음 */
    link_send(LINK_HC12, type, p, len);
    if (s) xSemaphoreGive(s);
}
static volatile uint8_t  s_wait_type, s_wait_seq;
static uint32_t s_rand = 12345;
static uint32_t rnd(void) { s_rand = s_rand * 1103515245u + 12345u + ms_now(); return (s_rand >> 16) & 0x7FFF; }

void radio_on_ack(uint8_t type, uint8_t seq)
{
    if (type == s_wait_type && seq == s_wait_seq) xSemaphoreGive(s_ack_sem);
}

int radio_send_reliable(uint8_t type, const uint8_t *p, uint8_t len, int backoff)
{
    int attempt, ok = 0, w;
    uint8_t seq;
    SemaphoreHandle_t lock;
    /* 기다리는 동안에도 0.1초마다 살아 있음 표시: 안 하면 ACK·잠금 대기(최대 ~1.3 s)를 PL watchdog이 멈춤으로 오판 → SAFE */
    while ((lock = radio_lock(pdMS_TO_TICKS(100))) == NULL) alive_self();
    taskENTER_CRITICAL();
    seq = ++g_link[LINK_HC12].seq;
    taskEXIT_CRITICAL();
    s_wait_type = type; s_wait_seq = seq;
    xSemaphoreTake(s_ack_sem, 0);                         /* 지난 ACK 비우기 */
    for (attempt = 0; attempt <= P3_MAX_RETRY; attempt++) {
        if (attempt > 0) {
            uint32_t w = backoff ? 20 + rnd() % 120 : 10;   /* half-duplex 충돌 피하기: 랜덤 대기 */
            LOGW("RADIO_RETRY %s seq=%u try=%d wait=%lums", p3_type_name(type), seq, attempt, (unsigned long)w);
            g_sat.radio_retry++;
            vTaskDelay(pdMS_TO_TICKS(w));
        }
        link_send_seq(LINK_HC12, type, seq, p, len);
        for (w = 0; w < P3_ACK_TIMEOUT_MS && !ok; w += 100) {
            if (xSemaphoreTake(s_ack_sem, pdMS_TO_TICKS(100)) == pdTRUE) ok = 1;
            else alive_self();
        }
        if (ok) break;
    }
    s_wait_type = 0;
    if (lock) xSemaphoreGive(lock);
    if (!ok) LOGE("RADIO_NO_ACK %s seq=%u after %d tries (ground off? HC-12 wiring/channel?) -> E-RADIO-ACK", p3_type_name(type), seq, P3_MAX_RETRY + 1);
    return ok;
}

/* ---------------- GPIO ---------------- */
#define GP_DATA  0x00
#define GP_DATA2 0x08
static uint32_t s_out = 0x200;            /* bit9 HC-12 SET = 1 (평상 모드) */
static uint32_t s_wdt_out;

static void out_apply(void) { Xil_Out32(GPIO_IO_BASE + GP_DATA2, s_out); }
uint32_t gpio_buttons(void)  { return Xil_In32(GPIO_IO_BASE + GP_DATA) & 0x0F; }
uint32_t gpio_switches(void) { return (Xil_In32(GPIO_IO_BASE + GP_DATA) >> 4) & 0x0F; }
void gpio_led(int idx, int on)
{
    taskENTER_CRITICAL();
    if (on) s_out |= (1u << idx); else s_out &= ~(1u << idx);
    out_apply();
    taskEXIT_CRITICAL();
}
void gpio_rgb(int which, int r, int g, int b)
{
    int sh = (which == 5) ? 3 : 6;
    taskENTER_CRITICAL();
    s_out &= ~(7u << sh);
    s_out |= (uint32_t)((r ? 1 : 0) | (g ? 2 : 0) | (b ? 4 : 0)) << sh;
    out_apply();
    taskEXIT_CRITICAL();
}
void hc12_set_pin(int level) { taskENTER_CRITICAL(); if (level) s_out |= 0x200; else s_out &= ~0x200u; out_apply(); taskEXIT_CRITICAL(); }

/* ---------------- PL watchdog ---------------- */
static void wdt_out(void) { Xil_Out32(GPIO_WDT_BASE + GP_DATA, s_wdt_out); }
void wdt_kick(void)  { taskENTER_CRITICAL(); s_wdt_out ^= 1u; wdt_out(); taskEXIT_CRITICAL(); g_sat.wdt_kicks++; }
void wdt_task_kick(int taskno)
{
    if (taskno < TN_RADIO || taskno > TN_TC) return;
    taskENTER_CRITICAL();
    s_wdt_out ^= 1u << (2 + taskno - TN_RADIO);
    wdt_out();
    taskEXIT_CRITICAL();
}
void wdt_clear(void)
{
    taskENTER_CRITICAL(); Xil_Out32(GPIO_WDT_BASE + GP_DATA, s_wdt_out | 2u); taskEXIT_CRITICAL();
    vTaskDelay(1);
    taskENTER_CRITICAL(); wdt_out(); taskEXIT_CRITICAL();
    vPortEnableInterrupt(IRQ_WDT);        /* 만료 때 꺼둔 인터럽트 다시 켜기 */
}
int wdt_expired(void) { return (int)(Xil_In32(GPIO_WDT_BASE + GP_DATA2) & 1u); }
uint32_t wdt_task_expired(void) { return (Xil_In32(GPIO_WDT_BASE + GP_DATA2) >> 1) & 0xFFu; }

/* ---------------- PL hardware trace ---------------- */
static uint32_t s_trace_out;
void p3_trace_switched_in(unsigned long n)
{
    /* 스케줄러 안(critical)에서 호출됨: 레지스터 한 번 쓰기만 */
    if (!GPIO_TRACE_BASE) return;
    s_trace_out = (s_trace_out & ~0xFu) | ((uint32_t)n & 0xFu);
    Xil_Out32(GPIO_TRACE_BASE + GP_DATA, s_trace_out);
}
uint32_t trace_read(int sel)
{
    uint32_t v;
    if (!GPIO_TRACE_BASE) return 0;
    taskENTER_CRITICAL();
    s_trace_out = (s_trace_out & ~(0x1Fu << 4)) | ((uint32_t)(sel & 0x1F) << 4);
    Xil_Out32(GPIO_TRACE_BASE + GP_DATA, s_trace_out);
    (void)Xil_In32(GPIO_TRACE_BASE + GP_DATA2);           /* PL이 한 클럭 뒤에 바꾸므로 한 번 버림 */
    v = Xil_In32(GPIO_TRACE_BASE + GP_DATA2);
    taskEXIT_CRITICAL();
    return v;
}
void trace_clear(void)
{
    if (!GPIO_TRACE_BASE) return;
    taskENTER_CRITICAL(); Xil_Out32(GPIO_TRACE_BASE + GP_DATA, s_trace_out | (1u << 9)); taskEXIT_CRITICAL();
    vTaskDelay(1);
    taskENTER_CRITICAL(); Xil_Out32(GPIO_TRACE_BASE + GP_DATA, s_trace_out); taskEXIT_CRITICAL();
}

/* 만료 → 이 ISR (CPU가 task 하나에 묶여 있어도 인터럽트는 들어옴) */
static void fault_cb(void *a, uint32_t b)
{
    (void)a; (void)b;
    /* timer task(가장 높은 우선순위)에서 실행됨 */
    if (!(g_sat.features & P3_FEAT_PL_WDT)) {
        LOGW("PL_WATCHDOG_EXPIRED but PL watchdog feature OFF (comparison) -> no SAFE, fault not handled");
        return;
    }
    LOGE("PL_WATCHDOG_EXPIRED a task stopped kicking for 0.5s -> SAFE mode, LD3 on -> E-ZYB-WDT");
    app_enter_safe(P3_FAULT_WDT);
}

static void wdt_isr(void *ref)
{
    BaseType_t woken = pdFALSE;
    uint8_t buf[P3_MAX_FRAME], p[2] = { P3_FAULT_WDT, 0 };
    size_t n;
    (void)ref;
    vPortDisableInterrupt(IRQ_WDT);       /* level 인터럽트라 해제 전까지 끔 */
    g_sat.wdt_expire_count++;
    if (!(g_sat.features & P3_FEAT_PL_WDT)) {               /* 비교용: PL watchdog 끔 → 알리기만 */
        xTimerPendFunctionCallFromISR(fault_cb, NULL, 0, &woken);
        portYIELD_FROM_ISR(woken);
        return;
    }
    g_sat.mode = P3_MODE_SAFE;
    g_sat.fault_reason = P3_FAULT_WDT;
    /* 지상국에 즉시 알림 (task를 거치지 않고 FIFO에 바로) */
    n = p3_encode(buf, P3_T_SAT_FAULT, 0xF0, p, 2);
    uartlite_isr_write(UART_HC12_BASE, buf, (uint32_t)n);
    xTimerPendFunctionCallFromISR(fault_cb, NULL, 0, &woken);
    portYIELD_FROM_ISR(woken);
}

void wdt_irq_init(void)
{
    XScuGic_SetPriorityTriggerType(&xInterruptController, IRQ_WDT, 0xA0, 0x1);   /* level high */
    xPortInstallInterruptHandler(IRQ_WDT, wdt_isr, NULL);
    if (wdt_expired()) wdt_clear();
    vPortEnableInterrupt(IRQ_WDT);
}
