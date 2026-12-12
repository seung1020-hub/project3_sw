/*
 * main.c — Nucleo-F103RB 탑재체(카메라) 펌웨어
 *  리셋 → 부팅 점검(self-test) 출력 → 모드 선택 → FreeRTOS(기본) 또는 super loop(비교용)
 */
#include "board.h"

static void selftest(void)
{
    int i;
    con_printf("\n\n==============================================\n");
    con_printf(" P3 NUCLEO payload fw %s  (%s %s)\n", FW_VERSION, __DATE__, __TIME__);
    con_printf(" console: this port 115200 | Zybo link: USART1 PA9/PA10 115200\n");
    con_printf(" type 'help' for commands\n");
    con_printf("==============================================\n");
    LOGI("BOOT clock=%luHz mode=%s", (unsigned long)SystemCoreClock, g_run_mode == RUN_RTOS ? "FreeRTOS" : "SUPERLOOP");

    /* 카메라 FIFO 데이터 핀 상태 (모두 0 또는 모두 1이면 배선 의심) */
    LOGI("SELFTEST cam_data_pins=0x%02X vsync=%lu", (unsigned)(CAM_DATA_PORT->IDR & 0xFF), (unsigned long)PIN_RD(VSYNC_PORT, VSYNC_PIN));
    if (cam_init() != 0) {
        g_cam.sim = 1;
        LOGW("CAM_FALLBACK_SIM camera not ready -> using fake image so the rest of the system can be tested");
    } else {
        /* VSYNC가 실제로 오는지 0.3초 동안 세기 */
        uint32_t v0 = g_vsync_count;
        vsync_set_callback(NULL); vsync_irq_enable(1);
        delay_ms(300);
        vsync_irq_enable(0);
        i = (int)(g_vsync_count - v0);
        if (i == 0) LOGE("CAM_NO_VSYNC 0 pulses in 300ms on PA0 -> E-NUC-CAM3");
        else LOGI("SELFTEST vsync %d pulses/300ms (~%d fps)", i, i * 10 / 3);
    }
    LOGI("SELFTEST done -> mode %s", g_run_mode == RUN_RTOS ? "FreeRTOS" : "SUPERLOOP");
}

int main(void)
{
    hw_init();
    delay_ms(50);
    g_run_mode = btn_pressed() ? RUN_SUPERLOOP : RUN_RTOS;
    /* selftest를 mutex 생성(log_init, link_init)보다 먼저: FreeRTOS는 스케줄러 시작 전에 객체를 만들면
       BASEPRI로 우선순위 5~15 인터럽트를 막음 → TIM2(millis) 멈춤 → 카메라가 응답하면 cam_init의 delay_ms에서 영원히 멈춤 (12/12) */
    selftest();
    log_init();
    link_init();
    if (g_run_mode == RUN_RTOS) app_rtos_start();
    else app_superloop_run();
    for (;;) { }
}
