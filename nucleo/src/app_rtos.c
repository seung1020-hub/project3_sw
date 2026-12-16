/*
 * app_rtos.c — FreeRTOS 모드 (기본)
 *
 *  Task            우선순위  하는 일                                   FreeRTOS 기능
 *  LinkRxTask         5      Zybo 명령 수신·즉시 처리                  stream buffer (ISR→task)
 *  CaptureTask        4      200 ms마다 촬영 시작, VSYNC 완료 대기     vTaskDelayUntil, notification FromISR, event group 대기
 *  ReportTask         3      보낼 메시지 큐에서 꺼내 Zybo로 송신       queue (산불은 SendToFront), mutex(UART)
 *  ProcessTask        2      FIFO 읽기 → 32x24 → 빨간 점(1차 판단)     notification
 *                            빨간 점이 있으면 CAND(밝기·크기) 매 프레임 + 후보 사진(3초에 한 번)
 *  CliTask            1      디버그 콘솔 명령, LED                     -
 *  (Timer)            6      heartbeat 100 ms, 측정 2 s                software timer (auto-reload)
 *  SAFE·LOWPWR에서 촬영이 멈추면 tickless idle로 tick을 멈추고 잠 (configUSE_TICKLESS_IDLE)
 */
#include <string.h>
#include "board.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "timers.h"
#include "event_groups.h"
#include "stream_buffer.h"
#include "semphr.h"

extern uint8_t g_force_photo, g_test_fire, g_photo_id, g_stream;

typedef struct { uint8_t type, len; uint8_t p[P3_MAX_PAYLOAD]; } out_msg_t;

static TaskHandle_t s_capture, s_process;
static QueueHandle_t s_outq;
static EventGroupHandle_t s_ev;
static StreamBufferHandle_t s_rx_sb;
static TimerHandle_t s_hb_timer, s_meas_timer;
static frame_result_t s_frame;
static SemaphoreHandle_t s_frame_free;   /* Process가 FIFO를 다 쓴 뒤 줌 → Capture가 받아야 다음 촬영 (12/12) */

#define EV_CAM_ENABLED  (1u << 0)   /* NOMINAL/LOWPWR 모드일 때만 촬영 (여러 task가 봄) */
static volatile TickType_t s_burst_until;   /* 빨간 점을 본 뒤 이 시각까지는 LOWPWR여도 빠르게(200 ms) 촬영 */

static void out(uint8_t type, const uint8_t *p, uint8_t len, int urgent)
{
    /* timer 콜백(HB, MEAS)에서는 기다리지 않음 (timer task를 막으면 안 됨) */
    TickType_t wait = (xTaskGetCurrentTaskHandle() == xTimerGetTimerDaemonTaskHandle()) ? 0 : pdMS_TO_TICKS(urgent ? 20 : 50);
    out_msg_t m;
    m.type = type; m.len = len;
    memcpy(m.p, p, len);
    if (urgent) {
        if (xQueueSendToFront(s_outq, &m, wait) != pdPASS) LOGW("OUTQ_FULL urgent %s dropped", p3_type_name(type));
    } else if (xQueueSend(s_outq, &m, wait) != pdPASS) {
        if (type != P3_T_HEARTBEAT) LOGW("OUTQ_FULL %s dropped -> E-NUC-Q", p3_type_name(type));
    }
}

static void vsync_cb(void) { g_meas.vsync_seen++; }

static void frame_done_cb(void)                 /* 한 프레임이 FIFO에 다 들어옴 (VSYNC/HREF ISR) */
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_capture, &woken);
    portYIELD_FROM_ISR(woken);
}

static void hb_cb(TimerHandle_t t)
{
    uint8_t p[5];
    (void)t;
    p[0] = P3_BOARD_NUCLEO; p[1] = g_sat_mode;
    p3_put_u16(&p[2], (uint16_t)(millis() / 1000));
    p[4] = (uint8_t)((g_cam.ok ? 1 : 0) | (g_cam.sim ? 2 : 0) | 0x80 /* RTOS */);
    out(P3_T_HEARTBEAT, p, 5, 0);
}

static void meas_cb(TimerHandle_t t)
{
    uint8_t p[11];
    uint32_t avg = g_meas.cmd_count ? g_meas.cmd_lat_sum / g_meas.cmd_count : 0;
    (void)t;
    p[0] = 0; /* 0 = FreeRTOS */
    p3_put_u16(&p[1], (uint16_t)g_cam.frames_ok);
    p3_put_u16(&p[3], (uint16_t)g_cam.frames_bad);
    p3_put_u16(&p[5], (uint16_t)g_meas.vsync_missed);
    p3_put_u16(&p[7], (uint16_t)g_meas.cmd_lat_max);
    p3_put_u16(&p[9], (uint16_t)avg);
    out(P3_T_MEAS, p, 11, 0);
}

