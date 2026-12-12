/* hw.c — 클럭, GPIO, UART, 타이머, EXTI (레지스터 직접 제어, HAL 미사용) */
#include "board.h"
#include "FreeRTOS.h"
#include "task.h"
#include "stream_buffer.h"

run_mode_t g_run_mode = RUN_RTOS;

static volatile uint32_t s_ms;
volatile uint32_t g_link_rx_bytes, g_link_rx_overflow, g_link_last_rx_ms;
volatile uint32_t g_vsync_count;
static void (*s_vsync_cb)(void);
static void (*s_done_cb)(void);
static StreamBufferHandle_t s_link_sb;

/* ---------- 링버퍼 (콘솔 RX, super loop 링크 RX) ---------- */
#define RB_SIZE 256
typedef struct { volatile uint16_t h, t; uint8_t b[RB_SIZE]; } rb_t;
static rb_t s_con_rx, s_link_rx;
static int rb_put(rb_t *r, uint8_t c) { uint16_t n = (uint16_t)((r->h + 1) % RB_SIZE); if (n == r->t) return 0; r->b[r->h] = c; r->h = n; return 1; }
static int rb_get(rb_t *r) { int c; if (r->h == r->t) return -1; c = r->b[r->t]; r->t = (uint16_t)((r->t + 1) % RB_SIZE); return c; }

/* ---------- 클럭: HSI 8MHz/2 x16 = 64 MHz ---------- */
static void clock_init(void)
{
    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_1;        /* 2 wait states */
    RCC->CFGR = RCC_CFGR_PLLMULL16 | RCC_CFGR_PPRE1_DIV2;        /* PLL src = HSI/2, APB1 = 32 MHz */
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) { }
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) { }
    SystemCoreClockUpdate();
}

/* GPIO 모드 설정 헬퍼: cnf_mode = 4비트 (CRL/CRH 형식) */
static void gpio_cfg(GPIO_TypeDef *p, int pin, uint32_t cnf_mode)
{
    volatile uint32_t *cr = (pin < 8) ? &p->CRL : &p->CRH;
    int sh = (pin & 7) * 4;
    *cr = (*cr & ~(0xFu << sh)) | (cnf_mode << sh);
}
#define GP_OUT_PP   0x3   /* push-pull 50 MHz */
#define GP_OUT_OD   0x7   /* open-drain 50 MHz */
#define GP_AF_PP    0xB
#define GP_IN_FLOAT 0x4
#define GP_IN_PULL  0x8   /* ODR로 up/down 선택 */

static void gpio_init(void)
{
    int i;
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPCEN | RCC_APB2ENR_AFIOEN | RCC_APB2ENR_USART1EN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN | RCC_APB1ENR_TIM2EN;

    for (i = 0; i < 8; i++) gpio_cfg(GPIOC, i, GP_IN_FLOAT);       /* 카메라 데이터 */
    gpio_cfg(VSYNC_PORT, VSYNC_PIN, GP_IN_FLOAT);
    gpio_cfg(HREF_PORT, HREF_PIN, GP_IN_FLOAT);
    gpio_cfg(WRST_PORT, WRST_PIN, GP_OUT_PP); PIN_HI(WRST_PORT, WRST_PIN);
    gpio_cfg(WEN_PORT,  WEN_PIN,  GP_OUT_PP); PIN_LO(WEN_PORT,  WEN_PIN);
    gpio_cfg(RCLK_PORT, RCLK_PIN, GP_OUT_PP); PIN_HI(RCLK_PORT, RCLK_PIN);
    gpio_cfg(RRST_PORT, RRST_PIN, GP_OUT_PP); PIN_HI(RRST_PORT, RRST_PIN);
    gpio_cfg(OE_PORT,   OE_PIN,   GP_OUT_PP); PIN_LO(OE_PORT,   OE_PIN);   /* 출력 항상 허용 */
    gpio_cfg(SIOC_PORT, SIOC_PIN, GP_OUT_OD); PIN_HI(SIOC_PORT, SIOC_PIN);
    gpio_cfg(SIOD_PORT, SIOD_PIN, GP_OUT_OD); PIN_HI(SIOD_PORT, SIOD_PIN);

    gpio_cfg(LED_PORT, LED_PIN, GP_OUT_PP);
    gpio_cfg(BTN_PORT, BTN_PIN, GP_IN_FLOAT);                         /* 보드에 풀업 있음 */

    gpio_cfg(GPIOA, 9,  GP_AF_PP);  gpio_cfg(GPIOA, 10, GP_IN_PULL); PIN_HI(GPIOA, 10);   /* USART1 */
    gpio_cfg(GPIOA, 2,  GP_AF_PP);  gpio_cfg(GPIOA, 3,  GP_IN_FLOAT);                     /* USART2 */
}

