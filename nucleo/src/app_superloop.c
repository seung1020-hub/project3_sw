/*
 * app_superloop.c — 비교용 super loop 모드 (FreeRTOS 없이 같은 기능)
 *  리셋할 때 파란 버튼(B1)을 누르고 있으면 이 모드로 시작합니다.
 *
 *  한 줄씩 차례로 실행하는 구조라서:
 *   - 사진을 읽고 분석하는 동안(수십 ms) VSYNC를 볼 수 없음 → vsync_missed 증가
 *   - 그동안 Zybo 명령도 처리 못 함 → 명령 지연(cmd latency) 증가
 *  같은 측정값을 FreeRTOS 모드와 비교해서 발표의 '당위성' 근거로 씁니다.
 */
#include <string.h>
#include "board.h"

extern uint8_t g_force_photo, g_test_fire, g_photo_id;
static frame_result_t s_frame;

static void send_photo_now(const uint8_t *img, uint8_t id)
{
    uint8_t p[P3_MAX_PAYLOAD], i;
    p[0] = id; p[1] = P3_PHOTO_W; p[2] = P3_PHOTO_H; p[3] = P3_PHOTO_CHUNKS;
    link_send(P3_T_PHOTO_INFO, p, 4);
    for (i = 0; i < P3_PHOTO_CHUNKS; i++) {
        p[0] = id; p[1] = i;
        memcpy(&p[2], img + i * P3_CHUNK_DATA, P3_CHUNK_DATA);
        link_send(P3_T_PHOTO_CHUNK, p, 2 + P3_CHUNK_DATA);
    }
}

