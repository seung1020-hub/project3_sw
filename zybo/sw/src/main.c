/*
 * main.c — Zybo Z7-20 위성 OBC (FreeRTOS, Vitis freertos10_xilinx)
 *  부팅 → 버전/점검 출력 → 'init' task가 인터럽트 설치 후 app 시작
 *  (Xilinx FreeRTOS port는 스케줄러가 시작돼야 GIC가 준비되므로 init task에서 설치)
 */
#include "zybo.h"
#include "xil_printf.h"

static void init_task(void *arg)
{
    (void)arg;
    app_start();
    vTaskDelete(NULL);
}

int main(void)
{
    xil_printf("\r\n\r\n==============================================\r\n");
    xil_printf(" P3 ZYBO satellite OBC fw %s (%s %s)\r\n", ZFW_VERSION, __DATE__, __TIME__);
    xil_printf(" console 115200 | HC-12 JE1/JE2 9600 | Nucleo JD1/JD2 115200 | EPS JD3/JD4 9600\r\n");
    xil_printf(" LD3 = PL watchdog expired (SAFE). type 'help'\r\n");
    xil_printf("==============================================\r\n");
    log_init();
    xTaskCreate(init_task, "init", 2048, NULL, configMAX_PRIORITIES - 2, NULL);
    vTaskStartScheduler();
    xil_printf("[ZYB][ERR] SCHEDULER_RETURNED (heap too small) -> E-ZYB-FAULT\r\n");
    for (;;) { }
}

/* malloc 실패 / stack overflow hook은 Xilinx FreeRTOS BSP 기본 구현 사용 */
