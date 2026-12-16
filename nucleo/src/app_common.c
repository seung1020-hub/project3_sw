/* app_common.c — FreeRTOS 모드와 super loop 모드가 같이 쓰는 처리 */
#include <string.h>
#include "board.h"

meas_t  g_meas;
uint8_t g_sat_mode = P3_MODE_NOMINAL;
uint8_t g_force_photo;          /* 다음 프레임 사진을 무조건 보냄 (CAPTURE_NOW) */
uint8_t g_test_fire;            /* 다음 프레임을 산불로 처리 (TEST_FIRE) */
uint8_t g_photo_id;
uint8_t g_stream;               /* 1 = 매 프레임 사진+빨강 정보를 콘솔로 (PC 카메라 튜닝 툴) */
volatile uint8_t g_full_req, g_full_id;   /* Zybo FULL_PHOTO 요청: 다음 프레임을 160x120 원본으로 (12/12) */

/* 명령 처리: 두 모드 공통. rx_ms = 마지막 바이트가 도착한 시각 */
void app_handle_frame(const p3_frame_t *f, uint32_t rx_ms)
{
    uint32_t lat = millis() - rx_ms;
    g_meas.cmd_count++;
    g_meas.cmd_lat_sum += lat;
    if (lat > g_meas.cmd_lat_max) g_meas.cmd_lat_max = lat;

    switch (f->type) {
    case P3_T_PING: {
        link_send(P3_T_PONG, f->payload, f->len);
        break;
    }
    case P3_T_MODE:
        if (f->len >= 1 && f->payload[0] != g_sat_mode) {
            LOGI("MODE %s -> %s (from Zybo)", p3_mode_name(g_sat_mode), p3_mode_name(f->payload[0]));
            g_sat_mode = f->payload[0];
        }
        break;
    case P3_T_CMD:
        link_send_ack(f->type, f->seq);
        if (f->len < 1) break;
        switch (f->payload[0]) {
        case P3_CMD_CAPTURE_NOW: g_force_photo = 1; LOGI("CMD CAPTURE_NOW"); break;
        case P3_CMD_TEST_FIRE:   g_test_fire = 6;   LOGI("CMD TEST_FIRE (next 6 frames reported as fire)"); break;
        case P3_CMD_CAM_PATTERN: cam_set_colorbar(f->len > 1 ? f->payload[1] : 1); break;
        case P3_CMD_FULL_PHOTO:  g_full_id = f->len > 1 ? f->payload[1] : 0; g_full_req = 1; LOGI("CMD FULL_PHOTO id=%u (next frame 160x120)", g_full_id); break;
        default: LOGW("CMD_UNKNOWN code=%u", f->payload[0]); break;
        }
        break;
    case P3_T_ACK:
    case P3_T_HEARTBEAT:
        break;
    default:
        LOGW("LINK_RX_UNEXPECTED type=0x%02X (%s)", f->type, p3_type_name(f->type));
        break;
    }
}

void photo_print_ascii(const uint8_t *img)
{
    int x, y;
    con_printf("+--------------------------------+\n");
    for (y = 0; y < P3_PHOTO_H; y++) {
        char line[P3_PHOTO_W + 4];
        line[0] = '|';
        for (x = 0; x < P3_PHOTO_W; x++) {
            uint8_t v = img[y * P3_PHOTO_W + x];
            uint8_t r = v & 0xE0, g = (uint8_t)((v << 3) & 0xE0), b = (uint8_t)((v << 6) & 0xC0);
            char c;
            if (r >= 0xA0 && g <= 0x60 && b <= 0x40) c = '#';          /* 빨강 */
            else {
                int lum = (r * 3 + g * 6 + b) / 10;
                c = lum > 180 ? '@' : lum > 120 ? '+' : lum > 60 ? '.' : ' ';
            }
            line[x + 1] = c;
        }
        line[P3_PHOTO_W + 1] = '|'; line[P3_PHOTO_W + 2] = '\n'; line[P3_PHOTO_W + 3] = 0;
        con_printf("%s", line);
    }
    con_printf("+--------------------------------+  (# = red)\n");
}

/* PC 모니터(pc_tools/p3_monitor.py)가 그림으로 그리는 형식 */
void photo_print_hex(uint8_t id, const uint8_t *img)
{
    static const char hx[] = "0123456789ABCDEF";
    char line[P3_PHOTO_W * 2 + 1];
    int x, y;
    con_printf("PHOTO_BEGIN id=%u w=%u h=%u fmt=RGB332\n", id, P3_PHOTO_W, P3_PHOTO_H);
    for (y = 0; y < P3_PHOTO_H; y++) {
        for (x = 0; x < P3_PHOTO_W; x++) {
            uint8_t v = img[y * P3_PHOTO_W + x];
            line[x * 2] = hx[v >> 4]; line[x * 2 + 1] = hx[v & 15];
        }
        line[P3_PHOTO_W * 2] = 0;
        con_printf("PHOTO_ROW %s\n", line);
    }
    con_printf("PHOTO_END id=%u\n", id);
}

void app_print_status(void)
{
    con_printf("---- NUCLEO STATUS (fw %s) ----\n", FW_VERSION);
    con_printf("run_mode   : %s\n", g_run_mode == RUN_RTOS ? "FreeRTOS" : "SUPER LOOP (comparison)");
    con_printf("sat_mode   : %s\n", p3_mode_name(g_sat_mode));
    con_printf("camera     : %s  PID=0x%02X VER=0x%02X  sim=%d colorbar=%d\n",
               g_cam.ok ? "OK" : "NOT FOUND", g_cam.pid, g_cam.ver, g_cam.sim, g_cam.colorbar);
    con_printf("frames     : ok=%lu bad=%lu timeout=%lu rejected=%lu lines=%lu last_read=%lums\n",
               (unsigned long)g_cam.frames_ok, (unsigned long)g_cam.frames_bad, (unsigned long)g_cam.timeouts, (unsigned long)g_cam.rejected, (unsigned long)g_cam.last_lines, (unsigned long)g_cam.last_read_ms);
    { uint16_t ln; int st = cam_debug_state(&ln);
      con_printf("cam_state  : %d lines_now=%u href_pin=%lu vsync_pin=%lu\n", st, ln,
                 (unsigned long)PIN_RD(HREF_PORT, HREF_PIN), (unsigned long)PIN_RD(VSYNC_PORT, VSYNC_PIN)); }
    con_printf("vsync      : total=%lu seen=%lu missed=%lu\n",
               (unsigned long)g_vsync_count, (unsigned long)g_meas.vsync_seen, (unsigned long)g_meas.vsync_missed);
    con_printf("link rx    : bytes=%lu frames=%u crc_err=%u len_err=%u overflow=%lu\n",
               (unsigned long)g_link_rx_bytes, g_link_parser.ok_count, g_link_parser.crc_err, g_link_parser.len_err, (unsigned long)g_link_rx_overflow);
    con_printf("link tx    : frames=%lu\n", (unsigned long)g_link_tx_frames);
    con_printf("cmd latency: n=%lu max=%lums avg=%lums\n", (unsigned long)g_meas.cmd_count, (unsigned long)g_meas.cmd_lat_max,
               (unsigned long)(g_meas.cmd_count ? g_meas.cmd_lat_sum / g_meas.cmd_count : 0));
    con_printf("red thr    : min=%u margin=%u pixels=%u\n", g_red_min, g_red_margin, g_red_pixels_min);
    con_printf("exposure   : %u (%s)\n", g_cam_exp, g_cam_exp ? "fixed" : "auto");
}
