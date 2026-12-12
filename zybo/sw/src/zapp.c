/*
 * zapp.c — 위성 OBC 동작 (FreeRTOS task)  v1.1
 *
 *  Task (번호)       우선순위  하는 일                                         FreeRTOS 기능
 *  RadioRx  (1)         5      HC-12 수신: BEACON/LOS/ACK/CMD/PING              stream buffer(ISR→task), ACK → binary semaphore
 *  NucRx    (2)         4      Nucleo 수신: 산불 후보, CAND, 사진 조각, HB        stream buffer, counting semaphore(사진 칸)
 *  Alert    (4)         4      경보 큐 → 무선 신뢰 전송 (결함 주입 대상)         queue(SendToFront), mutex(무선 transaction)
 *  Supervisor (9)    3 (SAFE 6) 100 ms: 감시, 모드, watchdog kick                 vTaskDelayUntil, event group, queue Peek, vTaskPrioritySet
 *  Analysis (7)         3      산불 2차 판단 (CAND 여러 장), 사진 압축            queue, 선점 (계산 중에도 수신·경보 먼저)
 *  Tc       (8)         3      지상 명령 실행, 결과 기록                         queue, message buffer
 *  EpsRx    (3)         3      EPS 전력 상태                                     queue Overwrite (mailbox)
 *  Tm       (10)        2      1초마다 상태 보고(TM)                             vTaskDelayUntil, message buffer
 *  Downlink (5)         2      패스(EV_PASS) 동안 확정 사진 전송, 이어 보내기    event group, counting semaphore, vTaskSuspend(SAFE)
 *  Cli      (6)         1      콘솔 명령, 버튼, LED                              -
 *  (Timer task)         7      위성 HB 1 s, MODE 0.5 s, PL watchdog 처리         software timer, xTimerPendFunctionCallFromISR
 *  ISR: UART Lite x3, PL watchdog 만료 (pl_watchdog.v)
 *  모든 task 전환은 trace hook → PL hardware trace (pl_trace.v)
 */
#include <string.h>
#include "zybo.h"
#include "zjpeg.h"

sat_state_t g_sat;
photo_slot_t g_photo[PHOTO_SLOTS];
static uint8_t s_full_buf[PHOTO_SLOTS][P3_FULL_BYTES];   /* 160x120 RGB565 원본 (칸마다 38.4 KB, DDR) */
static SemaphoreHandle_t s_nack_sem;                      /* 지상국 PHOTO_NACK 도착 */
static volatile uint8_t s_nack_id = 0xFF;
static uint8_t s_nack_map[P3_NACK_BYTES];
SemaphoreHandle_t g_photo_free;
QueueHandle_t g_alert_q, g_power_mbox;
EventGroupHandle_t g_ev;
TaskHandle_t g_task[16];
volatile uint8_t g_at_mode;
char g_at_buf[64];
volatile uint8_t g_at_pause_hb;
volatile uint8_t g_at_len;
ana_param_t g_ana = { 1, 3, 12, 1, 300, 1500 };

typedef struct { uint8_t light_hi, batt, tokens, eclipse; } power_t;
typedef struct { uint8_t cx, cy, pid; uint16_t frame; } fire_cand_t;
typedef struct { uint8_t cx, cy, max; uint16_t cnt, sum, frame; } cand_t;
typedef struct { uint8_t cmd, arg, seq; } tc_t;

static QueueHandle_t s_fire_q, s_cand_q, s_tc_q;
static MessageBufferHandle_t s_tm_mb;
static SemaphoreHandle_t s_tm_mb_lock;
static volatile int s_free_int = PHOTO_SLOTS;   /* P3_FEAT_COUNT_SEM 끔: 보호 없는 정수 (비교용) */

/* 산불 위치 A/B/C 기본 좌표 (가상: 강원 / 경북 / 지리산) — 위도·경도 x 10000 */
static const int32_t s_site_lat[3] = { 377500, 364000, 353000 };
static const int32_t s_site_lon[3] = { 1289000, 1291000, 1277000 };

void alive(EventBits_t bit, int taskno)
{
    xEventGroupSetBits(g_ev, bit);
    wdt_task_kick(taskno);
}

/* 지금 돌고 있는 task가 감시 대상이면 살아 있음 표시 (ACK·잠금 대기처럼 정상적으로 오래 기다릴 때) */
void alive_self(void)
{
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    int tn;
    for (tn = TN_RADIO; tn <= TN_TC; tn++)
        if (g_task[tn] == me) { alive((EventBits_t)1u << tn, tn); return; }   /* EV_ALIVE_xxx = 1 << task 번호 */
}