static void link_rx_task(void *arg)
{
    uint8_t c;
    (void)arg;
    for (;;) {
        if (xStreamBufferReceive(s_rx_sb, &c, 1, portMAX_DELAY) == 1) {
            int r = p3_parser_feed(&g_link_parser, c);
            if (r == 1) {
                app_handle_frame(&g_link_parser.f, g_link_last_rx_ms);
                /* 모드가 바뀌면 촬영 허용 bit 갱신 */
                if (g_sat_mode == P3_MODE_SAFE) xEventGroupClearBits(s_ev, EV_CAM_ENABLED);
                else xEventGroupSetBits(s_ev, EV_CAM_ENABLED);
            } else if (r < 0) {
                LOGW("LINK_RX_CRC_ERR total=%u (noise or wrong baud) -> E-LINK-CRC", g_link_parser.crc_err);
            }
        }
    }
}

static void capture_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    (void)arg;
    for (;;) {
        /* SAFE 모드면 여기서 멈춰 기다림 (event group) */
        xEventGroupWaitBits(s_ev, EV_CAM_ENABLED, pdFALSE, pdTRUE, portMAX_DELAY);
        {   /* LOWPWR는 0.5초에 1장 (12/16: 1초 → 0.5초, 회전 중 놓침 줄임). 단, 빨간 점을 보면 2초 동안 200 ms로 (Zybo 2차 판단에 3장 이상 필요, 산불은 금방 지나감) */
            int slow = g_sat_mode == P3_MODE_LOWPWR && (int32_t)(xTaskGetTickCount() - s_burst_until) >= 0;
            vTaskDelayUntil(&last, pdMS_TO_TICKS(slow ? 500 : 200));
        }

        if (g_cam.sim || !g_cam.ok) {
            xTaskNotifyGive(s_process);              /* 가짜 영상 */
            continue;
        }
        /* Process가 이전 프레임(고화질 전송 포함)을 다 쓸 때까지 다음 촬영을 걸지 않음: FIFO가 덮이지 않게 */
        xSemaphoreTake(s_frame_free, portMAX_DELAY);
        ulTaskNotifyTake(pdTRUE, 0);                 /* 남은 알림 비우기 */
        cam_arm();
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(600)) == 0) {   /* 실제 카메라 ~6 fps: 다음 VSYNC + 한 프레임 = 최대 ~330 ms */
            g_cam.timeouts++;
            LOGE("CAM_VSYNC_TIMEOUT no frame in 600ms (check VSYNC=PA0, WEN=PA4, WRST=PB12) -> E-NUC-CAM3");
            xSemaphoreGive(s_frame_free);            /* Process에 안 넘겼으니 직접 돌려줌 */
            continue;
        }
        xTaskNotifyGive(s_process);
    }
}

/* 고화질 원본 160x120 RGB565 = 38400 B를 23 B씩 1670조각 (115200 bps로 약 4.5초).
   큐에 늘 4칸 이상 남겨 heartbeat(100 ms)가 밀리지 않게 함 → Zybo가 NUC_HB_LOST로 SAFE 안 감 */
static void send_full(uint8_t id)
{
    uint8_t p[3 + P3_FULL_CHUNK_DATA];
    uint32_t idx, off = 0, t0 = millis();
    cam_full_begin();
    for (idx = 0; idx < P3_FULL_CHUNKS; idx++) {
        uint32_t n = P3_FULL_BYTES - off;
        if (n > P3_FULL_CHUNK_DATA) n = P3_FULL_CHUNK_DATA;
        p[0] = id; p[1] = (uint8_t)(idx >> 8); p[2] = (uint8_t)idx;
        cam_full_read(&p[3], n);
        off += n;
        while (uxQueueSpacesAvailable(s_outq) < 4) vTaskDelay(1);
        out(P3_T_FULL_CHUNK, p, (uint8_t)(3 + n), 0);
    }
    LOGI("FULL_PHOTO_SENT id=%u %ux%u %lu B in %lu ms", id, P3_FULL_W, P3_FULL_H, (unsigned long)P3_FULL_BYTES, (unsigned long)(millis() - t0));
}

