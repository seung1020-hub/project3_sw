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
        "hc12 at|AT+xx     HC-12 AT test: AT, or AT+RX / AT+P8.. (show reply)\r\n"
        "wdt stop          stop kicking the PL watchdog (expires in 0.5 s)\r\n"
        "cal A|B|C         save current turntable angle as fire site A/B/C\r\n"
        "photos            list stored photos\r\n"
        "auto [N]          auto photo every N s (160x120 JPEG, latest one per pass), 0 = off\r\n"
        "feat [hex]        FreeRTOS features on/off for comparison (1 alert_front 2 mutex 4 count_sem 8 pl_wdt 10 suspend, 1F = all)\r\n"
        "ana               2nd check settings | ana on|off | ana <frames> <flicker> <area_min> <area_max> <window_ms>\r\n"
        "trace [clear]     PL hardware trace: run time per task, task switches\r\n"
        "inv [n]           priority inversion test n times (lock = Mutex if feat bit 2 on)\r\n"
        "race [n]          shared counter test n times (Counting semaphore if feat bit 4 on)\r\n"
        "log 0..3          0=ERR 1=WRN 2=INF 3=DBG\r\n"
        "Buttons: BTN0 fault, BTN1 clear, BTN2 fake fire, BTN3 status | SW0 pass on, SW1 debug log\r\n");
}