void tm_post(const uint8_t *rec, uint8_t len)
{
    if (!s_tm_mb) return;
    if (xSemaphoreTake(s_tm_mb_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;   /* 여러 writer → mutex로 한 명씩 */
    xMessageBufferSend(s_tm_mb, rec, len, 0);
    xSemaphoreGive(s_tm_mb_lock);
}

/* ---------------- 모드 ---------------- */
void app_set_mode(uint8_t mode, const char *why)
{
    if (g_sat.mode == mode) return;
    LOGI("MODE %s -> %s (%s)", p3_mode_name(g_sat.mode), p3_mode_name(mode), why);
    g_sat.mode = mode;
    /* LD5: NOMINAL 초록, LOWPWR 파랑, SAFE 빨강 */
    gpio_rgb(5, mode == P3_MODE_SAFE, mode == P3_MODE_NOMINAL, mode == P3_MODE_LOWPWR);
}

static const UBaseType_t s_prio[16] = { 0, 5, 4, 3, 4, 2, 1, 3, 3, 3, 2 };   /* task 번호별 원래 우선순위 */
static uint8_t s_sup_raised;
static const EventBits_t s_alive_bit[16] = {
    0, EV_ALIVE_RADIO, EV_ALIVE_NUC, EV_ALIVE_EPS, EV_ALIVE_ALERT, EV_ALIVE_DOWN, EV_ALIVE_CLI, EV_ALIVE_ANA, EV_ALIVE_TC
};

/* task별 watchdog이 만료된 task 중 우선순위가 가장 높은 것 = 원인 (더 낮은 task는 그 task 때문에 못 돈 것) */
static int find_culprit(void)
{
    uint32_t m = wdt_task_expired();
    int i, best = 0; UBaseType_t bp = 0;
    for (i = 0; i < 8; i++) {
        int tn = TN_RADIO + i;
        if ((m & (1u << i)) && g_task[tn]) {
            UBaseType_t p = s_prio[tn];
            if (!best || p > bp) { best = tn; bp = p; }
        }
    }
    if (!best && g_sat.fault_inject) best = TN_ALERT;      /* 채널이 아직 안 올라왔으면 결함 주입 대상 */
    return best;
}

/* SAFE에서 스케줄링 바꾸기: 원인 task 정지, 사진 송신 정지, 감시 task 우선순위 올림 */
static void safe_reschedule(void)
{
    if (!(g_sat.features & P3_FEAT_SUSPEND)) return;
    if (g_sat.fault_reason == P3_FAULT_WDT && !g_sat.fault_detail) {
        int tn = find_culprit();
        if (tn) {
            g_sat.fault_detail = (uint8_t)tn;
            if (g_task[tn] && g_task[tn] != xTaskGetCurrentTaskHandle() && !(g_sat.suspended & s_alive_bit[tn])) {
                vTaskSuspend(g_task[tn]);
                g_sat.suspended |= s_alive_bit[tn];
                LOGW("SAFE_SUSPEND task %u (stopped task found by PL task watchdog)", tn);
            }
        }
    }
    g_sat.suspended |= EV_ALIVE_DOWN;                     /* Downlink는 안전한 지점에서 스스로 멈춤 */
    if (g_task[TN_SUP] && !s_sup_raised) {
        s_sup_raised = 1;
        vTaskPrioritySet(g_task[TN_SUP], 6);
        LOGI("SAFE_PRIORITY Supervisor 3 -> 6");
    }
}

void app_enter_safe(uint8_t reason)
{
    alert_msg_t m;
    uint8_t rec[3];
    g_sat.fault_reason = reason;
    g_sat.mode = P3_MODE_NOMINAL;          /* set_mode가 로그를 찍도록 */
    app_set_mode(P3_MODE_SAFE, reason == P3_FAULT_WDT ? "PL watchdog" : reason == P3_FAULT_NUC_HB ? "Nucleo heartbeat lost" :
                               reason == P3_FAULT_EPS_HB ? "EPS heartbeat lost" : "ground command");
    if (g_sat.fault_t0_ms) {
        LOGI("FAULT_DETECT_MS %lu (fault inject -> SAFE)", (unsigned long)(ms_now() - g_sat.fault_t0_ms));
        g_sat.fault_t0_ms = 0;
    }
    safe_reschedule();
    rec[0] = TMEV_FAULT; rec[1] = reason; rec[2] = g_sat.fault_detail;
    tm_post(rec, 3);
    m.type = P3_T_SAT_FAULT; m.len = 2; m.p[0] = reason; m.p[1] = g_sat.fault_detail; m.t0 = ms_now();
    if (reason != P3_FAULT_WDT)           /* WDT는 ISR이 이미 보냄 (Alert task가 멈춰 있을 수 있음) */
        xQueueSendToFront(g_alert_q, &m, 0);
}

void app_clear_safe(const char *who)
{
    int tn;
    uint32_t t0 = ms_now();
    g_sat.fault_inject = 0;               /* 결함 주입 해제 → Alert task 루프 탈출 */
    g_sat.fault_reason = 0;
    g_sat.fault_detail = 0;
    EventBits_t was = g_sat.suspended;
    /* 모드를 먼저 NOMINAL로 바꾼 뒤에 task를 깨움 (12/12): 먼저 깨우면 Downlink(우선순위 2)가 Cli보다 먼저 돌며
       아직 SAFE인 것을 보고 스스로 다시 멈춤 → 0.5 s 뒤 PL watchdog → SAFE 반복 */
    g_sat.suspended = 0;
    if (g_task[TN_SUP] && s_sup_raised) { vTaskPrioritySet(g_task[TN_SUP], 3); s_sup_raised = 0; }
    wdt_clear();
    app_set_mode(P3_MODE_NOMINAL, who);
    for (tn = TN_RADIO; tn <= TN_TC; tn++)                /* 멈춘 task 다시 시작 */
        if ((was & s_alive_bit[tn]) && g_task[tn]) {                          /* 멈추지 않은 task면 vTaskResume은 아무 일 안 함 */
            vTaskResume(g_task[tn]);
            LOGI("SAFE_RESUME task %u", tn);
        }
    LOGI("SAFE_CLEARED recover_ms=%lu", (unsigned long)(ms_now() - t0));
}

void app_set_features(uint8_t f)
{
    uint8_t old = g_sat.features;
    g_sat.features = f & P3_FEAT_ALL;
    if ((old ^ g_sat.features) & P3_FEAT_COUNT_SEM) {      /* 사진 칸 관리 방식이 바뀌면 칸을 비우고 다시 셈 */
        int i;
        for (i = 0; i < PHOTO_SLOTS; i++) g_photo[i].used = 0;
        while (xSemaphoreTake(g_photo_free, 0) == pdTRUE) { }
        for (i = 0; i < PHOTO_SLOTS; i++) xSemaphoreGive(g_photo_free);
        s_free_int = PHOTO_SLOTS;
    }
    LOGI("FEATURES 0x%02X alert_front=%d mutex=%d count_sem=%d pl_wdt=%d suspend=%d", g_sat.features,
         !!(f & P3_FEAT_ALERT_FRONT), !!(f & P3_FEAT_MUTEX), !!(f & P3_FEAT_COUNT_SEM), !!(f & P3_FEAT_PL_WDT), !!(f & P3_FEAT_SUSPEND));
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
    m.type = P3_T_ALERT; m.len = 10; m.t0 = ms_now();
    m.p[0] = (uint8_t)('A' + s);
    p3_put_u32(&m.p[1], (uint32_t)lat);
    p3_put_u32(&m.p[5], (uint32_t)lon);
    m.p[9] = photo_id;
    if (g_sat.features & P3_FEAT_ALERT_FRONT) xQueueSendToFront(g_alert_q, &m, 0);   /* 산불 경보는 큐 맨 앞 */
    else xQueueSendToBack(g_alert_q, &m, 0);                                          /* 비교용: 맨 뒤 */
    LOGI("FIRE_ALERT site=%c deg=%u lat=%ld.%04ld lon=%ld.%04ld photo=%u", 'A' + s, deg,
         (long)(lat / 10000), (long)(lat % 10000), (long)(lon / 10000), (long)(lon % 10000), photo_id);
    gpio_rgb(6, 1, 0, 0);
}

void app_fake_fire(void) { make_alert(16, 12, 0); }

/* ---------------- 사진 칸 ---------------- */
static int slot_take(void)
{
    if (g_sat.features & P3_FEAT_COUNT_SEM) return xSemaphoreTake(g_photo_free, 0) == pdTRUE;
    if (s_free_int <= 0) return 0;
    s_free_int--;                                          /* 보호 없음 (비교용) */
    return 1;
}
static void slot_free(photo_slot_t *ph)
{
    ph->used = 0; ph->complete = 0; ph->confirmed = 0; ph->rejected = 0;
    if (g_sat.features & P3_FEAT_COUNT_SEM) xSemaphoreGive(g_photo_free);
    else s_free_int++;
}

static int photo_slot_for(uint8_t id, int create)
{
    int i;
    for (i = 0; i < PHOTO_SLOTS; i++) if (g_photo[i].used && g_photo[i].id == id) return i;
    if (!create) return -1;
    if (!slot_take()) {                                    /* 빈 칸 없음 */
        static uint8_t s_last_drop = 0xFF;                 /* 사진 1장당 1번만 기록 (조각마다 찍으면 수신 task가 밀려 UART가 넘침) */
        if (id != s_last_drop) LOGW("PHOTO_SLOTS_FULL (%d) photo %u dropped -> E-ZYB-PHOTO", PHOTO_SLOTS, id);
        s_last_drop = id;
        return -1;
    }
    for (i = 0; i < PHOTO_SLOTS; i++) if (!g_photo[i].used) {
        memset(&g_photo[i], 0, sizeof(g_photo[i]));
        g_photo[i].used = 1; g_photo[i].id = id;
        return i;
    }
    if (g_sat.features & P3_FEAT_COUNT_SEM) xSemaphoreGive(g_photo_free); else s_free_int++;
    return -1;
}

/* RLE 압축: (개수, 값) 쌍. 원본보다 커지면 압축 안 함 */
static void photo_pack(photo_slot_t *ph)
{
    uint16_t i = 0, o = 0;
    while (i < P3_PHOTO_BYTES) {
        uint8_t v = ph->img[i], n = 1;
        while (i + n < P3_PHOTO_BYTES && ph->img[i + n] == v && n < 255) n++;
        if (o + 2 > P3_PHOTO_BYTES - 1) { o = 0xFFFF; break; }
        ph->comp[o++] = n; ph->comp[o++] = v;
        i = (uint16_t)(i + n);
    }
    if (o != 0xFFFF && o < P3_PHOTO_BYTES) { ph->codec = P3_CODEC_RLE; ph->bytes = o; }
    else { ph->codec = P3_CODEC_RAW; ph->bytes = P3_PHOTO_BYTES; }
    ph->packed = 1;
    LOGI("PHOTO_PACK id=%u %s %u -> %u bytes (%u chunks)", ph->id, ph->codec ? "RLE" : "RAW",
         P3_PHOTO_BYTES, ph->bytes, (unsigned)((ph->bytes + P3_CHUNK_DATA - 1) / P3_CHUNK_DATA));
}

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
    case P3_T_CMD: {
        tc_t c;
        link_send_ack(LINK_HC12, f->type, f->seq);
        if (f->len < 1) break;
        c.cmd = f->payload[0]; c.arg = f->len > 1 ? f->payload[1] : 0; c.seq = f->seq;
        LOGI("GROUND_CMD %u arg=%u", c.cmd, c.arg);
        if (c.cmd == P3_CMD_SAFE_CLEAR) {                  /* 가장 급한 명령: 우선순위 5에서 바로 (TC task가 막혀 있어도) */
            uint8_t rec[4] = { TMEV_CMD, c.cmd, c.seq, 0 };
            app_clear_safe("ground SAFE_CLEAR");
            tm_post(rec, 4);
        } else if (xQueueSend(s_tc_q, &c, 0) != pdPASS) {
            LOGW("TC_QUEUE_FULL cmd %u dropped", c.cmd);
        }
        break;
    }
    case P3_T_PING:
        link_send(LINK_HC12, P3_T_PONG, f->payload, f->len);
        break;
    case P3_T_PHOTO_NACK:                                  /* 12/12: 연달아 보낸 뒤 빠진 조각 목록 */
        if (f->len >= 1 + P3_NACK_BYTES) {
            memcpy(s_nack_map, &f->payload[1], P3_NACK_BYTES);
            s_nack_id = f->payload[0];
            xSemaphoreGive(s_nack_sem);
        }
        break;
    case P3_T_PONG:
        if (f->len >= 4) LOGI("RADIO_PONG rtt=%lums", (unsigned long)(ms_now() - p3_get_u32(f->payload)));
        break;
    default:
        LOGW("RADIO_RX_UNEXPECTED %s", p3_type_name(f->type));
    }
}