static void uart_init(USART_TypeDef *u, uint32_t pclk, uint32_t baud)
{
    u->BRR = (pclk + baud / 2) / baud;
    u->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;
}

void hw_init(void)
{
    clock_init();
    gpio_init();
    uart_init(USART1, SystemCoreClock, 115200);         /* APB2 = 64 MHz */
    uart_init(USART2, SystemCoreClock / 2, 115200);     /* APB1 = 32 MHz */

    /* TIM2: 1 kHz 인터럽트 → millis() (RTOS/super loop 공통) */
    TIM2->PSC = (uint16_t)(SystemCoreClock / 1000000 - 1);   /* 1 MHz (APB1 x2 = 64 MHz) */
    TIM2->ARR = 999;
    TIM2->DIER = TIM_DIER_UIE;
    TIM2->CR1 = TIM_CR1_CEN;

    /* EXTI0 = PA0 VSYNC 양쪽 에지, EXTI8 = PB8 HREF 양쪽 에지 (FireCamera 방식 캡처) */
    AFIO->EXTICR[0] = (AFIO->EXTICR[0] & ~0xFu) | 0x0;   /* PA */
    AFIO->EXTICR[2] = (AFIO->EXTICR[2] & ~0xFu) | 0x1;   /* EXTI8 = PB */
    EXTI->RTSR |= (1u << 0) | (1u << 8);
    EXTI->FTSR |= (1u << 0) | (1u << 8);
    EXTI->IMR  |= (1u << 0) | (1u << 8);

    /* 인터럽트 우선순위: FreeRTOS FromISR 사용 가능 범위(5~15) */
    NVIC_SetPriority(TIM2_IRQn, 5);
    NVIC_SetPriority(EXTI0_IRQn, 6);     /* VSYNC */
    NVIC_SetPriority(EXTI9_5_IRQn, 6);   /* HREF */
    NVIC_SetPriority(USART1_IRQn, 7);    /* Zybo 링크 */
    NVIC_SetPriority(USART2_IRQn, 8);    /* 콘솔 */
    NVIC_EnableIRQ(TIM2_IRQn);
    NVIC_EnableIRQ(USART1_IRQn);
    NVIC_EnableIRQ(USART2_IRQn);
}

uint32_t millis(void) { return s_ms; }

void delay_ms(uint32_t ms) { uint32_t t0 = s_ms; while ((s_ms - t0) < ms) { } }

void delay_us(uint32_t us)
{
    volatile uint32_t n = us * (SystemCoreClock / 4000000u);   /* 대략 */
    while (n--) { __NOP(); }
}

void led_set(int on) { if (on) PIN_HI(LED_PORT, LED_PIN); else PIN_LO(LED_PORT, LED_PIN); }
int  btn_pressed(void) { return PIN_RD(BTN_PORT, BTN_PIN) == 0; }

