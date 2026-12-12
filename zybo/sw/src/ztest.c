/* ztest.c — FreeRTOS 적용 효과 비교 시험 (v1.1)
 *  "가끔 생기지만 치명적인 문제 예방" 중 두 가지를 같은 조건에서 켬/끔만 바꿔 N번 반복합니다.
 *   inv  : 우선순위 역전. 낮은 task가 무선 잠금을 잡고 송신하는 중에 중간 task가 CPU를 쓰면,
 *          높은 task(경보)가 얼마나 기다리나?  Mutex(우선순위 상속) ↔ Binary semaphore
 *          → 'feat' 의 P3_FEAT_MUTEX 비트로 고름
 *   race : 공유 값 꼬임. 두 task가 사진 칸 수를 1만 번씩 빼고 더하면 끝 값이 처음과 같은가?
 *          Counting semaphore ↔ 보호 없는 정수  → P3_FEAT_COUNT_SEM 비트로 고름
 *  결과는 로그 한 줄씩 (INV_RESULT, RACE_RESULT) → 보고서 표로 옮김
 */
#include <string.h>
#include "zybo.h"

/* ---------------- 우선순위 역전 ---------------- */
static volatile uint32_t s_inv_t_req, s_inv_t_got;
static SemaphoreHandle_t s_inv_done;

static void spin_ms(uint32_t ms)             /* CPU를 실제로 쓰며 기다림 (송신·계산 흉내) */
{
    TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(ms);
    while ((int32_t)(xTaskGetTickCount() - end) < 0) { }
}

static void inv_low(void *a)      /* 우선순위 1: 무선 잠금 잡고 200 ms 송신 */
{
    (void)a;
    radio_lock_test(1);
    spin_ms(200);
    radio_lock_test(0);
    xSemaphoreGive(s_inv_done);
    vTaskDelete(NULL);
}
static void inv_mid(void *a)      /* 우선순위 3: 잠금과 상관없는 계산 500 ms */
{
    (void)a;
    vTaskDelay(pdMS_TO_TICKS(10));
    spin_ms(500);
    xSemaphoreGive(s_inv_done);
    vTaskDelete(NULL);
}
static void inv_high(void *a)     /* 우선순위 4: 경보 보내려고 잠금 요청 */
{
    (void)a;
    vTaskDelay(pdMS_TO_TICKS(20));
    s_inv_t_req = ms_now();
    radio_lock_test(1);
    s_inv_t_got = ms_now();
    radio_lock_test(0);
    xSemaphoreGive(s_inv_done);
    vTaskDelete(NULL);
}

