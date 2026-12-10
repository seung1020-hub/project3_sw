/* zcli.c — Zybo 디버그 콘솔 (PROG/UART USB 포트, 115200) + 버튼 + LED
 *  Vitis 시리얼 터미널 / PuTTY / Tera Term 에서 'help'
 */
#include <string.h>
#include <stdlib.h>
#include "zybo.h"
#include "xuartps_hw.h"

static char s_line[64];
static int  s_len;

static void help(void)
{
    zprintf("---- ZYBO commands ----\r\n"
        "help              this list\r\n"
        "status            mode, links, counters, power\r\n"
        "tasks             stack free per task, heap free\r\n"
        "fault             inject fault: Alert task loops forever (same as BTN0)\r\n"
        "clear             clear SAFE + watchdog (same as BTN1 or ground button 1)\r\n"
        "fire              fake fire alert to ground (same as BTN2)\r\n"
        "pass on|off       pretend ground BEACON/LOS (test downlink without ground)\r\n"
        "nuc snap|fire|bar on|bar off   command to Nucleo camera\r\n"
        "ping nuc|gnd      round trip test (Nucleo link / radio)\r\n"
        "hc12 at           HC-12 AT test (SET low, send AT, expect OK)\r\n"
        "wdt stop          stop kicking the PL watchdog (expires in 0.5 s)\r\n"
        "cal A|B|C         save current turntable angle as fire site A/B/C\r\n"
        "photos            list stored photos\r\n"
        "log 0..3          0=ERR 1=WRN 2=INF 3=DBG\r\n"
        "Buttons: BTN0 fault, BTN1 clear, BTN2 fake fire, BTN3 status | SW0 pass on, SW1 debug log\r\n");
}

static void print_tasks(void)
{
    const char *names[] = { "RadioRx", "NucRx", "Alert", "Supervisor", "EpsRx", "Downlink", "Cli" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        TaskHandle_t h = xTaskGetHandle(names[i]);
        zprintf("  %-10s stack_free=%lu words\r\n", names[i], h ? (unsigned long)uxTaskGetStackHighWaterMark(h) : 0ul);
    }
    zprintf("  heap_free=%lu bytes\r\n", (unsigned long)xPortGetFreeHeapSize());
}

void app_print_status(void)
{
    int i;
    zprintf("---- ZYBO STATUS (fw %s) ----\r\n", ZFW_VERSION);
    zprintf("mode        : %s  fault=%u  pass=%u  orbit_deg=%u (period %lums)\r\n", p3_mode_name(g_sat.mode), g_sat.fault_reason,
            g_sat.in_pass, app_orbit_deg(), (unsigned long)g_sat.last_pass_period_ms);
    zprintf("watchdog    : expired=%d kicks=%lu expire_count=%lu inject=%u\r\n", wdt_expired(), (unsigned long)g_sat.wdt_kicks,
            (unsigned long)g_sat.wdt_expire_count, g_sat.fault_inject);
    for (i = 0; i < LINK_COUNT; i++) {
        link_t *l = &g_link[i];
        zprintf("link %-5s  : rx_bytes=%lu frames=%lu crc_err=%u overrun=%lu tx=%lu\r\n", l->name, (unsigned long)l->rx_bytes,
                (unsigned long)l->rx_frames, l->parser.crc_err, (unsigned long)l->rx_overrun, (unsigned long)l->tx_frames);
    }
    zprintf("nucleo      : %s   eps: %s\r\n", g_sat.nuc_seen ? "CONNECTED" : "not connected", g_sat.eps_seen ? "CONNECTED" : "not connected");
    zprintf("power       : light=%u batt=%u%% tokens=%u eclipse=%u\r\n", g_sat.power_light_hi, g_sat.power_batt, g_sat.power_tokens, g_sat.power_eclipse);
    zprintf("alerts      : sent=%lu failed=%lu   photos rx=%lu down=%lu free_slots=%lu\r\n", (unsigned long)g_sat.alerts_sent,
            (unsigned long)g_sat.alerts_failed, (unsigned long)g_sat.photos_rx, (unsigned long)g_sat.photos_down,
            (unsigned long)uxSemaphoreGetCount(g_photo_free));
    zprintf("sites (deg) : A=%u B=%u C=%u\r\n", g_sat.site_deg[0], g_sat.site_deg[1], g_sat.site_deg[2]);
}

static void hc12_at(void)
{
    uint8_t c;
    char resp[24];
    int n = 0;
    TickType_t end;
    LOGI("HC12_AT_TEST SET=LOW, sending 'AT' (radio paused)");
    hc12_set_pin(0);
    vTaskDelay(pdMS_TO_TICKS(80));
    xStreamBufferReset(g_link[LINK_HC12].rx_sb);
    uartlite_isr_write(UART_HC12_BASE, (const uint8_t *)"AT", 2);
    end = xTaskGetTickCount() + pdMS_TO_TICKS(500);
    while (xTaskGetTickCount() < end && n < (int)sizeof(resp) - 1) {
        if (xStreamBufferReceive(g_link[LINK_HC12].rx_sb, &c, 1, pdMS_TO_TICKS(50)) == 1 && c >= 32) resp[n++] = (char)c;
    }
    resp[n] = 0;
    hc12_set_pin(1);
    vTaskDelay(pdMS_TO_TICKS(80));
    if (strstr(resp, "OK")) LOGI("HC12_AT_OK reply='%s' (module + wiring JE1/JE2/JE3 good)", resp);
    else LOGE("HC12_AT_FAIL reply='%s' (check VCC 3V3, GND, JE1->RXD, JE2<-TXD, JE3->SET; module baud must be 9600) -> E-RADIO-AT", resp);
}