void app_handle_nuc(const p3_frame_t *f)
{
    switch (f->type) {
    case P3_T_HEARTBEAT:
        if (!g_sat.nuc_seen) LOGI("NUCLEO_CONNECTED cam=%s %s", (f->payload[4] & 1) ? "OK" : "NONE", (f->payload[4] & 2) ? "(sim image)" : "");
        g_sat.nuc_seen = 1;
        g_sat.nuc_last_hb_ms = ms_now();
        break;
    case P3_T_FIRE: {                                      /* Nucleo 1차 판단: 산불 후보 */
        fire_cand_t fc;
        fc.cx = f->payload[0]; fc.cy = f->payload[1];
        fc.frame = p3_get_u16(&f->payload[3]); fc.pid = f->len >= 6 ? f->payload[5] : 0;
        g_sat.cand_count++;
        LOGI("NUC_CANDIDATE x=%u y=%u red=%u frame=%u photo=%u", fc.cx, fc.cy, f->payload[2], fc.frame, fc.pid);
        if (g_sat.mode != P3_MODE_SAFE && xQueueSend(s_fire_q, &fc, 0) != pdPASS) LOGW("ANA_BUSY candidate dropped");
        break;
    }
    case P3_T_CAND: {                                      /* 2차 판단 재료 */
        cand_t c;
        if (f->len < 9) break;
        c.cx = f->payload[0]; c.cy = f->payload[1]; c.cnt = p3_get_u16(&f->payload[2]);
        c.sum = p3_get_u16(&f->payload[4]); c.max = f->payload[6]; c.frame = p3_get_u16(&f->payload[7]);
        xQueueSend(s_cand_q, &c, 0);                       /* 가득 차면 버림 (오래된 것은 분석 task가 거름) */
        break;
    }
    case P3_T_PHOTO_INFO:
        photo_slot_for(f->payload[0], 1);
        break;
    case P3_T_FULL_CHUNK: {                                /* 12/12: 160x120 원본 조각 (23 B) */
        int s;
        uint16_t idx;
        uint8_t n;
        photo_slot_t *ph;
        if (f->len < 4) break;
        s = photo_slot_for(f->payload[0], 0);
        idx = (uint16_t)((f->payload[1] << 8) | f->payload[2]);
        n = (uint8_t)(f->len - 3);
        if (s < 0) break;
        ph = &g_photo[s];
        if (!ph->full_req || ph->full_rx || idx >= P3_FULL_CHUNKS || (uint32_t)idx * P3_FULL_CHUNK_DATA + n > P3_FULL_BYTES) break;
        if (!ph->full_got) ph->full_t0_ms = ms_now();
        if (!(ph->full_mask[idx >> 3] & (1u << (idx & 7)))) {
            ph->full_mask[idx >> 3] |= (uint8_t)(1u << (idx & 7));
            memcpy(&s_full_buf[s][(uint32_t)idx * P3_FULL_CHUNK_DATA], &f->payload[3], n);
            ph->full_got++;
        }
        if (ph->full_got == P3_FULL_CHUNKS || idx == P3_FULL_CHUNKS - 1) {
            if (ph->full_got + 30 >= P3_FULL_CHUNKS) {      /* 몇 조각 빠지면 그 자리는 0 (JPEG에 점 정도) */
                ph->full_rx = 1;
                LOGI("FULL_PHOTO_RX id=%u %u/%u chunks in %lums", ph->id, ph->full_got, P3_FULL_CHUNKS, (unsigned long)(ms_now() - ph->full_t0_ms));
            } else {
                LOGW("FULL_PHOTO_INCOMPLETE id=%u %u/%u -> send 32x24 instead", ph->id, ph->full_got, P3_FULL_CHUNKS);
                ph->full_req = 0;
            }
        }
        break;
    }
    case P3_T_PHOTO_CHUNK: {
        int s = photo_slot_for(f->payload[0], 1);
        uint8_t idx = f->payload[1];
        if (s < 0 || idx >= P3_PHOTO_CHUNKS) break;
        memcpy(&g_photo[s].img[idx * P3_CHUNK_DATA], &f->payload[2], P3_CHUNK_DATA);
        g_photo[s].got_mask |= (1u << idx);
        if (g_photo[s].got_mask == 0xFFFFFFFFu && !g_photo[s].complete) {
            g_photo[s].complete = 1; g_sat.photos_rx++;
            if (g_photo[s].rejected) { LOGD("PHOTO_DROP id=%u (rejected)", g_photo[s].id); slot_free(&g_photo[s]); }
            else LOGI("PHOTO_STORED id=%u slot=%d %s", g_photo[s].id, s, g_photo[s].confirmed ? "(confirmed)" : "(waiting for 2nd check)");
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
static void rx_loop(link_id_t id, EventBits_t alive_bit, int tn, void (*handler)(const p3_frame_t *))
{
    link_t *l = &g_link[id];
    uint8_t buf[32];
    for (;;) {
        size_t n = xStreamBufferReceive(l->rx_sb, buf, sizeof(buf), pdMS_TO_TICKS(50));
        size_t i;
        if (id == LINK_HC12 && g_at_mode) {                    /* hc12 at 시험: 응답 글자만 모음 (stream buffer는 이 task 하나만 읽음) */
            for (i = 0; i < n; i++)
                if (buf[i] >= 32 && g_at_len < sizeof(g_at_buf) - 1) g_at_buf[g_at_len++] = (char)buf[i];
            alive(alive_bit, tn);
            continue;
        }
        for (i = 0; i < n; i++) {
            int r = p3_parser_feed(&l->parser, buf[i]);
            if (r == 1) { l->rx_frames++; handler(&l->parser.f); }
            else if (r < 0) LOGW("%s_RX_CRC_ERR total=%u (noise, baud, or loose wire) -> E-LINK-CRC", l->name, l->parser.crc_err);
        }
        alive(alive_bit, tn);                                  /* 살아 있음 */
    }
}
static void radio_rx_task(void *a) { (void)a; rx_loop(LINK_HC12, EV_ALIVE_RADIO, TN_RADIO, app_handle_radio); }
static void nuc_rx_task(void *a)   { (void)a; rx_loop(LINK_NUC,  EV_ALIVE_NUC,   TN_NUC,   app_handle_nuc); }
static void eps_rx_task(void *a)   { (void)a; rx_loop(LINK_EPS,  EV_ALIVE_EPS,   TN_EPS,   app_handle_eps); }

static void alert_task(void *a)
{
    alert_msg_t m;
    (void)a;
    for (;;) {
        if (xQueueReceive(g_alert_q, &m, pdMS_TO_TICKS(50)) == pdPASS) {
            if (radio_send_reliable(m.type, m.p, m.len, 1)) {
                uint32_t lat = ms_now() - m.t0;
                if (lat > g_sat.alert_max_ms) g_sat.alert_max_ms = lat;
                g_sat.alerts_sent++;
                LOGI("ALERT_DELIVERED %s latency=%lums (max %lums)", p3_type_name(m.type), (unsigned long)lat, (unsigned long)g_sat.alert_max_ms);
            } else g_sat.alerts_failed++;
            gpio_rgb(6, 0, 0, 0);
        }
        /* ----- 결함 주입: 일부러 무한 루프 (BTN0 / 'fault' / 지상 명령) ----- */
        while (g_sat.fault_inject) { }      /* 이 task(우선순위 4)가 CPU를 붙잡음 → Supervisor(3) 등이 못 돔 */
        alive(EV_ALIVE_ALERT, TN_ALERT);
    }
}

/* 산불 2차 판단: 후보가 오면 window 동안 CAND를 모아 밝기 흔들림·영역 크기로 확정/기각 */
static void analysis_task(void *a)
{
    (void)a;
    for (;;) {
        fire_cand_t fc;
        cand_t c;
        uint32_t t_end, area_sum = 0;
        int n = 0, ok, s;
        uint8_t mx_hi = 0, mx_lo = 255;
        uint16_t mean, mean_hi = 0, mean_lo = 0xFFFF, flick = 0, area = 0;
        uint8_t rec[4];

        alive(EV_ALIVE_ANA, TN_ANA);
        if (xQueueReceive(s_fire_q, &fc, pdMS_TO_TICKS(50)) != pdPASS) continue;

        if (g_ana.enabled) {
            {   /* LOWPWR에서는 Nucleo가 1초에 1장 → 기준 장수(min_frames)가 모이도록 창을 늘림 */
                uint32_t win = g_ana.window_ms;
                uint32_t need = (uint32_t)g_ana.min_frames * 1000u + 500u;
                if (g_sat.mode == P3_MODE_LOWPWR && win < need) win = need;
                t_end = ms_now() + win;
            }
            while ((int32_t)(t_end - ms_now()) > 0 && n < 8) {
                alive(EV_ALIVE_ANA, TN_ANA);
                if (xQueueReceive(s_cand_q, &c, pdMS_TO_TICKS(50)) != pdPASS) continue;
                if ((int16_t)(c.frame - fc.frame) < 0) continue;     /* 이 후보보다 오래된 CAND */
                n++;
                area_sum += c.cnt;
                if (c.max > mx_hi) mx_hi = c.max;
                if (c.max < mx_lo) mx_lo = c.max;
                mean = c.cnt ? (uint16_t)((uint32_t)c.sum * 16u / c.cnt) : 0;   /* 빨간 샘플 평균 밝기 */
                if (mean > mean_hi) mean_hi = mean;
                if (mean < mean_lo) mean_lo = mean;
            }
            area = n ? (uint16_t)(area_sum / (uint32_t)n) : 0;
            flick = n ? (uint16_t)((mx_hi - mx_lo) > (mean_hi - mean_lo) ? (mx_hi - mx_lo) : (mean_hi - mean_lo)) : 0;
            ok = n >= g_ana.min_frames && flick >= g_ana.flick_min && area >= g_ana.area_min && area <= g_ana.area_max;
            LOGI("ANA frames=%d flicker=%u area=%u -> %s (need frames>=%u flicker>=%u area %u..%u)", n, flick, area,
                 ok ? "CONFIRM" : "REJECT", g_ana.min_frames, g_ana.flick_min, g_ana.area_min, g_ana.area_max);
        } else {
            ok = 1;
        }

        s = photo_slot_for(fc.pid, 0);
        rec[0] = TMEV_FIRE; rec[1] = (uint8_t)ok; rec[2] = (uint8_t)n; rec[3] = (uint8_t)(flick > 255 ? 255 : flick);
        tm_post(rec, 4);
        if (ok) {
            g_sat.fire_count++;
            if (g_sat.mode != P3_MODE_SAFE) make_alert(fc.cx, fc.cy, fc.pid);
            if (s >= 0) {
                g_photo[s].confirmed = 1;
                if (!g_photo[s].full_req && g_sat.nuc_seen) {   /* 12/12: 고화질 1장 요청 → Nucleo가 다음 프레임을 160x120으로 */
                    uint8_t cp[2] = { P3_CMD_FULL_PHOTO, fc.pid };
                    g_photo[s].full_req = 1; g_photo[s].full_req_ms = ms_now();
                    link_send(LINK_NUC, P3_T_CMD, cp, 2);
                    LOGI("FULL_PHOTO_REQ id=%u -> Nucleo", fc.pid);
                }
                if (g_photo[s].complete && !g_photo[s].packed) photo_pack(&g_photo[s]);   /* 32x24 대비용 */
            }
        } else {
            g_sat.reject_count++;
            LOGI("FIRE_REJECTED x=%u y=%u photo=%u (no flicker / wrong size = reflection or red object)", fc.cx, fc.cy, fc.pid);
            if (s >= 0) {
                if (g_photo[s].complete) slot_free(&g_photo[s]);
                else g_photo[s].rejected = 1;                  /* 조각이 다 오면 NucRx가 버림 */
            }
        }
    }
}

/* 지상 명령 실행 (SAFE_CLEAR는 RadioRx가 바로 처리) */
static void tc_task(void *a)
{
    (void)a;
    for (;;) {
        tc_t c;
        uint8_t res = 0, rec[4];
        alive(EV_ALIVE_TC, TN_TC);
        if (xQueueReceive(s_tc_q, &c, pdMS_TO_TICKS(50)) != pdPASS) continue;
        switch (c.cmd) {
        case P3_CMD_SAFE_ENTER: app_enter_safe(P3_FAULT_MANUAL); break;
        case P3_CMD_DOWNLINK_REQ:
            if (g_sat.mode == P3_MODE_SAFE) { res = 2; break; }
            { int i; for (i = 0; i < PHOTO_SLOTS; i++) if (g_photo[i].complete && g_photo[i].confirmed) { g_photo[i].used = 1; g_photo[i].next_chunk = 0; } }
            xEventGroupSetBits(g_ev, EV_PASS);
            LOGI("DOWNLINK_REQ: resend stored photos now");
            break;
        case P3_CMD_FAULT_INJECT:
            LOGW("FAULT_INJECT (ground) Alert task will loop forever");
            g_sat.fault_t0_ms = ms_now();
            g_sat.fault_inject = 1;
            break;
        case P3_CMD_FEATURE_SET: app_set_features(c.arg); break;
        default: res = 1; LOGW("TC_UNKNOWN cmd %u", c.cmd); break;
        }
        rec[0] = TMEV_CMD; rec[1] = c.cmd; rec[2] = c.seq; rec[3] = res;
        tm_post(rec, 4);
    }
}

/* 1초마다 상태 보고 (무선 TM만으로 위성 상태를 보게) */
static void tm_task(void *a)
{
    TickType_t last = xTaskGetTickCount();
    (void)a;
    for (;;) {
        uint8_t rec[8], p[P3_TM_LEN], next = 0;
        size_t n;
        int i, used = 0;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
        while ((n = xMessageBufferReceive(s_tm_mb, rec, sizeof(rec), 0)) > 0) {    /* 지난 1초 동안의 사건 */
            if (rec[0] == TMEV_CMD && n >= 4) { g_sat.last_cmd = rec[1]; g_sat.last_cmd_seq = rec[2]; g_sat.last_cmd_res = rec[3]; }
            else if (rec[0] == TMEV_FIRE && n >= 4) LOGD("TM_EV fire %s frames=%u flicker=%u", rec[1] ? "confirm" : "reject", rec[2], rec[3]);
            else if (rec[0] == TMEV_FAULT && n >= 3) LOGD("TM_EV fault reason=%u detail=%u", rec[1], rec[2]);
        }
        for (i = 0; i < PHOTO_SLOTS; i++) if (g_photo[i].used) { used++; if (g_photo[i].next_chunk) next = g_photo[i].next_chunk; }
        memset(p, 0, sizeof(p));
        p[P3_TM_MODE] = g_sat.mode;
        p[P3_TM_BATT] = g_sat.power_batt;
        p[P3_TM_FLAGS] = (uint8_t)((g_sat.power_eclipse ? 1 : 0) | (g_sat.in_pass ? 2 : 0) | (g_sat.nuc_seen ? 4 : 0) | (g_sat.eps_seen ? 8 : 0));
        p[P3_TM_SLOTS] = (uint8_t)used;
        p[P3_TM_FAULT] = g_sat.fault_reason;
        p[P3_TM_FAULT_DETAIL] = g_sat.fault_detail;
        p[P3_TM_LAST_CMD] = g_sat.last_cmd;
        p[P3_TM_LAST_CMD_SEQ] = g_sat.last_cmd_seq;
        p[P3_TM_LAST_CMD_RES] = g_sat.last_cmd_res;
        p[P3_TM_FIRE_COUNT] = (uint8_t)g_sat.fire_count;
        p3_put_u16(&p[P3_TM_RETRY], (uint16_t)g_sat.radio_retry);
        p3_put_u16(&p[P3_TM_CRC_ERR], g_link[LINK_HC12].parser.crc_err);
        p3_put_u16(&p[P3_TM_UPTIME], (uint16_t)(ms_now() / 1000));
        p3_put_u16(&p[P3_TM_ORBIT], app_orbit_deg());
        p3_put_u16(&p[P3_TM_ALERT_MAX], (uint16_t)(g_sat.alert_max_ms > 65535 ? 65535 : g_sat.alert_max_ms));
        p[P3_TM_FEATURES] = g_sat.features;
        p[P3_TM_PHOTO_NEXT] = next;
        radio_send_plain(P3_T_TM, p, P3_TM_LEN);
    }
}

static void supervisor_task(void *a)
{
    TickType_t last = xTaskGetTickCount();
    power_t pw;
    uint32_t warn_nuc = 0, warn_eps = 0;
    (void)a;
    for (;;) {
        EventBits_t b, need;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(100));

        /* 1) 모든 task(SAFE에서 멈춘 task 빼고)가 지난 주기 동안 한 번 이상 돌았나? → 그때만 PL watchdog kick */
        need = EV_ALIVE_ALL & ~g_sat.suspended;
        if (!need) { xEventGroupClearBits(g_ev, EV_ALIVE_ALL); b = 0; wdt_kick(); }      /* 시험 중: 감시 대상 없음 */
        else b = xEventGroupWaitBits(g_ev, need, pdTRUE, pdTRUE, pdMS_TO_TICKS(150));
        if (need && (b & need) == need) wdt_kick();
        else LOGD("WDT_NO_KICK missing alive bits 0x%03lX", (unsigned long)((~b) & need));

        /* SAFE 중 원인 task를 아직 못 찾았으면 다시 (task별 watchdog 채널이 늦게 올라온 경우) */
        if (g_sat.mode == P3_MODE_SAFE && g_sat.fault_reason == P3_FAULT_WDT && !g_sat.fault_detail) safe_reschedule();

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

/* 12/12: 고화질이 다 왔으면 JPEG로 (Downlink task에서: FPU를 쓰므로 vPortTaskUsesFPU 한 task에서만) */
static void photo_jpeg_if_ready(photo_slot_t *ph, int slot)
{
    int q = 10, n = -1;
    uint32_t t0;
    if (!ph->used || !ph->full_rx || ph->full_done) return;
    t0 = ms_now();
    for (;;) {
        n = zjpeg_encode_rgb565(s_full_buf[slot], P3_FULL_W, P3_FULL_H, q, ph->jpeg, (int)sizeof(ph->jpeg));
        if (n > 0 && n - zjpeg_header_len() <= P3_DL_MAX_BYTES) break;
        if (q <= 2) { n = -1; break; }
        q = q > 5 ? q - 3 : 2;                             /* 너무 크면 품질을 낮춰 다시 */
        alive(EV_ALIVE_DOWN, TN_DOWN);
    }
    ph->full_done = 1;
    if (n < 0) { LOGW("PHOTO_JPEG_FAIL id=%u -> send 32x24 instead", ph->id); ph->full_req = 0; return; }
    ph->jpeg_hdr = (uint16_t)zjpeg_header_len();
    ph->bytes = (uint16_t)(n - ph->jpeg_hdr);
    ph->codec = P3_CODEC_JPEG; ph->jpeg_q = (uint8_t)q; ph->packed = 1; ph->dl_started = 0;
    LOGI("PHOTO_JPEG id=%u 160x120 %u B -> %d B (radio %u B, header %u B rebuilt on PC) q=%d in %lums",
         ph->id, P3_FULL_BYTES, n, ph->bytes, ph->jpeg_hdr, q, (unsigned long)(ms_now() - t0));
    if (ph->is_auto) {                                     /* 자동 사진: 새 것이 준비되면 예전 것을 버림 (최신 1장만) */
        int k;
        for (k = 0; k < PHOTO_SLOTS; k++)
            if (k != slot && g_photo[k].used && g_photo[k].is_auto && g_photo[k].full_done) slot_free(&g_photo[k]);
    }
}

static int nack_count(const photo_slot_t *ph, int chunks)
{
    int c, k = 0;
    for (c = 0; c < chunks; c++) if (ph->miss[c >> 3] & (1u << (c & 7))) k++;
    return k;
}

/* 한 장 내려보내기: 빠진 조각을 ACK 없이 연달아 → PHOTO_END → 지상국 NACK(빠진 목록) → 남은 것만 다시.
   조각마다 ACK를 기다리던 방식(약 220 B/s)보다 3배 이상 빠름. LOS면 멈추고 다음 패스에 빠진 것부터 */
static void downlink_photo(photo_slot_t *ph)
{
    const uint8_t *src = ph->codec == P3_CODEC_JPEG ? ph->jpeg + ph->jpeg_hdr : (ph->codec == P3_CODEC_RLE ? ph->comp : ph->img);
    int chunks = (ph->bytes + P3_CHUNK_DATA - 1) / P3_CHUNK_DATA, c, round, t, w;
    uint8_t p[P3_MAX_PAYLOAD];
    uint32_t t0 = ms_now();
    if (chunks > P3_DL_MAX_CHUNKS) chunks = P3_DL_MAX_CHUNKS;
    if (!ph->dl_started) {
        memset(ph->miss, 0, sizeof(ph->miss));
        for (c = 0; c < chunks; c++) ph->miss[c >> 3] |= (uint8_t)(1u << (c & 7));
        ph->dl_started = 1;
    }
    LOGI("DOWNLINK_START photo=%u %s %u B, %d chunks (%d to send)", ph->id,
         ph->codec == P3_CODEC_JPEG ? "JPEG" : ph->codec == P3_CODEC_RLE ? "RLE" : "RAW", ph->bytes, chunks, nack_count(ph, chunks));
    p[0] = ph->id;
    p[1] = ph->codec == P3_CODEC_JPEG ? P3_FULL_W : P3_PHOTO_W;
    p[2] = ph->codec == P3_CODEC_JPEG ? P3_FULL_H : P3_PHOTO_H;
    p[3] = (uint8_t)chunks; p[4] = ph->codec; p3_put_u16(&p[5], ph->bytes); p[7] = ph->jpeg_q;
    radio_send_plain(P3_T_PHOTO_INFO, p, 8);
    for (round = 0; round < 6; round++) {
        int got = 0, left;
        for (c = 0; c < chunks; c++) {
            uint16_t off = (uint16_t)(c * P3_CHUNK_DATA), n = (uint16_t)(ph->bytes - off);
            if (!(ph->miss[c >> 3] & (1u << (c & 7)))) continue;
            if (!(xEventGroupGetBits(g_ev) & EV_PASS)) { LOGW("DOWNLINK_PAUSED LOS photo=%u (%d chunks left, next pass)", ph->id, nack_count(ph, chunks)); return; }
            if (n > P3_CHUNK_DATA) n = P3_CHUNK_DATA;
            p[0] = ph->id; p[1] = (uint8_t)c;
            memcpy(&p[2], &src[off], n);
            radio_send_plain(P3_T_PHOTO_CHUNK, p, (uint8_t)(2 + n));
            alive(EV_ALIVE_DOWN, TN_DOWN);
        }
        for (t = 0; t < 3 && !got; t++) {                   /* END → NACK (최대 3번) */
            xSemaphoreTake(s_nack_sem, 0);
            p[0] = ph->id;
            radio_send_plain(P3_T_PHOTO_END, p, 1);
            for (w = 0; w < 6 && !got; w++) {
                if (xSemaphoreTake(s_nack_sem, pdMS_TO_TICKS(100)) == pdTRUE && s_nack_id == ph->id) got = 1;
                alive(EV_ALIVE_DOWN, TN_DOWN);
            }
        }
        if (!got) { LOGW("DOWNLINK_NO_NACK photo=%u (ground off / radio?) -> retry next pass", ph->id); g_sat.radio_retry++; return; }
        memcpy(ph->miss, s_nack_map, sizeof(ph->miss));
        for (c = chunks; c < P3_DL_MAX_CHUNKS; c++) ph->miss[c >> 3] &= (uint8_t)~(1u << (c & 7));
        left = nack_count(ph, chunks);
        if (!left) {
            LOGI("DOWNLINK_DONE photo=%u %u B in %lums (%d round%s)", ph->id, ph->bytes, (unsigned long)(ms_now() - t0), round + 1, round ? "s" : "");
            g_sat.photos_down++;
            slot_free(ph);                                 /* 칸 반납 */
            return;
        }
        LOGI("DOWNLINK_RESEND photo=%u missing=%d", ph->id, left);
    }
    LOGW("DOWNLINK_GIVEUP photo=%u after 6 rounds (radio noisy?) -> next pass", ph->id);
}

/* 자동 촬영 (12/12): 산불과 상관없이 N초마다 Nucleo에 160x120 1장 요청 → JPEG → 최신 1장만 남김 → 패스마다 1장 내려보냄.
   원본 전송(약 4.8 s) 동안 Nucleo는 촬영을 멈추므로 켜 두면 산불 감지는 거의 쉼 ('auto 0'으로 끔) */
uint8_t g_auto_photo_sec = 5;
static uint32_t s_auto_last_ms, s_auto_sent_pass = 0xFFFFFFFFu;
static uint8_t s_auto_seq;

static void auto_photo_tick(void)
{
    int i, s;
    uint32_t now = ms_now();
    photo_slot_t *ph;
    if (!g_auto_photo_sec || !g_sat.nuc_seen || g_sat.mode == P3_MODE_SAFE) return;
    if (now - s_auto_last_ms < (uint32_t)g_auto_photo_sec * 1000u) return;
    for (i = 0; i < PHOTO_SLOTS; i++)                      /* 아직 원본이 오는 중이면 기다림 */
        if (g_photo[i].used && g_photo[i].is_auto && g_photo[i].full_req && !g_photo[i].full_rx && now - g_photo[i].full_req_ms < 8000) return;
    s_auto_last_ms = now;
    {
        uint8_t id = (uint8_t)(200 + (s_auto_seq++ % 50));   /* 200~249: Nucleo 사진 번호와 구분 */
        uint8_t cp[2] = { P3_CMD_FULL_PHOTO, 0 };
        s = photo_slot_for(id, 1);
        if (s < 0) return;                                 /* 칸이 꽉 참 (산불 사진 우선) */
        ph = &g_photo[s];
        ph->is_auto = 1; ph->complete = 1; ph->confirmed = 1;
        ph->full_req = 1; ph->full_req_ms = now;
        cp[1] = id;
        link_send(LINK_NUC, P3_T_CMD, cp, 2);
        LOGI("AUTO_PHOTO_REQ id=%u (every %us)", id, g_auto_photo_sec);
    }
}

static void downlink_task(void *a)
{
    (void)a;
    vPortTaskUsesFPU();                                    /* JPEG 압축이 float을 씀 (configUSE_TASK_FPU_SUPPORT 1) */
    for (;;) {
        int i, sent = 0;
        EventBits_t b = xEventGroupWaitBits(g_ev, EV_PASS, pdFALSE, pdTRUE, pdMS_TO_TICKS(50));
        alive(EV_ALIVE_DOWN, TN_DOWN);
        if (g_sat.mode == P3_MODE_SAFE && (g_sat.features & P3_FEAT_SUSPEND)) {
            LOGI("DOWNLINK_SUSPENDED (SAFE)");
            vTaskSuspend(NULL);                                /* 무선 잠금을 안 잡은 안전한 지점에서 멈춤 → 해제 때 resume */
            continue;
        }
        for (i = 0; i < PHOTO_SLOTS; i++) photo_jpeg_if_ready(&g_photo[i], i);   /* 패스 전에 미리 압축 */
        auto_photo_tick();
        if (!(b & EV_PASS) || g_sat.mode == P3_MODE_SAFE) continue;
        for (i = 0; i < PHOTO_SLOTS && !sent; i++) {
            photo_slot_t *ph = &g_photo[i];
            if (!ph->used || !ph->complete || !ph->confirmed) continue;
            if (ph->is_auto && s_auto_sent_pass == g_sat.pass_start_ms) continue;   /* 자동 사진은 패스마다 1장만 */
            if (ph->full_req && !ph->full_done) {
                if (ms_now() - ph->full_req_ms < 8000) continue;   /* 고화질 오는 중: 8초까지 기다림 */
                if (ph->is_auto) { LOGW("AUTO_PHOTO_TIMEOUT id=%u (no 160x120 from Nucleo) -> dropped", ph->id); slot_free(ph); continue; }
                LOGW("FULL_PHOTO_TIMEOUT id=%u -> send 32x24", ph->id);
                ph->full_req = 0;
            }
            if (!ph->packed) photo_pack(ph);
            downlink_photo(ph);
            if (ph->is_auto && !ph->used) s_auto_sent_pass = g_sat.pass_start_ms;
            sent = 1;
        }
        if (!sent) vTaskDelay(pdMS_TO_TICKS(100));            /* 패스 중 보낼 사진이 없으면 쉼 (안 쉬면 CPU 독점 → CLI 등 낮은 task 굶음) */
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
    if (g_at_pause_hb) return;                               /* hc12 AT 시험 중 */
    link_send(LINK_HC12, P3_T_HEARTBEAT, p, 5);              /* 결함 중에도 계속 나감 (timer task가 최상위) */
}
static void mode_cb(TimerHandle_t t)
{
    uint8_t m = g_sat.mode;
    (void)t;
    link_send(LINK_NUC, P3_T_MODE, &m, 1);
    link_send(LINK_EPS, P3_T_MODE, &m, 1);
}

static void mk(TaskFunction_t fn, const char *name, uint16_t stack, UBaseType_t prio, int tn)
{
    TaskHandle_t h = NULL;
    xTaskCreate(fn, name, stack, NULL, prio, &h);
    configASSERT(h);
#if (configUSE_TRACE_FACILITY == 1)
    vTaskSetTaskNumber(h, (UBaseType_t)tn);                  /* trace hook이 PL에 쓰는 번호 */
#endif
    g_task[tn] = h;
}

void app_start(void)
{
    g_sat.mode = P3_MODE_BOOT;
    g_sat.features = P3_FEAT_ALL;
    g_sat.site_deg[0] = 60; g_sat.site_deg[1] = 180; g_sat.site_deg[2] = 300;
    g_alert_q    = xQueueCreate(8, sizeof(alert_msg_t));
    g_power_mbox = xQueueCreate(1, sizeof(power_t));
    g_ev         = xEventGroupCreate();
    g_photo_free = xSemaphoreCreateCounting(PHOTO_SLOTS, PHOTO_SLOTS);
    s_fire_q     = xQueueCreate(4, sizeof(fire_cand_t));
    s_cand_q     = xQueueCreate(16, sizeof(cand_t));
    s_tc_q       = xQueueCreate(8, sizeof(tc_t));
    s_tm_mb      = xMessageBufferCreate(128);
    s_tm_mb_lock = xSemaphoreCreateMutex();
    s_nack_sem   = xSemaphoreCreateBinary();
    configASSERT(g_alert_q && g_power_mbox && g_ev && g_photo_free && s_fire_q && s_cand_q && s_tc_q && s_tm_mb && s_tm_mb_lock && s_nack_sem);

    radio_init();
    link_hw_init();
    wdt_irq_init();
    trace_clear();

    mk(radio_rx_task,   "RadioRx",    1024, 5, TN_RADIO);
    mk(nuc_rx_task,     "NucRx",      1024, 4, TN_NUC);
    mk(alert_task,      "Alert",      1024, 4, TN_ALERT);
    mk(supervisor_task, "Supervisor", 1024, 3, TN_SUP);
    mk(analysis_task,   "Analysis",   1536, 3, TN_ANA);
    mk(tc_task,         "Tc",         1024, 3, TN_TC);
    mk(eps_rx_task,     "EpsRx",      1024, 3, TN_EPS);
    mk(tm_task,         "Tm",         1024, 2, TN_TM);
    mk(downlink_task,   "Downlink",   1024, 2, TN_DOWN);
    mk(cli_task,        "Cli",        1536, 1, TN_CLI);

    xTimerStart(xTimerCreate("satHB", pdMS_TO_TICKS(1000), pdTRUE, NULL, sat_hb_cb), 0);
    xTimerStart(xTimerCreate("mode",  pdMS_TO_TICKS(500),  pdTRUE, NULL, mode_cb), 0);
    LOGI("APP_START 10 tasks + 2 timers, PL watchdog armed (0.5 s), features 0x%02X", g_sat.features);
}