void app_test_inversion(int n)
{
    int i, k;
    uint32_t sum = 0, mx = 0, miss = 0;
    const uint32_t deadline = 300;           /* 경보가 300 ms 안에 무선을 잡아야 함 */
    EventBits_t save = g_sat.suspended;
    if (!s_inv_done) s_inv_done = xSemaphoreCreateCounting(3, 0);
    g_sat.suspended = EV_ALIVE_ALL;          /* 시험 task가 CPU를 쓰는 동안 watchdog이 SAFE로 가지 않게 */
    LOGI("INV_TEST start n=%d lock=%s (low holds radio 200ms, mid computes 500ms)", n,
         (g_sat.features & P3_FEAT_MUTEX) ? "Mutex" : "BinarySemaphore");
    for (i = 0; i < n; i++) {
        TaskHandle_t h;
        xTaskCreate(inv_low,  "InvL", 512, NULL, 1, &h); (void)h;
        vTaskDelay(pdMS_TO_TICKS(2));
        xTaskCreate(inv_mid,  "InvM", 512, NULL, 3, NULL);
        xTaskCreate(inv_high, "InvH", 512, NULL, 4, NULL);
        for (k = 0; k < 3; k++) xSemaphoreTake(s_inv_done, pdMS_TO_TICKS(3000));
        {
            uint32_t w = s_inv_t_got - s_inv_t_req;
            sum += w; if (w > mx) mx = w; if (w > deadline) miss++;
            LOGI("INV run %d wait=%lums", i + 1, (unsigned long)w);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    g_sat.suspended = save;
    if (g_sat.mode != P3_MODE_SAFE) wdt_clear();
    LOGI("INV_RESULT lock=%s n=%d avg_wait=%lums max_wait=%lums deadline_miss=%lu/%d",
         (g_sat.features & P3_FEAT_MUTEX) ? "Mutex" : "BinarySemaphore", n,
         (unsigned long)(n ? sum / (uint32_t)n : 0), (unsigned long)mx, (unsigned long)miss, n);
}

/* ---------------- 공유 값 꼬임 ---------------- */
static volatile int s_race_val;
static SemaphoreHandle_t s_race_cs, s_race_done;

static void race_worker(void *a)
{
    int dir = (int)(intptr_t)a, i;
    for (i = 0; i < 10000; i++) {
        if (g_sat.features & P3_FEAT_COUNT_SEM) {
            /* counting semaphore: 칸 하나 가져가고(-1) 돌려줌(+1) → 커널이 원자적으로 셈 */
            if (dir < 0) { if (xSemaphoreTake(s_race_cs, pdMS_TO_TICKS(10)) == pdTRUE) xSemaphoreGive(s_race_cs); }
            else { xSemaphoreGive(s_race_cs); xSemaphoreTake(s_race_cs, pdMS_TO_TICKS(10)); }
        } else {
            /* 보호 없는 정수: 읽고 → (잠깐) → 쓰기 사이에 다른 task가 끼어들면 값이 틀어짐 */
            volatile int k; int v = s_race_val;
            for (k = 0; k < 200; k++) { }
            s_race_val = v + dir;
            v = s_race_val;
            for (k = 0; k < 200; k++) { }
            s_race_val = v - dir;
        }
    }
    xSemaphoreGive(s_race_done);
    vTaskDelete(NULL);
}

void app_test_race(int n)
{
    int i, wrong = 0;
    EventBits_t save = g_sat.suspended;
    g_sat.suspended = EV_ALIVE_ALL;
    if (!s_race_done) { s_race_done = xSemaphoreCreateCounting(2, 0); s_race_cs = xSemaphoreCreateCounting(PHOTO_SLOTS * 2, PHOTO_SLOTS); }
    LOGI("RACE_TEST start n=%d counter=%s (2 tasks x 10000 take/give)", n,
         (g_sat.features & P3_FEAT_COUNT_SEM) ? "CountingSemaphore" : "plain int");
    for (i = 0; i < n; i++) {
        int before, after;
        s_race_val = PHOTO_SLOTS;
        before = (g_sat.features & P3_FEAT_COUNT_SEM) ? (int)uxSemaphoreGetCount(s_race_cs) : s_race_val;
        /* 둘 다 만든 뒤에 출발: Cli(우선순위 1)가 RaceA(2)를 만들면 RaceA가 바로 끝까지 돌아 RaceB와 겹치지 않음 (12/12) */
        vTaskSuspendAll();
        xTaskCreate(race_worker, "RaceA", 512, (void *)(intptr_t)-1, 2, NULL);
        xTaskCreate(race_worker, "RaceB", 512, (void *)(intptr_t)1, 2, NULL);
        xTaskResumeAll();
        xSemaphoreTake(s_race_done, pdMS_TO_TICKS(20000));
        xSemaphoreTake(s_race_done, pdMS_TO_TICKS(20000));
        after = (g_sat.features & P3_FEAT_COUNT_SEM) ? (int)uxSemaphoreGetCount(s_race_cs) : s_race_val;
        if (after != before) wrong++;
        LOGI("RACE run %d before=%d after=%d %s", i + 1, before, after, after == before ? "OK" : "WRONG");
    }
    g_sat.suspended = save;
    if (g_sat.mode != P3_MODE_SAFE) wdt_clear();
    LOGI("RACE_RESULT counter=%s n=%d wrong=%d/%d", (g_sat.features & P3_FEAT_COUNT_SEM) ? "CountingSemaphore" : "plain int", n, wrong, n);
}