/* 'dump' 명령: 지금 프레임 160x120 RGB565를 USB 콘솔에 hex로 (PC에서 JPEG 화질 확인용, 12/12) */
volatile uint8_t g_dump_req;
static void dump_full(void)
{
    static uint8_t row[P3_FULL_W * 2];
    static char hex[P3_FULL_W * 4 + 1];
    static const char hx[] = "0123456789ABCDEF";
    uint32_t y, i;
    cam_full_begin();
    LOGI("FULL_DUMP_BEGIN w=%u h=%u fmt=RGB565", P3_FULL_W, P3_FULL_H);
    for (y = 0; y < P3_FULL_H; y++) {
        cam_full_read(row, sizeof(row));
        for (i = 0; i < sizeof(row); i++) { hex[i * 2] = hx[row[i] >> 4]; hex[i * 2 + 1] = hx[row[i] & 15]; }
        log_lock();
        con_write("FULLROW ", 8); con_write(hex, sizeof(row) * 2); con_write("\n", 1);
        log_unlock();
    }
    LOGI("FULL_DUMP_END");
}

static void send_photo(const uint8_t *img, uint8_t id)
{
    uint8_t p[P3_MAX_PAYLOAD], i;
    p[0] = id; p[1] = P3_PHOTO_W; p[2] = P3_PHOTO_H; p[3] = P3_PHOTO_CHUNKS;
    out(P3_T_PHOTO_INFO, p, 4, 0);
    for (i = 0; i < P3_PHOTO_CHUNKS; i++) {
        p[0] = id; p[1] = i;
        memcpy(&p[2], img + i * P3_CHUNK_DATA, P3_CHUNK_DATA);
        out(P3_T_PHOTO_CHUNK, p, 2 + P3_CHUNK_DATA, 0);
    }
}

/* 빨간 점이 보이는 프레임마다 Zybo 2차 판단 재료(CAND)를 보냄: 위치, 크기, 밝기 */
static void send_cand(const frame_result_t *f, uint16_t frame_no)
{
    uint8_t p[9];
    uint32_t s = f->red_sum >> 4;                           /* 16으로 나눠 2 B에 맞춤 */
    p[0] = f->cx; p[1] = f->cy;
    p3_put_u16(&p[2], f->red_cnt);
    p3_put_u16(&p[4], (uint16_t)(s > 65535 ? 65535 : s));
    p[6] = f->red_max;
    p3_put_u16(&p[7], frame_no);
    out(P3_T_CAND, p, 9, 0);
}

static void process_task(void *arg)
{
    static uint16_t frame_no;
    TickType_t hold_until = 0;          /* 후보 사진을 보낸 뒤 3초 동안은 CAND만 (지역 변수로 충분) */
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (g_cam.sim || !g_cam.ok) cam_sim_frame(&s_frame, millis());
        else cam_read_frame(&s_frame);
        frame_no++;

        if (g_test_fire) {
            g_test_fire--; s_frame.red_cnt = 99; s_frame.cx = 16; s_frame.cy = 12;   /* 12/12: 6장 → Zybo 2차 판단(3장 이상)까지 통과 */
            s_frame.red_max = (uint8_t)(170 + (frame_no * 41) % 80);      /* 흔들리는 밝기 */
            s_frame.red_sum = (uint32_t)s_frame.red_max * 99;
        }

        if (s_frame.red_cnt >= g_red_pixels_min) {
            LOGD("RED frame=%u cnt=%u at (%u,%u) max=%u", frame_no, s_frame.red_cnt, s_frame.cx, s_frame.cy, s_frame.red_max);
            send_cand(&s_frame, frame_no);
            s_burst_until = xTaskGetTickCount() + pdMS_TO_TICKS(2000);
            if ((int32_t)(xTaskGetTickCount() - hold_until) >= 0) {
                /* 1차 판단: 빨간 점 → 후보 사진. 확정은 Zybo가 CAND 여러 장으로 */
                uint8_t p[6];
                g_photo_id++;
                p[0] = s_frame.cx; p[1] = s_frame.cy; p[2] = (uint8_t)(s_frame.red_cnt > 255 ? 255 : s_frame.red_cnt);
                p3_put_u16(&p[3], frame_no);
                p[5] = g_photo_id;
                out(P3_T_FIRE, p, 6, 1);                       /* 후보 알림은 큐 맨 앞에 */
                send_photo(s_frame.img, g_photo_id);
                LOGI("FIRE_CANDIDATE x=%u y=%u red=%u max=%u photo_id=%u", s_frame.cx, s_frame.cy, s_frame.red_cnt, s_frame.red_max, g_photo_id);
                hold_until = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
            }
        }

        if (g_stream) {                                        /* PC 카메라 튜닝 툴용 연속 전송 */
            LOGI("FRAME no=%u red=%u cx=%u cy=%u sum=%lu max=%u thr=%u,%u,%u", frame_no, s_frame.red_cnt, s_frame.cx, s_frame.cy,
                 (unsigned long)s_frame.red_sum, s_frame.red_max, g_red_min, g_red_margin, g_red_pixels_min);
            photo_print_hex((uint8_t)frame_no, s_frame.img);
        }

        if (g_force_photo) {
            g_force_photo = 0;
            g_photo_id++;
            send_photo(s_frame.img, g_photo_id);
            photo_print_ascii(s_frame.img);
            photo_print_hex(g_photo_id, s_frame.img);
            LOGI("SNAP red_cnt=%u center=(%u,%u) read_ms=%lu", s_frame.red_cnt, s_frame.cx, s_frame.cy, (unsigned long)g_cam.last_read_ms);
            LOGI("PHOTO_SENT id=%u (CAPTURE_NOW)", g_photo_id);
            if (g_cam.ok && !g_cam.sim && g_cam.src_w == P3_FULL_W) send_full(g_photo_id);   /* 같은 프레임 고화질도 */
        }

        if (g_full_req) {                                      /* Zybo가 산불 확정 뒤 요청: 지금 프레임을 고화질로 */
            g_full_req = 0;
            if (g_cam.ok && !g_cam.sim && g_cam.src_w == P3_FULL_W) send_full(g_full_id);
            else LOGW("FULL_PHOTO skipped (camera %s, %ux%u)", g_cam.ok && !g_cam.sim ? "ok" : "off/sim", g_cam.src_w, g_cam.src_h);
        }
        if (g_dump_req) { g_dump_req = 0; if (g_cam.ok && !g_cam.sim && g_cam.src_w == P3_FULL_W) dump_full(); }
        xSemaphoreGive(s_frame_free);                          /* 이 프레임 다 씀 → 다음 촬영 허용 */
    }
}

