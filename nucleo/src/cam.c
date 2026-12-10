/*
 * cam.c — OV7670 + AL422B FIFO 카메라
 *
 *  1) SCCB(=I2C 비슷한 방식)로 카메라 레지스터 설정: QVGA 320x240, RGB565
 *  2) VSYNC 인터럽트로 FIFO 쓰기 제어
 *       ARMED  --VSYNC--> WRST 펄스 + WEN=1 (한 프레임 쓰기 시작)
 *       WRITING--VSYNC--> WEN=0 (한 프레임이 FIFO에 다 들어감) → DONE
 *  3) FIFO를 처음부터 읽으면서 10x10 블록마다 대표 픽셀 1개 → 32x24 사진 (RGB332)
 *     빨강 판정은 블록 안 픽셀 여러 개로 함 (작은 LED도 놓치지 않게)
 */
#include <string.h>
#include "board.h"

cam_state_t g_cam;
uint8_t  g_red_min = 150, g_red_margin = 60;
uint16_t g_red_pixels_min = 1;

#define OV7670_ADDR_W 0x42
#define OV7670_ADDR_R 0x43

/* ---------------- SCCB (소프트웨어) ---------------- */
static void sccb_delay(void) { delay_us(5); }
static void sda_hi(void) { PIN_HI(SIOD_PORT, SIOD_PIN); }
static void sda_lo(void) { PIN_LO(SIOD_PORT, SIOD_PIN); }
static void scl_hi(void) { PIN_HI(SIOC_PORT, SIOC_PIN); }
static void scl_lo(void) { PIN_LO(SIOC_PORT, SIOC_PIN); }
static int  sda_rd(void) { return (int)PIN_RD(SIOD_PORT, SIOD_PIN); }

static void sccb_start(void) { sda_hi(); scl_hi(); sccb_delay(); sda_lo(); sccb_delay(); scl_lo(); sccb_delay(); }
static void sccb_stop(void)  { sda_lo(); sccb_delay(); scl_hi(); sccb_delay(); sda_hi(); sccb_delay(); }

/* 0 = ACK 받음 */
static int sccb_write_byte(uint8_t b)
{
    int i, ack;
    for (i = 0; i < 8; i++) {
        if (b & 0x80) sda_hi(); else sda_lo();
        b <<= 1;
        sccb_delay(); scl_hi(); sccb_delay(); scl_lo();
    }
    sda_hi(); sccb_delay(); scl_hi(); sccb_delay();
    ack = sda_rd();               /* 0 = ACK */
    scl_lo(); sccb_delay();
    return ack;
}

static uint8_t sccb_read_byte(void)
{
    int i; uint8_t b = 0;
    sda_hi();
    for (i = 0; i < 8; i++) {
        sccb_delay(); scl_hi(); sccb_delay();
        b = (uint8_t)((b << 1) | sda_rd());
        scl_lo();
    }
    sda_hi(); sccb_delay(); scl_hi(); sccb_delay(); scl_lo(); sccb_delay();   /* NACK */
    return b;
}

int sccb_write(uint8_t reg, uint8_t val)
{
    int e = 0;
    sccb_start();
    e |= sccb_write_byte(OV7670_ADDR_W);
    e |= sccb_write_byte(reg);
    e |= sccb_write_byte(val);
    sccb_stop();
    return e;
}

int sccb_read(uint8_t reg, uint8_t *val)
{
    int e = 0;
    sccb_start();
    e |= sccb_write_byte(OV7670_ADDR_W);
    e |= sccb_write_byte(reg);
    sccb_stop();
    sccb_start();
    e |= sccb_write_byte(OV7670_ADDR_R);
    *val = sccb_read_byte();
    sccb_stop();
    return e;
}