void app_superloop_run(void)
{
    uint32_t next_cap = 0, next_hb = 0, next_meas = 0, hold_until = 0;
    uint32_t vs_total_prev = g_vsync_count;
    int vs_prev = PIN_RD(VSYNC_PORT, VSYNC_PIN);
    int red_prev = 0, waiting = 0;
    uint32_t wait_start = 0;
    uint16_t frame_no = 0;

    vsync_set_callback(NULL);     /* ISR는 개수만 셈 (놓친 개수 계산용) */
    vsync_irq_enable(1);
    LOGI("SUPERLOOP_START (comparison mode, no FreeRTOS)");

    for (;;) {
        uint32_t now = millis();
        int c, vs;

        /* 1) VSYNC 폴링 → 캡처 상태 기계 */
        vs = PIN_RD(VSYNC_PORT, VSYNC_PIN);
        if (vs && !vs_prev) {
            uint32_t total = g_vsync_count;
            g_meas.vsync_seen++;
            if (total - vs_total_prev > 1) g_meas.vsync_missed += (total - vs_total_prev - 1);
            vs_total_prev = total;   /* 캡처 자체는 VSYNC/HREF 인터럽트가 함 (12/12), 여기서는 놓친 VSYNC만 셈 */
        }
        vs_prev = vs;

        /* 2) 촬영 시작 */
        if (g_sat_mode != P3_MODE_SAFE && !waiting && (int32_t)(now - next_cap) >= 0) {
            next_cap = now + (g_sat_mode == P3_MODE_LOWPWR ? 500 : 200);   /* 12/16: LOWPWR 1초 → 0.5초 (FreeRTOS와 같게) */
            if (g_cam.ok && !g_cam.sim) { cam_arm(); waiting = 1; wait_start = now; }
            else { cam_sim_frame(&s_frame, now); goto analyze; }
        }
        if (waiting && cam_capture_done()) {
            waiting = 0;
            cam_read_frame(&s_frame);              /* 여기서 수십 ms 동안 다른 일 못 함 */
            goto analyze;
        }
        if (waiting && now - wait_start > 400) {
            waiting = 0; g_cam.timeouts++;
            LOGE("CAM_VSYNC_TIMEOUT (superloop) -> E-NUC-CAM3");
        }
        goto other;

analyze:
        frame_no++;
        if (g_test_fire) { g_test_fire--; s_frame.red_cnt = 99; s_frame.cx = 16; s_frame.cy = 12; }
        if (s_frame.red_cnt >= g_red_pixels_min) {
            {   /* 2차 판단 재료 (FreeRTOS 모드와 같은 메시지) */
                uint8_t q[9]; uint32_t s = s_frame.red_sum >> 4;
                q[0] = s_frame.cx; q[1] = s_frame.cy; p3_put_u16(&q[2], s_frame.red_cnt);
                p3_put_u16(&q[4], (uint16_t)(s > 65535 ? 65535 : s)); q[6] = s_frame.red_max; p3_put_u16(&q[7], frame_no);
                link_send(P3_T_CAND, q, 9);
            }
            (void)red_prev;
            if ((int32_t)(millis() - hold_until) >= 0) {        /* 1차 판단: 빨간 점 → 후보 */
                uint8_t p[6];
                g_photo_id++;
                p[0] = s_frame.cx; p[1] = s_frame.cy; p[2] = (uint8_t)(s_frame.red_cnt > 255 ? 255 : s_frame.red_cnt);
                p3_put_u16(&p[3], frame_no);
                p[5] = g_photo_id;
                link_send(P3_T_FIRE, p, 6);
                send_photo_now(s_frame.img, g_photo_id);  /* 보내는 동안도 다른 일 못 함 */
                LOGI("FIRE_CANDIDATE x=%u y=%u red=%u photo_id=%u (superloop)", s_frame.cx, s_frame.cy, s_frame.red_cnt, g_photo_id);
                hold_until = millis() + 3000;
            }
            red_prev = 1;
        } else red_prev = 0;
        if (g_force_photo) {
            g_force_photo = 0; g_photo_id++;
            send_photo_now(s_frame.img, g_photo_id);
            photo_print_ascii(s_frame.img);
            photo_print_hex(g_photo_id, s_frame.img);
            LOGI("SNAP red_cnt=%u center=(%u,%u) read_ms=%lu", s_frame.red_cnt, s_frame.cx, s_frame.cy, (unsigned long)g_cam.last_read_ms);
        }

other:
        /* 3) Zybo 명령 (폴링) */
        while ((c = link_hw_getc()) >= 0) {
            int r = p3_parser_feed(&g_link_parser, (uint8_t)c);
            if (r == 1) app_handle_frame(&g_link_parser.f, g_link_last_rx_ms);
            else if (r < 0) LOGW("LINK_RX_CRC_ERR total=%u -> E-LINK-CRC", g_link_parser.crc_err);
        }
        /* 4) 콘솔 */
        while ((c = con_getc()) >= 0) cli_feed(c);

        /* 5) heartbeat / 측정 */
        now = millis();
        if ((int32_t)(now - next_hb) >= 0) {
            uint8_t p[5];
            next_hb = now + P3_HB_PERIOD_MS;
            p[0] = P3_BOARD_NUCLEO; p[1] = g_sat_mode; p3_put_u16(&p[2], (uint16_t)(now / 1000));
            p[4] = (uint8_t)((g_cam.ok ? 1 : 0) | (g_cam.sim ? 2 : 0));
            link_send(P3_T_HEARTBEAT, p, 5);
            led_set((now / 125) & 1);              /* super loop 모드: 빠른 깜빡임 */
        }
        if ((int32_t)(now - next_meas) >= 0) {
            uint8_t p[11];
            uint32_t avg = g_meas.cmd_count ? g_meas.cmd_lat_sum / g_meas.cmd_count : 0;
            next_meas = now + 2000;
            p[0] = 1; /* 1 = super loop */
            p3_put_u16(&p[1], (uint16_t)g_cam.frames_ok); p3_put_u16(&p[3], (uint16_t)g_cam.frames_bad);
            p3_put_u16(&p[5], (uint16_t)g_meas.vsync_missed); p3_put_u16(&p[7], (uint16_t)g_meas.cmd_lat_max);
            p3_put_u16(&p[9], (uint16_t)avg);
            link_send(P3_T_MEAS, p, 11);
        }
    }
}