static void exec(char *l)
{
    char *a = strtok(l, " "), *b = strtok(NULL, " "), *c = strtok(NULL, " ");
    if (!a) return;
    if (!strcmp(a, "help") || !strcmp(a, "?")) help();
    else if (!strcmp(a, "status")) app_print_status();
    else if (!strcmp(a, "tasks")) print_tasks();
    else if (!strcmp(a, "fault")) { LOGW("FAULT_INJECT Alert task will loop forever -> watch LD3 within 0.5 s"); g_sat.fault_inject = 1; }
    else if (!strcmp(a, "clear")) app_clear_safe("console clear");
    else if (!strcmp(a, "fire")) app_fake_fire();
    else if (!strcmp(a, "pass") && b) {
        p3_frame_t f; memset(&f, 0, sizeof(f));
        f.type = strcmp(b, "on") ? P3_T_LOS : P3_T_BEACON; f.seq = 0;
        app_handle_radio(&f);
    }
    else if (!strcmp(a, "nuc") && b) {
        uint8_t p[2] = { 0, 0 };
        if (!strcmp(b, "snap")) p[0] = P3_CMD_CAPTURE_NOW;
        else if (!strcmp(b, "fire")) p[0] = P3_CMD_TEST_FIRE;
        else if (!strcmp(b, "bar")) { p[0] = P3_CMD_CAM_PATTERN; p[1] = (c && !strcmp(c, "on")) ? 1 : 0; }
        if (p[0]) { link_send(LINK_NUC, P3_T_CMD, p, 2); LOGI("CMD to Nucleo sent (watch Nucleo console)"); }
    }
    else if (!strcmp(a, "ping") && b) {
        uint8_t p[4]; p3_put_u32(p, ms_now());
        link_send(strcmp(b, "nuc") ? LINK_HC12 : LINK_NUC, P3_T_PING, p, 4);
        LOGI("PING sent to %s", b);
    }
    else if (!strcmp(a, "hc12")) hc12_at();
    else if (!strcmp(a, "wdt") && b && !strcmp(b, "stop")) { LOGW("WDT_STOP: kicking stopped via fault inject"); g_sat.fault_inject = 1; }
    else if (!strcmp(a, "cal") && b && b[0] >= 'A' && b[0] <= 'C') {
        g_sat.site_deg[b[0] - 'A'] = app_orbit_deg();
        LOGI("CAL site %c = %u deg", b[0], g_sat.site_deg[b[0] - 'A']);
    }
    else if (!strcmp(a, "photos")) {
        int i;
        for (i = 0; i < PHOTO_SLOTS; i++)
            zprintf("slot %d: used=%u complete=%u id=%u chunks=0x%08lX\r\n", i, g_photo[i].used, g_photo[i].complete, g_photo[i].id, (unsigned long)g_photo[i].got_mask);
    }
    else if (!strcmp(a, "log") && b) { g_log_level = atoi(b); zprintf("log level %d\r\n", g_log_level); }
    else zprintf("unknown '%s' (type help)\r\n", a);
}

void cli_task(void *arg)
{
    uint32_t prev_btn = 0, prev_sw = 0, n = 0;
    (void)arg;
    help();
    for (;;) {
        uint32_t btn, sw, edge;
        while (XUartPs_IsReceiveData(STDIN_BASEADDRESS)) {
            char ch = (char)XUartPs_ReadReg(STDIN_BASEADDRESS, XUARTPS_FIFO_OFFSET);
            if (ch == '\r' || ch == '\n') { if (s_len) { s_line[s_len] = 0; zprintf("\r\n"); exec(s_line); s_len = 0; } }
            else if ((ch == 8 || ch == 127) && s_len) s_len--;
            else if (s_len < (int)sizeof(s_line) - 1 && ch >= 32) { s_line[s_len++] = ch; zprintf("%c", ch); }
        }
        btn = gpio_buttons(); sw = gpio_switches();
        edge = btn & ~prev_btn; prev_btn = btn;
        if (edge & 1) { LOGW("BTN0 FAULT_INJECT"); g_sat.fault_inject = 1; }
        if (edge & 2) app_clear_safe("BTN1");
        if (edge & 4) { LOGI("BTN2 fake fire"); app_fake_fire(); }
        if (edge & 8) app_print_status();
        /* SW0: 지상국 없이 패스 흉내 (켜면 BEACON, 끄면 LOS) */
        if ((sw ^ prev_sw) & 1) { p3_frame_t f; memset(&f, 0, sizeof(f)); f.type = (sw & 1) ? P3_T_BEACON : P3_T_LOS; app_handle_radio(&f); }
        prev_sw = sw;
        g_log_level = (sw & 2) ? LOG_DBG : (g_log_level == LOG_DBG ? LOG_INF : g_log_level);
        if (g_sat.mode == P3_MODE_BOOT) gpio_rgb(5, (n >> 2) & 1, (n >> 2) & 1, (n >> 2) & 1);
        n++;
        xEventGroupSetBits(g_ev, EV_ALIVE_CLI);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