static void print_tasks(void)
{
    /* xTaskGetHandle("Supervisor")는 이름(10자)이 configMAX_TASK_NAME_LEN(10)에 걸려 assert로 멈춤 → 저장된 handle 사용 */
    int tn;
    for (tn = TN_RADIO; tn <= TN_TM; tn++) {
        TaskHandle_t h = g_task[tn];
        if (!h) continue;
#if INCLUDE_uxTaskGetStackHighWaterMark
        zprintf("  %-10s stack_free=%lu words\r\n", pcTaskGetName(h), (unsigned long)uxTaskGetStackHighWaterMark(h));
#else
        zprintf("  %-10s running (stack check off in BSP)\r\n", pcTaskGetName(h));
#endif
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
    zprintf("fire        : candidates=%lu confirmed=%lu rejected=%lu  alert_max=%lums  radio_retry=%lu\r\n", (unsigned long)g_sat.cand_count,
            (unsigned long)g_sat.fire_count, (unsigned long)g_sat.reject_count, (unsigned long)g_sat.alert_max_ms, (unsigned long)g_sat.radio_retry);
    zprintf("task wdt    : expired=0x%02lX (bit i = task no. i+1)  fault_detail=%u  suspended_bits=0x%03lX\r\n",
            (unsigned long)wdt_task_expired(), g_sat.fault_detail, (unsigned long)g_sat.suspended);
    zprintf("features    : 0x%02X  ana: %s frames>=%u flicker>=%u area %u..%u window %ums\r\n", g_sat.features, g_ana.enabled ? "on" : "off",
            g_ana.min_frames, g_ana.flick_min, g_ana.area_min, g_ana.area_max, g_ana.window_ms);
}

static void print_trace(void)
{
    static const char *tn[16] = { "other", "RadioRx", "NucRx", "EpsRx", "Alert", "Downlink", "Cli", "Analysis", "Tc",
                                  "Supervisor", "Tm", "timer", "idle", "test1", "test2", "test3" };
    uint32_t total = trace_read(17), i;
    zprintf("---- PL hardware trace (no CPU cost) total=%lu us switches=%lu ----\r\n", (unsigned long)total, (unsigned long)trace_read(16));
    for (i = 0; i < 16; i++) {
        uint32_t us = trace_read((int)i);
        if (us) zprintf("  %2lu %-10s %10lu us  %3lu.%01lu %%\r\n", (unsigned long)i, tn[i], (unsigned long)us,
                        (unsigned long)(total ? (uint64_t)us * 100 / total : 0), (unsigned long)(total ? ((uint64_t)us * 1000 / total) % 10 : 0));
    }
}

/* 'hc12 at' = AT 응답 확인, 'hc12 AT+RX' 같은 다른 AT 명령도 그대로 보냄 (설정 읽기·출력 바꾸기, 12/12) */
static void hc12_at(const char *cmd)
{
    char resp[sizeof(g_at_buf)];
    int i;
    if (!cmd || !strcmp(cmd, "at")) cmd = "AT";
    LOGI("HC12_AT_TEST SET=LOW, sending '%s' (radio paused)", cmd);
    radio_lock_test(1);                                    /* 시험 중에는 다른 task의 무선 송신을 막음 */
    g_at_pause_hb = 1;                                     /* 1초 HB(timer)는 잠금을 안 거치므로 따로 멈춤: 안 하면 AT 명령에 섞여 ERROR */
    hc12_set_pin(0);
    vTaskDelay(pdMS_TO_TICKS(80));
    /* 수신 stream buffer는 RadioRx task만 읽어야 함 (둘이 읽으면 configASSERT로 멈춤) → RadioRx가 응답을 g_at_buf에 모아 줌 */
    g_at_len = 0;
    g_at_mode = 1;
    uartlite_isr_write(UART_HC12_BASE, (const uint8_t *)cmd, (uint32_t)strlen(cmd));
    for (i = 0; i < 8; i++) { vTaskDelay(pdMS_TO_TICKS(100)); alive_self(); }
    g_at_mode = 0;
    memcpy(resp, g_at_buf, g_at_len);
    resp[g_at_len] = 0;
    hc12_set_pin(1);
    vTaskDelay(pdMS_TO_TICKS(80));                         /* SET을 올린 뒤 모듈이 평상 모드로 돌아올 시간 */
    g_at_pause_hb = 0;
    radio_lock_test(0);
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
    else if (!strcmp(a, "fault")) { LOGW("FAULT_INJECT Alert task will loop forever -> watch LD3 within 0.5 s"); g_sat.fault_t0_ms = ms_now(); g_sat.fault_inject = 1; }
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
    else if (!strcmp(a, "hc12")) hc12_at(b);
    else if (!strcmp(a, "wdt") && b && !strcmp(b, "stop")) { LOGW("WDT_STOP: kicking stopped via fault inject"); g_sat.fault_inject = 1; }
    else if (!strcmp(a, "cal") && b && b[0] >= 'A' && b[0] <= 'C') {
        g_sat.site_deg[b[0] - 'A'] = app_orbit_deg();
        LOGI("CAL site %c = %u deg", b[0], g_sat.site_deg[b[0] - 'A']);
    }
    else if (!strcmp(a, "auto")) {                       /* 자동 촬영 간격 (12/12) */
        if (b) g_auto_photo_sec = (uint8_t)atoi(b);
        zprintf("auto photo every %us (0 = off)\r\n", g_auto_photo_sec);
    }
    else if (!strcmp(a, "photos")) {
        int i;
        for (i = 0; i < PHOTO_SLOTS; i++)
            zprintf("slot %d: used=%u complete=%u id=%u chunks=0x%08lX\r\n", i, g_photo[i].used, g_photo[i].complete, g_photo[i].id, (unsigned long)g_photo[i].got_mask);
    }
    else if (!strcmp(a, "log") && b) { g_log_level = atoi(b); zprintf("log level %d\r\n", g_log_level); }
    else if (!strcmp(a, "feat")) { if (b) app_set_features((uint8_t)strtol(b, NULL, 16)); else zprintf("features 0x%02X\r\n", g_sat.features); }
    else if (!strcmp(a, "ana")) {
        if (b && !strcmp(b, "on")) g_ana.enabled = 1;
        else if (b && !strcmp(b, "off")) g_ana.enabled = 0;
        else if (b) {
            char *d = strtok(NULL, " "), *e = strtok(NULL, " "), *f = strtok(NULL, " ");
            g_ana.min_frames = (uint8_t)atoi(b);
            if (c) g_ana.flick_min = (uint8_t)atoi(c);
            if (d) g_ana.area_min = (uint16_t)atoi(d);
            if (e) g_ana.area_max = (uint16_t)atoi(e);
            if (f) g_ana.window_ms = (uint16_t)atoi(f);
        }
        zprintf("ana %s frames>=%u flicker>=%u area %u..%u window %ums\r\n", g_ana.enabled ? "on" : "off", g_ana.min_frames,
                g_ana.flick_min, g_ana.area_min, g_ana.area_max, g_ana.window_ms);
    }
    else if (!strcmp(a, "trace")) { if (b && !strcmp(b, "clear")) { trace_clear(); zprintf("trace cleared\r\n"); } else print_trace(); }
    else if (!strcmp(a, "inv")) app_test_inversion(b ? atoi(b) : 5);
    else if (!strcmp(a, "race")) app_test_race(b ? atoi(b) : 5);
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
        if (edge & 1) { LOGW("BTN0 FAULT_INJECT"); g_sat.fault_t0_ms = ms_now(); g_sat.fault_inject = 1; }
        if (edge & 2) app_clear_safe("BTN1");
        if (edge & 4) { LOGI("BTN2 fake fire"); app_fake_fire(); }
        if (edge & 8) app_print_status();
        /* SW0: 지상국 없이 패스 흉내 (켜면 BEACON, 끄면 LOS) */
        if ((sw ^ prev_sw) & 1) { p3_frame_t f; memset(&f, 0, sizeof(f)); f.type = (sw & 1) ? P3_T_BEACON : P3_T_LOS; app_handle_radio(&f); }
        prev_sw = sw;
        g_log_level = (sw & 2) ? LOG_DBG : (g_log_level == LOG_DBG ? LOG_INF : g_log_level);
        if (g_sat.mode == P3_MODE_BOOT) gpio_rgb(5, (n >> 2) & 1, (n >> 2) & 1, (n >> 2) & 1);
        n++;
        alive(EV_ALIVE_CLI, TN_CLI);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
