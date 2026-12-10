/*
 * zapp.c — 위성 OBC 동작 (FreeRTOS task)
 *
 *  Task          우선순위  하는 일                                       FreeRTOS 기능
 *  RadioRx          5      HC-12 수신: BEACON/LOS/ACK/CMD/PING            stream buffer(ISR→task), ACK → binary semaphore
 *  NucRx            4      Nucleo 수신: FIRE, 사진 조각, HB, 측정          stream buffer, counting semaphore(사진 칸)
 *  Alert            4      경보 큐 → 무선 신뢰 전송 (결함 주입 대상)       queue(SendToFront), mutex(무선 transaction)
 *  Supervisor       3      100 ms: heartbeat 감시, 모드, watchdog kick     vTaskDelayUntil, event group WaitBits, queue Peek
 *  EpsRx            3      EPS 전력 상태                                   queue Overwrite (mailbox)
 *  Downlink         2      패스(EV_PASS) 동안 사진 전송                    event group, counting semaphore
 *  Cli              1      콘솔 명령, 버튼, LED                           -
 *  (Timer task)     7      위성 HB 1 s → 지상국, MODE 0.5 s → Nucleo/EPS   software timer (auto-reload)
 *  ISR: UART Lite x3, PL watchdog 만료 (pl_watchdog.v)
 */
#include <string.h>
#include "zybo.h"

sat_state_t g_sat;
photo_slot_t g_photo[PHOTO_SLOTS];
SemaphoreHandle_t g_photo_free;
QueueHandle_t g_alert_q, g_power_mbox;
EventGroupHandle_t g_ev;

typedef struct { uint8_t light_hi, batt, tokens, eclipse; } power_t;

/* 산불 위치 A/B/C 기본 좌표 (가상: 강원 / 경북 / 지리산) — 위도·경도 x 10000 */
static const int32_t s_site_lat[3] = { 377500, 364000, 353000 };
static const int32_t s_site_lon[3] = { 1289000, 1291000, 1277000 };

/* ---------------- 모드 ---------------- */
void app_set_mode(uint8_t mode, const char *why)
{
    if (g_sat.mode == mode) return;
    LOGI("MODE %s -> %s (%s)", p3_mode_name(g_sat.mode), p3_mode_name(mode), why);
    g_sat.mode = mode;
    /* LD5: NOMINAL 초록, LOWPWR 파랑, SAFE 빨강 */
    gpio_rgb(5, mode == P3_MODE_SAFE, mode == P3_MODE_NOMINAL, mode == P3_MODE_LOWPWR);
}

void app_enter_safe(uint8_t reason)
{
    alert_msg_t m;
    g_sat.fault_reason = reason;
    g_sat.mode = P3_MODE_NOMINAL;          /* set_mode가 로그를 찍도록 */
    app_set_mode(P3_MODE_SAFE, reason == P3_FAULT_WDT ? "PL watchdog" : reason == P3_FAULT_NUC_HB ? "Nucleo heartbeat lost" :
                               reason == P3_FAULT_EPS_HB ? "EPS heartbeat lost" : "ground command");
    m.type = P3_T_SAT_FAULT; m.len = 2; m.p[0] = reason; m.p[1] = 0;
    if (reason != P3_FAULT_WDT)           /* WDT는 ISR이 이미 보냄 (Alert task가 멈춰 있을 수 있음) */
        xQueueSendToFront(g_alert_q, &m, 0);
}

void app_clear_safe(const char *who)
{
    g_sat.fault_inject = 0;               /* 결함 주입 해제 → Alert task 루프 탈출 */
    g_sat.fault_reason = 0;
    wdt_clear();
    app_set_mode(P3_MODE_NOMINAL, who);
}