static void report_task(void *arg)
{
    out_msg_t m;
    (void)arg;
    for (;;) {
        if (xQueueReceive(s_outq, &m, portMAX_DELAY) == pdPASS)
            link_send(m.type, m.p, m.len);
    }
}

static void cli_task(void *arg)
{
    uint32_t n = 0;
    (void)arg;
    for (;;) {
        int c;
        while ((c = con_getc()) >= 0) cli_feed(c);
        /* LED: 평상 1초 깜빡, SAFE 켜짐, 카메라 없음 빠르게 */
        n++;
        if (g_sat_mode == P3_MODE_SAFE) led_set(1);
        else if (!g_cam.ok && !g_cam.sim) led_set((n / 2) & 1);
        else led_set((n / 10) & 1);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void app_print_tasks(void)
{
    con_printf("task stack free (words): LinkRx=%u Capture=%u Process=%u Report=%u Cli=%u heap_free=%u\n",
        (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("LinkRx")),
        (unsigned)uxTaskGetStackHighWaterMark(s_capture),
        (unsigned)uxTaskGetStackHighWaterMark(s_process),
        (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("Report")),
        (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("Cli")),
        (unsigned)xPortGetFreeHeapSize());
}

void app_rtos_start(void)
{
    s_outq   = xQueueCreate(40, sizeof(out_msg_t));
    s_ev     = xEventGroupCreate();
    s_rx_sb  = xStreamBufferCreate(128, 1);
    s_frame_free = xSemaphoreCreateBinary();
    configASSERT(s_frame_free);
    xSemaphoreGive(s_frame_free);
    configASSERT(s_outq && s_ev && s_rx_sb);
    link_hw_set_rtos(s_rx_sb);

    xTaskCreate(link_rx_task, "LinkRx",  384, NULL, 5, NULL);   /* 160: Zybo 데이터 받자마자 STACK_OVERFLOW (12/11 안재원) */
    xTaskCreate(capture_task, "Capture", 256, NULL, 4, &s_capture);   /* 128: LOGE(vsnprintf) 한 번에 STACK_OVERFLOW (12/12) */
    xTaskCreate(report_task,  "Report",  256, NULL, 3, NULL);   /* 160 -> 256 (12/11 안재원) */
    xTaskCreate(process_task, "Process", 256, NULL, 2, &s_process);
    xTaskCreate(cli_task,     "Cli",     256, NULL, 1, NULL);

    s_hb_timer   = xTimerCreate("hb",   pdMS_TO_TICKS(P3_HB_PERIOD_MS), pdTRUE, NULL, hb_cb);
    s_meas_timer = xTimerCreate("meas", pdMS_TO_TICKS(2000), pdTRUE, NULL, meas_cb);
    xTimerStart(s_hb_timer, 0);
    xTimerStart(s_meas_timer, 0);

    xEventGroupSetBits(s_ev, EV_CAM_ENABLED);
    vsync_set_callback(vsync_cb);
    cam_set_done_callback(frame_done_cb);
    vsync_irq_enable(1);

    LOGI("RTOS_START 5 tasks + 2 timers (FreeRTOS mode)");
    vTaskStartScheduler();
    LOGE("SCHEDULER_RETURNED (heap too small) -> E-NUC-FAULT");
    for (;;) { }
}
