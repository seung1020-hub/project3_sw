/* link.c — Zybo와 frame 송수신 (USART1) */
#include "board.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

p3_parser_t g_link_parser;
uint32_t g_link_tx_frames;
static uint8_t s_seq;
static SemaphoreHandle_t s_tx_mutex;   /* 여러 task가 한 UART에 보내므로 mutex로 보호 */

void link_init(void)
{
    p3_parser_init(&g_link_parser);
    if (g_run_mode == RUN_RTOS) s_tx_mutex = xSemaphoreCreateMutex();
}

static void tx_lock(void)   { if (s_tx_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreTake(s_tx_mutex, portMAX_DELAY); }
static void tx_unlock(void) { if (s_tx_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreGive(s_tx_mutex); }

int link_send(uint8_t type, const uint8_t *payload, uint8_t len)
{
    uint8_t buf[P3_MAX_FRAME];
    uint8_t seq;
    size_t n;
    tx_lock();
    seq = ++s_seq;
    n = p3_encode(buf, type, seq, payload, len);
    link_hw_write(buf, (uint32_t)n);
    g_link_tx_frames++;
    tx_unlock();
    if (type != P3_T_HEARTBEAT && type != P3_T_PHOTO_CHUNK)
        LOGD("LINK_TX %s seq=%u len=%u", p3_type_name(type), seq, len);
    return seq;
}

void link_send_ack(uint8_t type, uint8_t seq)
{
    uint8_t p[2] = { type, seq };
    link_send(P3_T_ACK, p, 2);
}