/* 회전판 각도 추정: 한 바퀴 시간 = 지상국이 포토인터럽터로 잰 값(BEACON) → 없으면 BEACON 수신 간격 → 없으면 40초 */
uint16_t app_orbit_deg(void)
{
    uint32_t T = g_sat.last_pass_period_ms ? g_sat.last_pass_period_ms : 40000;
    uint32_t dt = ms_now() - g_sat.pass_start_ms;
    return (uint16_t)((dt % T) * 360u / T);
}

static int nearest_site(uint16_t deg)
{
    int i, best = 0, bd = 999;
    for (i = 0; i < 3; i++) {
        int d = (int)deg - (int)g_sat.site_deg[i];
        if (d < 0) d = -d;
        if (d > 180) d = 360 - d;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void make_alert(uint8_t cx, uint8_t cy, uint8_t photo_id)
{
    alert_msg_t m;
    uint16_t deg = app_orbit_deg();
    int s = nearest_site(deg);
    int32_t lat = s_site_lat[s] + ((int32_t)12 - cy) * 20;    /* 사진 속 위치로 미세 조정 */
    int32_t lon = s_site_lon[s] + ((int32_t)cx - 16) * 20;
    m.type = P3_T_ALERT; m.len = 10;
    m.p[0] = (uint8_t)('A' + s);
    p3_put_u32(&m.p[1], (uint32_t)lat);
    p3_put_u32(&m.p[5], (uint32_t)lon);
    m.p[9] = photo_id;
    xQueueSendToFront(g_alert_q, &m, 0);                         /* 산불 경보는 큐 맨 앞 */
    LOGI("FIRE_ALERT site=%c deg=%u lat=%ld.%04ld lon=%ld.%04ld photo=%u (queued to front)",
         'A' + s, deg, (long)(lat / 10000), (long)(lat % 10000), (long)(lon / 10000), (long)(lon % 10000), photo_id);
    gpio_rgb(6, 1, 0, 0);
}

void app_fake_fire(void) { make_alert(16, 12, 0); }

/* ---------------- 수신 처리 ---------------- */
void app_handle_radio(const p3_frame_t *f)
{
    switch (f->type) {
    case P3_T_ACK:
        if (f->len >= 2) radio_on_ack(f->payload[0], f->payload[1]);
        break;
    case P3_T_BEACON: {
        uint32_t now = ms_now();
        uint32_t lap = (f->len >= 6) ? p3_get_u32(&f->payload[0]) : 0;
        link_send_ack(LINK_HC12, f->type, f->seq);
        if (g_sat.in_pass && now - g_sat.pass_start_ms < 3000) break;   /* 재전송된 같은 BEACON */
        if (lap > 3000) {                                              /* 지상국 값 (재전송 지연 없음) */
            g_sat.last_pass_period_ms = lap;
            g_sat.pass_len_ms = p3_get_u16(&f->payload[4]);
            g_sat.lap_from_ground = 1;
        } else if (g_sat.pass_start_ms && now - g_sat.pass_start_ms > 3000) {
            g_sat.last_pass_period_ms = now - g_sat.pass_start_ms;     /* 지상국 값이 없을 때: 수신 간격 */
            g_sat.lap_from_ground = 0;
        }
        g_sat.pass_start_ms = now;
        g_sat.in_pass = 1;
        xEventGroupSetBits(g_ev, EV_PASS);
        gpio_rgb(6, 0, 1, 1);
        LOGI("PASS_START (BEACON) period=%lums pass=%ums src=%s", (unsigned long)g_sat.last_pass_period_ms,
             (unsigned)g_sat.pass_len_ms, g_sat.lap_from_ground ? "ground" : (g_sat.last_pass_period_ms ? "rx_interval" : "default40s"));
        break;
    }
    case P3_T_LOS:
        link_send_ack(LINK_HC12, f->type, f->seq);
        g_sat.in_pass = 0;
        xEventGroupClearBits(g_ev, EV_PASS);
        gpio_rgb(6, 0, 0, 0);
        LOGI("PASS_END (LOS)");
        break;
    case P3_T_CMD:
        link_send_ack(LINK_HC12, f->type, f->seq);
        if (f->len < 1) break;
        LOGI("GROUND_CMD %u", f->payload[0]);
        if (f->payload[0] == P3_CMD_SAFE_CLEAR) app_clear_safe("ground SAFE_CLEAR");
        else if (f->payload[0] == P3_CMD_SAFE_ENTER) app_enter_safe(P3_FAULT_MANUAL);
        else if (f->payload[0] == P3_CMD_DOWNLINK_REQ) {
            int i; for (i = 0; i < PHOTO_SLOTS; i++) if (g_photo[i].complete) g_photo[i].used = 1;
            xEventGroupSetBits(g_ev, EV_PASS);
            LOGI("DOWNLINK_REQ: resend stored photos now");
        }
        break;
    case P3_T_PING:
        link_send(LINK_HC12, P3_T_PONG, f->payload, f->len);
        break;
    case P3_T_PONG:
        if (f->len >= 4) LOGI("RADIO_PONG rtt=%lums", (unsigned long)(ms_now() - p3_get_u32(f->payload)));
        break;
    default:
        LOGW("RADIO_RX_UNEXPECTED %s", p3_type_name(f->type));
    }
}

static int photo_slot_for(uint8_t id, int create)
{
    int i;
    for (i = 0; i < PHOTO_SLOTS; i++) if (g_photo[i].used && g_photo[i].id == id) return i;
    if (!create) return -1;
    if (xSemaphoreTake(g_photo_free, 0) != pdTRUE) {          /* 빈 칸 없음 */
        LOGW("PHOTO_SLOTS_FULL (%d) photo %u dropped -> E-ZYB-PHOTO", PHOTO_SLOTS, id);
        return -1;
    }
    for (i = 0; i < PHOTO_SLOTS; i++) if (!g_photo[i].used) {
        memset(&g_photo[i], 0, sizeof(g_photo[i]));
        g_photo[i].used = 1; g_photo[i].id = id;
        return i;
    }
    xSemaphoreGive(g_photo_free);
    return -1;
}

void app_handle_nuc(const p3_frame_t *f)
{
    switch (f->type) {
    case P3_T_HEARTBEAT:
        if (!g_sat.nuc_seen) LOGI("NUCLEO_CONNECTED cam=%s %s", (f->payload[4] & 1) ? "OK" : "NONE", (f->payload[4] & 2) ? "(sim image)" : "");
        g_sat.nuc_seen = 1;
        g_sat.nuc_last_hb_ms = ms_now();
        break;
    case P3_T_FIRE: {
        uint8_t pid = f->len >= 6 ? f->payload[5] : 0;
        LOGI("NUC_FIRE x=%u y=%u red=%u frame=%u", f->payload[0], f->payload[1], f->payload[2], p3_get_u16(&f->payload[3]));
        if (g_sat.mode != P3_MODE_SAFE) make_alert(f->payload[0], f->payload[1], pid);
        break;
    }
    case P3_T_PHOTO_INFO:
        photo_slot_for(f->payload[0], 1);
        break;
    case P3_T_PHOTO_CHUNK: {
        int s = photo_slot_for(f->payload[0], 1);
        uint8_t idx = f->payload[1];
        if (s < 0 || idx >= P3_PHOTO_CHUNKS) break;
        memcpy(&g_photo[s].img[idx * P3_CHUNK_DATA], &f->payload[2], P3_CHUNK_DATA);
        g_photo[s].got_mask |= (1u << idx);
        if (g_photo[s].got_mask == 0xFFFFFFFFu && !g_photo[s].complete) {
            g_photo[s].complete = 1; g_sat.photos_rx++;
            LOGI("PHOTO_STORED id=%u slot=%d (waiting for pass)", g_photo[s].id, s);
        }
        break;
    }
    case P3_T_MEAS:
        LOGI("NUC_MEAS mode=%s frames=%u bad=%u vsync_missed=%u cmd_lat_max=%ums avg=%ums",
             f->payload[0] ? "SUPERLOOP" : "FreeRTOS", p3_get_u16(&f->payload[1]), p3_get_u16(&f->payload[3]),
             p3_get_u16(&f->payload[5]), p3_get_u16(&f->payload[7]), p3_get_u16(&f->payload[9]));
        break;
    case P3_T_PONG:
        if (f->len >= 4) LOGI("NUC_PONG rtt=%lums", (unsigned long)(ms_now() - p3_get_u32(f->payload)));
        break;
    case P3_T_PING:
        link_send(LINK_NUC, P3_T_PONG, f->payload, f->len);
        LOGI("NUC_PING received (Nucleo 'ping' command works)");
        break;
    case P3_T_ACK:
        break;
    default:
        LOGW("NUC_RX_UNEXPECTED %s", p3_type_name(f->type));
    }
}

void app_handle_eps(const p3_frame_t *f)
{
    if (f->type == P3_T_HEARTBEAT) {
        if (!g_sat.eps_seen) LOGI("EPS_CONNECTED");
        g_sat.eps_seen = 1; g_sat.eps_last_hb_ms = ms_now();
    } else if (f->type == P3_T_POWER && f->len >= 5) {
        power_t pw = { f->payload[1], f->payload[2], f->payload[3], f->payload[4] };
        g_sat.eps_seen = 1; g_sat.eps_last_hb_ms = ms_now();
        xQueueOverwrite(g_power_mbox, &pw);                 /* 최신 값만 유지 (mailbox) */
    }
}

/* ---------------- task ---------------- */
static void rx_loop(link_id_t id, EventBits_t alive, void (*handler)(const p3_frame_t *))
{
    link_t *l = &g_link[id];
    uint8_t buf[32];
    for (;;) {
        size_t n = xStreamBufferReceive(l->rx_sb, buf, sizeof(buf), pdMS_TO_TICKS(50));
        size_t i;
        for (i = 0; i < n; i++) {
            int r = p3_parser_feed(&l->parser, buf[i]);
            if (r == 1) { l->rx_frames++; handler(&l->parser.f); }
            else if (r < 0) LOGW("%s_RX_CRC_ERR total=%u (noise, baud, or loose wire) -> E-LINK-CRC", l->name, l->parser.crc_err);
        }
        xEventGroupSetBits(g_ev, alive);                       /* 살아 있음 */
    }
}
static void radio_rx_task(void *a) { (void)a; rx_loop(LINK_HC12, EV_ALIVE_RADIO, app_handle_radio); }
static void nuc_rx_task(void *a)   { (void)a; rx_loop(LINK_NUC,  EV_ALIVE_NUC,   app_handle_nuc); }
static void eps_rx_task(void *a)   { (void)a; rx_loop(LINK_EPS,  EV_ALIVE_EPS,   app_handle_eps); }

static void alert_task(void *a)
{
    alert_msg_t m;
    (void)a;
    for (;;) {
        if (xQueueReceive(g_alert_q, &m, pdMS_TO_TICKS(50)) == pdPASS) {
            if (radio_send_reliable(m.type, m.p, m.len, 1)) { g_sat.alerts_sent++; LOGI("ALERT_DELIVERED %s", p3_type_name(m.type)); }
            else g_sat.alerts_failed++;
            gpio_rgb(6, 0, 0, 0);
        }
        /* ----- 결함 주입: 일부러 무한 루프 (BTN0 / 'fault' 명령) ----- */
        while (g_sat.fault_inject) { }      /* 이 task(우선순위 4)가 CPU를 붙잡음 → Supervisor(3)가 kick 못 함 */
        xEventGroupSetBits(g_ev, EV_ALIVE_ALERT);
    }
}

static void supervisor_task(void *a)
{
    TickType_t last = xTaskGetTickCount();
    power_t pw;
    uint32_t warn_nuc = 0, warn_eps = 0;
    (void)a;
    for (;;) {
        EventBits_t b;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(100));

        /* 1) 모든 task가 지난 주기 동안 한 번 이상 돌았나? → 그때만 PL watchdog kick */
        b = xEventGroupWaitBits(g_ev, EV_ALIVE_ALL, pdTRUE, pdTRUE, pdMS_TO_TICKS(150));
        if ((b & EV_ALIVE_ALL) == EV_ALIVE_ALL) wdt_kick();
        else LOGD("WDT_NO_KICK missing alive bits 0x%02lX", (unsigned long)((~b) & EV_ALIVE_ALL));

        /* 2) heartbeat 감시 (한 번 연결된 보드만) */
        if (g_sat.nuc_seen && ms_now() - g_sat.nuc_last_hb_ms > P3_HB_PERIOD_MS * P3_HB_MISS_LIMIT + 50) {
            if (g_sat.mode != P3_MODE_SAFE) { LOGE("NUC_HB_LOST no heartbeat >350ms (cable JD1/JD2? Nucleo reset?) -> E-ZYB-HB"); app_enter_safe(P3_FAULT_NUC_HB); }
            g_sat.nuc_seen = 0;
        }
        if (g_sat.eps_seen && ms_now() - g_sat.eps_last_hb_ms > 1000) {       /* EPS는 9600bps라 1 s 여유 */
            if (g_sat.mode != P3_MODE_SAFE) { LOGE("EPS_HB_LOST (cable JD3/JD4, divider?) -> E-ZYB-HB"); app_enter_safe(P3_FAULT_EPS_HB); }
            g_sat.eps_seen = 0;
        }
        if (!g_sat.nuc_seen && ++warn_nuc % 100 == 1) LOGW("NUC_NOT_CONNECTED (no heartbeat from Nucleo yet)");
        if (!g_sat.eps_seen && ++warn_eps % 100 == 1) LOGW("EPS_NOT_CONNECTED (no data from EPS Uno yet)");
        gpio_led(0, g_sat.nuc_seen);
        gpio_led(1, g_sat.eps_seen);

        /* 3) 전력 → 저전력 모드 (mailbox Peek: 최신 값 읽기, 지우지 않음) */
        if (xQueuePeek(g_power_mbox, &pw, 0) == pdTRUE) {
            g_sat.power_light_hi = pw.light_hi; g_sat.power_batt = pw.batt; g_sat.power_tokens = pw.tokens; g_sat.power_eclipse = pw.eclipse;
            if (g_sat.mode == P3_MODE_NOMINAL && (pw.eclipse || pw.batt < 20)) app_set_mode(P3_MODE_LOWPWR, pw.eclipse ? "eclipse" : "battery low");
            else if (g_sat.mode == P3_MODE_LOWPWR && !pw.eclipse && pw.batt >= 30) app_set_mode(P3_MODE_NOMINAL, "sun again");
        }
        if (g_sat.mode == P3_MODE_BOOT) app_set_mode(P3_MODE_NOMINAL, "boot done");
    }
}

static void downlink_task(void *a)
{
    (void)a;
    for (;;) {
        int i, sent = 0;
        EventBits_t b = xEventGroupWaitBits(g_ev, EV_PASS, pdFALSE, pdTRUE, pdMS_TO_TICKS(50));
        xEventGroupSetBits(g_ev, EV_ALIVE_DOWN);
        if (!(b & EV_PASS) || g_sat.mode == P3_MODE_SAFE) continue;
        for (i = 0; i < PHOTO_SLOTS && !sent; i++) {
            photo_slot_t *ph = &g_photo[i];
            uint8_t c, p[P3_MAX_PAYLOAD];
            if (!ph->used || !ph->complete) continue;
            LOGI("DOWNLINK_START photo=%u", ph->id);
            p[0] = ph->id; p[1] = P3_PHOTO_W; p[2] = P3_PHOTO_H; p[3] = P3_PHOTO_CHUNKS;
            link_send(LINK_HC12, P3_T_PHOTO_INFO, p, 4);
            for (c = 0; c < P3_PHOTO_CHUNKS; c++) {
                if (!(xEventGroupGetBits(g_ev) & EV_PASS)) { LOGW("DOWNLINK_PAUSED LOS at chunk %u (continue next pass)", c); break; }
                p[0] = ph->id; p[1] = c;
                memcpy(&p[2], &ph->img[c * P3_CHUNK_DATA], P3_CHUNK_DATA);
                if (!radio_send_reliable(P3_T_PHOTO_CHUNK, p, 2 + P3_CHUNK_DATA, 0)) break;
                xEventGroupSetBits(g_ev, EV_ALIVE_DOWN);
            }
            if (c == P3_PHOTO_CHUNKS) {
                LOGI("DOWNLINK_DONE photo=%u", ph->id);
                g_sat.photos_down++;
                ph->used = 0; ph->complete = 0;
                xSemaphoreGive(g_photo_free);                     /* 칸 반납 */
            }
            sent = 1;
        }
    }
}

/* ---------------- 소프트웨어 타이머 ---------------- */
static void sat_hb_cb(TimerHandle_t t)
{
    uint8_t p[5];
    (void)t;
    p[0] = P3_BOARD_ZYBO; p[1] = g_sat.mode;
    p3_put_u16(&p[2], (uint16_t)(ms_now() / 1000));
    p[4] = g_sat.fault_reason;
    link_send(LINK_HC12, P3_T_HEARTBEAT, p, 5);              /* 결함 중에도 계속 나감 (timer task가 최상위) */
}
static void mode_cb(TimerHandle_t t)
{
    uint8_t m = g_sat.mode;
    (void)t;
    link_send(LINK_NUC, P3_T_MODE, &m, 1);
    link_send(LINK_EPS, P3_T_MODE, &m, 1);
}

void app_start(void)
{
    g_sat.mode = P3_MODE_BOOT;
    g_sat.site_deg[0] = 60; g_sat.site_deg[1] = 180; g_sat.site_deg[2] = 300;
    g_alert_q    = xQueueCreate(8, sizeof(alert_msg_t));
    g_power_mbox = xQueueCreate(1, sizeof(power_t));
    g_ev         = xEventGroupCreate();
    g_photo_free = xSemaphoreCreateCounting(PHOTO_SLOTS, PHOTO_SLOTS);
    configASSERT(g_alert_q && g_power_mbox && g_ev && g_photo_free);

    link_hw_init();
    wdt_irq_init();

    xTaskCreate(radio_rx_task,   "RadioRx",    1024, NULL, 5, NULL);
    xTaskCreate(nuc_rx_task,     "NucRx",      1024, NULL, 4, NULL);
    xTaskCreate(alert_task,      "Alert",      1024, NULL, 4, NULL);
    xTaskCreate(supervisor_task, "Supervisor", 1024, NULL, 3, NULL);
    xTaskCreate(eps_rx_task,     "EpsRx",      1024, NULL, 3, NULL);
    xTaskCreate(downlink_task,   "Downlink",   1024, NULL, 2, NULL);
    xTaskCreate(cli_task,        "Cli",        1536, NULL, 1, NULL);
    xTimerStart(xTimerCreate("satHB", pdMS_TO_TICKS(1000), pdTRUE, NULL, sat_hb_cb), 0);
    xTimerStart(xTimerCreate("mode",  pdMS_TO_TICKS(500),  pdTRUE, NULL, mode_cb), 0);
    LOGI("APP_START 7 tasks + 2 timers, PL watchdog armed (0.5 s)");
}
