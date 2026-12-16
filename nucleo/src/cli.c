/* cli.c — 디버그 콘솔 명령 (ST-LINK 가상 COM 포트, 115200)
 *  시리얼 모니터에서 'help' 입력 → 명령 목록
 */
#include <string.h>
#include <stdlib.h>
#include "board.h"

extern uint8_t g_force_photo, g_test_fire, g_stream;
void app_print_tasks(void);

static char s_line[64];
static uint8_t s_len;

static void help(void)
{
    con_printf(
        "---- NUCLEO commands ----\n"
        "help                 this list\n"
        "status               all counters (camera, link, latency)\n"
        "tasks                FreeRTOS stack/heap free (RTOS mode only)\n"
        "cam                  re-init camera (SCCB check)\n"
        "cam bar on|off       camera built-in color bar test pattern\n"
        "cam qvga|qqvga       camera 320x240 (default) or 160x120\n"
        "cam sim on|off       fake image without camera\n"
        "snap                 take one photo, print ASCII + PHOTO hex\n"
        "stream on|off        every frame: FRAME line + PHOTO hex (PC camera tuner)\n"
        "thr <min> <margin> [pixels]  red detection threshold (now %u %u %u)\n"
        "fire                 next frame reported as fire (test Zybo path)\n"
        "ping                 send PING to Zybo (Zybo answers PONG)\n"
        "exp <0..255>         camera exposure: 0 = auto, 1..255 = fixed (now %u). Lower = only lit LEDs visible\n"
        "reg r <hex>          read camera register\n"
        "reg w <hex> <hex>    write camera register\n"
        "log <0..3>           0=ERR 1=WRN 2=INF 3=DBG (now %d)\n"
        "meas reset           clear latency/vsync counters\n"
        "Mode: hold blue button B1 while pressing reset -> SUPER LOOP mode\n",
        g_red_min, g_red_margin, g_red_pixels_min, g_cam_exp, g_log_level);
}

static void exec(char *l)
{
    char *a = strtok(l, " "), *b = strtok(NULL, " "), *c = strtok(NULL, " "), *d = strtok(NULL, " ");
    if (!a) return;
    if (!strcmp(a, "help") || !strcmp(a, "?")) help();
    else if (!strcmp(a, "status")) app_print_status();
    else if (!strcmp(a, "tasks")) { if (g_run_mode == RUN_RTOS) app_print_tasks(); else con_printf("super loop mode: no tasks\n"); }
    else if (!strcmp(a, "cam")) {
        if (!b) cam_init();
        else if (!strcmp(b, "bar")) cam_set_colorbar(c && !strcmp(c, "on"));
        else if (!strcmp(b, "qvga") || !strcmp(b, "qqvga")) { if (cam_set_profile(!strcmp(b, "qvga"))) LOGE("CAM_PROFILE_FAIL"); }
        else if (!strcmp(b, "sim")) { g_cam.sim = (c && !strcmp(c, "on")); LOGI("CAM_SIM %s", g_cam.sim ? "ON (fake image)" : "OFF"); }
        else con_printf("usage: cam | cam bar on|off | cam qvga|qqvga | cam sim on|off\n");
    }
    else if (!strcmp(a, "dump")) { extern volatile uint8_t g_dump_req; g_dump_req = 1; con_printf("dump requested (next frame 160x120 RGB565 hex)\n"); }
    else if (!strcmp(a, "snap")) { g_force_photo = 1; con_printf("snap requested (next frame)\n"); }
    else if (!strcmp(a, "stream")) { g_stream = (b && !strcmp(b, "on")); LOGI("STREAM %s", g_stream ? "ON" : "OFF"); }
    else if (!strcmp(a, "exp") && b) {
        int e = atoi(b); if (e < 0) e = 0; if (e > 255) e = 255;
        con_printf("exposure <= %d (%s) %s\n", e, e ? "fixed" : "auto", cam_set_exposure((uint8_t)e) ? "NO ACK" : "ok");
    }
    else if (!strcmp(a, "thr")) {
        if (b && c) { g_red_min = (uint8_t)atoi(b); g_red_margin = (uint8_t)atoi(c); if (d) g_red_pixels_min = (uint16_t)atoi(d); }
        con_printf("thr min=%u margin=%u pixels=%u\n", g_red_min, g_red_margin, g_red_pixels_min);
    }
    else if (!strcmp(a, "fire")) { g_test_fire = 6; con_printf("test fire armed (6 frames)\n"); }
    else if (!strcmp(a, "ping")) { uint8_t p[4]; p3_put_u32(p, millis()); link_send(P3_T_PING, p, 4); con_printf("PING sent to Zybo (watch Zybo console)\n"); }
    else if (!strcmp(a, "reg") && b && c) {
        uint8_t r = (uint8_t)strtol(c, NULL, 16), v;
        if (!strcmp(b, "r")) { if (sccb_read(r, &v)) con_printf("reg 0x%02X: NO ACK\n", r); else con_printf("reg 0x%02X = 0x%02X\n", r, v); }
        else if (!strcmp(b, "w") && d) { v = (uint8_t)strtol(d, NULL, 16); con_printf("reg 0x%02X <= 0x%02X %s\n", r, v, sccb_write(r, v) ? "NO ACK" : "ok"); }
    }
    else if (!strcmp(a, "log") && b) { g_log_level = atoi(b); con_printf("log level %d\n", g_log_level); }
    else if (!strcmp(a, "meas") && b && !strcmp(b, "reset")) { memset(&g_meas, 0, sizeof(g_meas)); con_printf("meas cleared\n"); }
    else con_printf("unknown command '%s' (type help)\n", a);
}

void cli_feed(int ch)
{
    if (ch == '\r' || ch == '\n') {
        if (s_len) { s_line[s_len] = 0; con_printf("\n"); exec(s_line); s_len = 0; }
        return;
    }
    if (ch == 8 || ch == 127) { if (s_len) s_len--; return; }
    if (s_len < sizeof(s_line) - 1) { s_line[s_len++] = (char)ch; con_putc((char)ch); }
}