/* ---------------- 레지스터 표 (QVGA RGB565) ---------------- */
static const uint8_t s_regs[][2] = {
    {0x11, 0x01},   /* CLKRC: 입력 클럭 /2 (프레임 느리게 → 안정) */
    {0x12, 0x14},   /* COM7: QVGA + RGB */
    {0x40, 0xD0},   /* COM15: RGB565, 0..255 전체 범위 */
    {0x8C, 0x00},   /* RGB444 끔 */
    {0x3A, 0x04},   /* TSLB */
    {0x0C, 0x04},   /* COM3: 스케일링 허용 */
    {0x3E, 0x19},   /* COM14 */
    {0x70, 0x3A}, {0x71, 0x35}, {0x72, 0x11}, {0x73, 0xF1}, {0xA2, 0x02},
    {0x17, 0x14}, {0x18, 0x02}, {0x32, 0xA4},   /* 가로 창 */
    {0x19, 0x03}, {0x1A, 0x7B}, {0x03, 0x0A},   /* 세로 창 */
    {0x13, 0xE7},   /* COM8: AGC, AWB, AEC 자동 */
    {0x14, 0x18},   /* COM9: AGC 최대 4x */
    {0x3D, 0xC0},   /* COM13: gamma, UV 자동 */
    {0x4F, 0xB3}, {0x50, 0xB3}, {0x51, 0x00}, {0x52, 0x3D}, {0x53, 0xA7}, {0x54, 0xE4}, {0x58, 0x9E},  /* 색 행렬 */
    {0x42, 0x00},   /* COM17: 컬러바 끔 */
};

int cam_init(void)
{
    uint32_t i;
    uint8_t pid = 0, ver = 0;
    g_cam.ok = 0;
    PIN_LO(WEN_PORT, WEN_PIN);
    PIN_LO(OE_PORT, OE_PIN);

    if (sccb_read(0x0A, &pid) || sccb_read(0x0B, &ver)) {
        LOGE("CAM_SCCB_NO_ACK camera did not answer on SIOC=PB10/SIOD=PB11 (check 3V3, GND, pull-ups) -> E-NUC-CAM1");
        return -1;
    }
    g_cam.pid = pid; g_cam.ver = ver;
    if (pid != 0x76) {
        LOGE("CAM_WRONG_ID PID=0x%02X VER=0x%02X (expect 0x76 0x73) -> E-NUC-CAM2", pid, ver);
        return -2;
    }
    if (sccb_write(0x12, 0x80)) { LOGE("CAM_RESET_FAIL -> E-NUC-CAM1"); return -1; }
    delay_ms(100);
    for (i = 0; i < sizeof(s_regs) / 2; i++) {
        if (sccb_write(s_regs[i][0], s_regs[i][1])) {
            LOGE("CAM_REG_WRITE_FAIL reg=0x%02X -> E-NUC-CAM1", s_regs[i][0]);
            return -3;
        }
        delay_us(300);
    }
    g_cam.ok = 1;
    LOGI("CAM_OK OV7670 PID=0x%02X VER=0x%02X, %u registers set (QVGA RGB565)", pid, ver, (unsigned)(sizeof(s_regs) / 2));
    return 0;
}

void cam_set_colorbar(int on)
{
    g_cam.colorbar = on;
    if (!g_cam.ok) return;
    sccb_write(0x42, on ? 0x08 : 0x00);         /* COM17 DSP 컬러바 */
    sccb_write(0x12, on ? 0x16 : 0x14);         /* COM7 컬러바 bit */
    LOGI("CAM_COLORBAR %s", on ? "ON (expect vertical color stripes)" : "OFF");
}

/* ---------------- FIFO 캡처 상태 기계 ---------------- */
enum { CS_IDLE = 0, CS_ARMED, CS_WRITING, CS_DONE };
static volatile uint8_t s_cs = CS_IDLE;

void cam_arm(void) { s_cs = CS_ARMED; }
int  cam_capture_done(void) { return s_cs == CS_DONE; }

/* VSYNC 상승 에지마다 (ISR 또는 super loop 폴링에서) 호출 */
int cam_vsync_isr(void)
{
    volatile int i;
    switch (s_cs) {
    case CS_ARMED:
        PIN_LO(WRST_PORT, WRST_PIN);
        for (i = 0; i < 40; i++) { }            /* 쓰기 포인터 리셋 펄스 */
        PIN_HI(WRST_PORT, WRST_PIN);
        PIN_HI(WEN_PORT, WEN_PIN);
        s_cs = CS_WRITING;
        break;
    case CS_WRITING:
        PIN_LO(WEN_PORT, WEN_PIN);
        s_cs = CS_DONE;
        return 1;
    default:
        break;
    }
    return 0;
}

/* ---------------- FIFO 읽기 + 축소 + 빨강 분석 ---------------- */
#define RCLK_LO() (RCLK_PORT->BRR  = (1u << RCLK_PIN))
#define RCLK_HI() (RCLK_PORT->BSRR = (1u << RCLK_PIN))
static inline uint8_t fifo_byte(void)
{
    uint8_t d;
    RCLK_LO();
    __NOP(); __NOP();
    d = (uint8_t)(CAM_DATA_PORT->IDR & 0xFF);
    RCLK_HI();
    return d;
}

