/* log.c — 콘솔 로그 (한 줄 형식: [NUC][INF][t=12345] message) */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

int g_log_level = LOG_INF;
static SemaphoreHandle_t s_log_mutex;          /* 여러 task가 동시에 찍어도 줄이 섞이지 않게 */
static const char *const s_lv[] = { "ERR", "WRN", "INF", "DBG" };

void log_init(void)
{
    if (g_run_mode == RUN_RTOS) s_log_mutex = xSemaphoreCreateMutex();
}

void log_lock(void)
{
    if (s_log_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        xSemaphoreTake(s_log_mutex, portMAX_DELAY);
}
void log_unlock(void)
{
    if (s_log_mutex && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        xSemaphoreGive(s_log_mutex);
}

static void vout(const char *prefix, const char *fmt, va_list ap, int nl)
{
    char buf[160];
    int n = 0;
    if (prefix) n = snprintf(buf, sizeof(buf), "%s", prefix);
    n += vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1, fmt, ap);
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    if (nl) buf[n++] = '\n';
    log_lock();
    con_write(buf, (uint32_t)n);
    log_unlock();
}

void p3_logf(int level, const char *fmt, ...)
{
    char pre[32];
    va_list ap;
    if (level > g_log_level) return;
    snprintf(pre, sizeof(pre), "[NUC][%s][t=%lu] ", s_lv[level], (unsigned long)millis());
    va_start(ap, fmt);
    vout(pre, fmt, ap, 1);
    va_end(ap);
}

void con_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vout(NULL, fmt, ap, 0);
    va_end(ap);
}