/* ---------- 콘솔 ---------- */
void con_putc(char c)
{
    while (!(USART2->SR & USART_SR_TXE)) { }
    USART2->DR = (uint8_t)c;
}
void con_write(const char *s, uint32_t n) { while (n--) { if (*s == '\n') con_putc('\r'); con_putc(*s++); } }
int  con_getc(void) { return rb_get(&s_con_rx); }

/* ---------- 링크 ---------- */
void link_hw_write(const uint8_t *d, uint32_t n)
{
    while (n--) { while (!(USART1->SR & USART_SR_TXE)) { } USART1->DR = *d++; }
    while (!(USART1->SR & USART_SR_TC)) { }
}
int  link_hw_getc(void) { return rb_get(&s_link_rx); }
void link_hw_set_rtos(void *sb) { s_link_sb = (StreamBufferHandle_t)sb; }

/* ---------- VSYNC ---------- */
void vsync_irq_enable(int en)
{
    if (en) { EXTI->PR = (1u << 0) | (1u << 8); NVIC_EnableIRQ(EXTI0_IRQn); NVIC_EnableIRQ(EXTI9_5_IRQn); }
    else { NVIC_DisableIRQ(EXTI0_IRQn); NVIC_DisableIRQ(EXTI9_5_IRQn); }
}
void vsync_set_callback(void (*cb)(void)) { s_vsync_cb = cb; }
void cam_set_done_callback(void (*cb)(void)) { s_done_cb = cb; }

/* ---------- 인터럽트 핸들러 ---------- */
void TIM2_IRQHandler(void)
{
    TIM2->SR = 0;
    s_ms++;
}

void EXTI0_IRQHandler(void)
{
    int level;
    EXTI->PR = 1u << 0;
    level = (int)PIN_RD(VSYNC_PORT, VSYNC_PIN);
    if (level) { g_vsync_count++; if (s_vsync_cb) s_vsync_cb(); }
    if (cam_vsync_isr(level) && s_done_cb) s_done_cb();
}

void EXTI9_5_IRQHandler(void)
{
    if (EXTI->PR & (1u << 8)) {
        EXTI->PR = 1u << 8;
        if (cam_href_isr((int)PIN_RD(HREF_PORT, HREF_PIN)) && s_done_cb) s_done_cb();
    }
}

void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART1->DR;              /* DR 읽기 = 플래그 클리어 */
        if (sr & USART_SR_ORE) g_link_rx_overflow++;
        g_link_rx_bytes++;
        g_link_last_rx_ms = s_ms;
        if (s_link_sb) {
            BaseType_t woken = pdFALSE;
            if (xStreamBufferSendFromISR(s_link_sb, &c, 1, &woken) != 1) g_link_rx_overflow++;
            portYIELD_FROM_ISR(woken);
        } else if (!rb_put(&s_link_rx, c)) {
            g_link_rx_overflow++;
        }
    }
}

void USART2_IRQHandler(void)
{
    uint32_t sr = USART2->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART2->DR;
        rb_put(&s_con_rx, c);
    }
}

/* 고장 시 LED 빠르게 깜빡임 + 콘솔 출력 */
static void fault_blink(const char *what)
{
    int i;
    __disable_irq();
    con_write("\n[NUC][ERR] FATAL ", 18);
    while (*what) con_putc(*what++);
    con_write("\n", 1);
    for (;;) { led_set(1); for (i = 0; i < 200000; i++) __NOP(); led_set(0); for (i = 0; i < 200000; i++) __NOP(); }
}
void HardFault_Handler(void)  { fault_blink("HARDFAULT (bad memory access or stack overflow) -> see docs E-NUC-FAULT"); }
void p3_assert_fail(const char *file, int line) { (void)line; fault_blink(file); }
void vApplicationMallocFailedHook(void) { fault_blink("MALLOC_FAILED (FreeRTOS heap too small)"); }
void vApplicationStackOverflowHook(TaskHandle_t t, char *name) { (void)t; con_write("STACK_OVERFLOW task=", 20); fault_blink(name); }