static uint8_t to_rgb332(uint8_t r, uint8_t g, uint8_t b) { return (uint8_t)((r & 0xE0) | ((g & 0xE0) >> 3) | (b >> 6)); }

static int is_red(uint8_t r, uint8_t g, uint8_t b)
{
    return r >= g_red_min && r >= (uint16_t)g + g_red_margin && r >= (uint16_t)b + g_red_margin;
}

static void finish_result(frame_result_t *res, const uint8_t *redmap)
{
    uint32_t sx = 0, sy = 0, n = 0, i;
    for (i = 0; i < P3_PHOTO_BYTES; i++) {
        if (redmap[i]) { sx += i % P3_PHOTO_W; sy += i / P3_PHOTO_W; n++; }
    }
    res->red_cnt = (uint16_t)n;
    res->cx = n ? (uint8_t)(sx / n) : 0;
    res->cy = n ? (uint8_t)(sy / n) : 0;
}

static uint8_t s_redmap[P3_PHOTO_BYTES];

int cam_read_frame(frame_result_t *res)
{
    uint32_t x, y, t0 = millis();
    uint8_t hi, lo, r, g, b;
    memset(s_redmap, 0, sizeof(s_redmap));
    res->red_sum = 0; res->red_max = 0;

    /* 읽기 포인터 리셋 */
    PIN_LO(RRST_PORT, RRST_PIN);
    RCLK_LO(); RCLK_HI(); RCLK_LO();
    PIN_HI(RRST_PORT, RRST_PIN);
    RCLK_HI();

    for (y = 0; y < 240; y++) {
        uint32_t by = y / 10, ry = y % 10;
        for (x = 0; x < 320; x++) {
            hi = fifo_byte();
            lo = fifo_byte();
            /* 블록 안에서 2픽셀 간격으로만 계산 (시간 절약) */
            if ((ry & 1) == 0 && (x & 1) == 0) {
                r = (uint8_t)(hi & 0xF8);
                g = (uint8_t)(((hi & 0x07) << 5) | ((lo & 0xE0) >> 3));
                b = (uint8_t)((lo & 0x1F) << 3);
                {
                    uint32_t idx = by * P3_PHOTO_W + x / 10;
                    if (is_red(r, g, b)) {
                        s_redmap[idx] = 1;
                        res->red_sum += r;
                        if (r > res->red_max) res->red_max = r;
                    }
                    if (ry == 4 && (x % 10) == 4) res->img[idx] = to_rgb332(r, g, b);
                }
            }
        }
    }
    s_cs = CS_IDLE;
    g_cam.last_read_ms = millis() - t0;
    finish_result(res, s_redmap);
    g_cam.frames_ok++;
    return 0;
}

/* 카메라 없이 점검할 때: 지구 띠 무늬 + 일정 시간마다 빨간 점 */
void cam_sim_frame(frame_result_t *res, uint32_t t)
{
    uint32_t x, y;
    uint32_t phase = (t / 100) % 120;                    /* 12초 주기 */
    int fire = (phase >= 30 && phase < 45);              /* 1.5초 동안 산불 보임 */
    int fx = (int)((phase - 30) * 2) % 32;
    uint8_t flick = (uint8_t)(180 + (t * 37) % 70);       /* 가짜 산불도 밝기가 흔들림 */
    memset(s_redmap, 0, sizeof(s_redmap));
    res->red_sum = 0; res->red_max = 0;
    for (y = 0; y < P3_PHOTO_H; y++)
        for (x = 0; x < P3_PHOTO_W; x++) {
            uint8_t land = (uint8_t)(((x + t / 400) / 6 + y / 5) % 3 == 0);
            uint8_t v = land ? to_rgb332(60, 140, 60) : to_rgb332(30, 60, 170);
            if (fire && (int)x >= fx && (int)x < fx + 2 && y >= 10 && y < 12) {
                v = to_rgb332(flick, 30, 20);
                s_redmap[y * P3_PHOTO_W + x] = 1;
                res->red_sum += flick;
                if (flick > res->red_max) res->red_max = flick;
            }
            res->img[y * P3_PHOTO_W + x] = v;
        }
    finish_result(res, s_redmap);
    g_cam.frames_ok++;
    g_cam.last_read_ms = 0;
}
