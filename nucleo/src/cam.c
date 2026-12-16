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
uint8_t  g_red_min = 150, g_red_margin = 125;   /* 12/16 cam_tuner로 정함: margin 60 -> 125 (흰빛·태양 LED 오탐 줄임) */
uint8_t  g_cam_exp = 8;                          /* 12/16: 노출 고정값 (0 = 자동 노출). 낮을수록 켜진 LED만 보임 → 주변 밝기에 덜 흔들림. exp 명령으로 변경 */
uint16_t g_red_pixels_min = 7;                   /* 12/16: 1 -> 7 (작은 점 하나로는 후보 안 됨) */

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

/* ---------------- 레지스터 표 (QQVGA 160x120 RGB565) ---------------- */
/* FireCamera(fire_camera_qvga_main.c)에서 보드로 검증된 QQVGA 160x120 RGB565 설정 (12/12) */
static const uint8_t s_regs[][2] = {
    {0x11, 0x00}, {0x12, 0x04}, {0x8C, 0x00}, {0x40, 0xD0},   /* CLKRC, COM7 RGB, RGB444 끔, COM15 RGB565 */
    {0x3A, 0x04}, {0x15, 0x00}, {0x0C, 0x04}, {0x3E, 0x1A},   /* TSLB, COM10, COM3 스케일, COM14 */
    {0x17, 0x18}, {0x18, 0x06}, {0x32, 0x00}, {0x19, 0x02}, {0x1A, 0x7A}, {0x03, 0x00},   /* 창 */
    {0x70, 0x3A}, {0x71, 0x35}, {0x72, 0x22}, {0x73, 0xF2}, {0xA2, 0x02},   /* 1/4 축소 */
    {0xB0, 0x84}, {0x4F, 0x80}, {0x50, 0x80}, {0x51, 0x00}, {0x52, 0x22},   /* 색 행렬 */
    {0x53, 0x5E}, {0x54, 0x80}, {0x58, 0x9E}, {0x13, 0xE7}, {0x6F, 0x9F}, {0x42, 0x00}
    /* 노출: 자동 기본값. 바꿀 때는 실행 중 'reg w 24 38' / 'reg w 25 28' / 'reg w 26 71' (AEW/AEB/VPT, 낮을수록 어둡게) */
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
    delay_ms(150);
    for (i = 0; i < sizeof(s_regs) / 2; i++) {
        if (sccb_write(s_regs[i][0], s_regs[i][1])) {
            LOGE("CAM_REG_WRITE_FAIL reg=0x%02X -> E-NUC-CAM1", s_regs[i][0]);
            return -3;
        }
        delay_us(300);
    }
    if (cam_set_profile(CAM_QVGA_DEFAULT)) { LOGE("CAM_PROFILE_FAIL -> E-NUC-CAM1"); return -3; }
    g_cam.ok = 1;
    cam_set_exposure(g_cam_exp);                      /* s_regs의 자동 노출(0x13=E7) 대신 고정 노출 */
    LOGI("CAM_OK OV7670 PID=0x%02X VER=0x%02X, %u registers set (QQVGA 160x120 RGB565)", pid, ver, (unsigned)(sizeof(s_regs) / 2));
    return 0;
}

enum { CS_IDLE = 0, CS_ARMED, CS_RESET, CS_WRITING, CS_GUARD_WAIT, CS_GUARD, CS_DONE };
static volatile uint8_t s_cs = CS_IDLE;

/* 해상도: FireCamera select_profile()과 같은 4개 레지스터 (CLKRC, COM14, 축소, PCLK 나누기). 다시 읽어 확인 */
int cam_set_profile(int qvga)
{
    const uint8_t set[4][2] = {
        { 0x11, qvga ? 0x01 : 0x00 }, { 0x3E, qvga ? 0x19 : 0x1A },
        { 0x72, qvga ? 0x11 : 0x22 }, { 0x73, qvga ? 0xF1 : 0xF2 } };
    int i;
    uint8_t v;
    s_cs = CS_IDLE;                                   /* 바꾸는 동안 캡처 멈춤 */
    PIN_LO(WEN_PORT, WEN_PIN);
    for (i = 0; i < 4; i++) {
        if (sccb_write(set[i][0], set[i][1]) || sccb_read(set[i][0], &v) || v != set[i][1]) return -1;
        delay_us(300);
    }
    g_cam.src_w = qvga ? 320 : 160;
    g_cam.src_h = qvga ? 240 : 120;
    LOGI("CAM_PROFILE %ux%u", g_cam.src_w, g_cam.src_h);
    return 0;
}

/* 12/16: 노출. 0 = 자동 노출·자동 게인(원래 설정), 1~255 = 자동 끄고 노출 고정(AECH, 0x10), 게인 최소 */
int cam_set_exposure(uint8_t e)
{
    int err = 0;
    g_cam_exp = e;
    if (e == 0) return sccb_write(0x13, 0xE7);
    err |= sccb_write(0x13, 0xE2);                     /* COM8: AEC·AGC 끔, AWB는 그대로 */
    err |= sccb_write(0x00, 0x00);                     /* GAIN 최소 */
    err |= sccb_write(0x07, 0x00);                     /* AECHH (노출 위 비트) */
    err |= sccb_write(0x10, e);                        /* AECH (노출) */
    err |= sccb_write(0x04, 0x00);                     /* COM1 (노출 아래 2비트) */
    return err;
}

void cam_set_colorbar(int on)
{
    g_cam.colorbar = on;
    sccb_write(0x42, on ? 0x08 : 0x00);         /* COM17 DSP 컬러바만 (COM7은 해상도라 건드리지 않음) */
    LOGI("CAM_COLORBAR %s", on ? "ON (expect vertical color stripes)" : "OFF");
}

/* ---------------- FIFO 캡처 상태 기계 (FireCamera 방식, 12/12) ----------------
 *  ARMED  --VSYNC 상승--> WRST LOW 유지 (VSYNC 동안 쓰기 포인터 리셋)
 *  RESET  --VSYNC 하강--> WRST HIGH, WEN=1, 줄 수 0 (FIFO /WE는 모듈에서 HREF로 걸러짐)
 *  WRITING: HREF 상승마다 줄 수 +1
 *  WRITING--VSYNC 상승--> WEN=0. 줄 수가 120이 아니면 (VSYNC 잡음 등) 버리고 이 VSYNC부터 다시 = RESET
 *  GUARD_WAIT --VSYNC 하강--> WEN=1 (보호 줄)
 *  GUARD: HREF 하강 2번 → WEN=0, DONE (AL422B: 마지막 데이터와 쓰기 포인터 사이 128 B 이상 필요)
 *  잡음 VSYNC는 에지 뒤 핀 값이 맞는지로도 거름 */
static volatile uint16_t s_lines;
static volatile uint8_t s_guards;

void cam_arm(void) { PIN_LO(WEN_PORT, WEN_PIN); PIN_HI(WRST_PORT, WRST_PIN); s_cs = CS_ARMED; }
int  cam_capture_done(void) { return s_cs == CS_DONE; }
int  cam_debug_state(uint16_t *lines) { *lines = s_lines; return s_cs; }   /* status 표시용 */

int cam_vsync_isr(int level)
{
    volatile int i;
    for (i = 0; i < 32; i++) { }                         /* 약 2 us 뒤에도 같은 값이어야 진짜 에지 */
    if ((int)PIN_RD(VSYNC_PORT, VSYNC_PIN) != level) return 0;
    switch (s_cs) {
    case CS_ARMED:
        if (level) { PIN_LO(WRST_PORT, WRST_PIN); s_cs = CS_RESET; }
        break;
    case CS_RESET:
        if (!level) { PIN_HI(WRST_PORT, WRST_PIN); s_lines = 0; PIN_HI(WEN_PORT, WEN_PIN); s_cs = CS_WRITING; }
        break;
    case CS_WRITING:
        if (level) {
            PIN_LO(WEN_PORT, WEN_PIN);
            g_cam.last_lines = s_lines;
            if (s_lines == g_cam.src_h) s_cs = CS_GUARD_WAIT;
            else { g_cam.rejected++; PIN_LO(WRST_PORT, WRST_PIN); s_cs = CS_RESET; }   /* 이 VSYNC부터 다시 */
        }
        break;
    case CS_GUARD_WAIT:
        if (!level) { s_guards = 0; PIN_HI(WEN_PORT, WEN_PIN); s_cs = CS_GUARD; }
        break;
    case CS_GUARD:
        if (level) { PIN_LO(WEN_PORT, WEN_PIN); s_cs = CS_DONE; return 1; }   /* 보호 줄 전에 VSYNC: 그래도 끝 */
        break;
    default:
        break;
    }
    return 0;
}

int cam_href_isr(int level)
{
    if (s_cs == CS_WRITING) { if (level) s_lines++; }
    else if (s_cs == CS_GUARD && !level && ++s_guards >= 2) { PIN_LO(WEN_PORT, WEN_PIN); s_cs = CS_DONE; return 1; }
    return 0;
}

/* ---------------- FIFO 읽기 + 축소 + 빨강 분석 ---------------- */
#define RCLK_LO() (RCLK_PORT->BRR  = (1u << RCLK_PIN))
#define RCLK_HI() (RCLK_PORT->BSRR = (1u << RCLK_PIN))
static inline uint8_t fifo_byte(void)       /* 상승 에지로 다음 바이트를 내보내고 HIGH 동안 읽음 (FireCamera와 같은 위상) */
{
    uint8_t d;
    RCLK_HI();
    __NOP(); __NOP(); __NOP(); __NOP();
    d = (uint8_t)(CAM_DATA_PORT->IDR & 0xFF);
    RCLK_LO();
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
    const uint32_t sw = g_cam.src_w, sh = g_cam.src_h, cell = sw / P3_PHOTO_W;   /* 320→10, 160→5 */
    /* 칸 평균 (12/12): 가운데 1픽셀만 뽑으면 잡음·계단이 심함 → 칸 안 픽셀 평균. 한 칸 줄(5 또는 10줄)씩 더함 */
    static uint16_t s_sr[P3_PHOTO_W], s_sg[P3_PHOTO_W], s_sb[P3_PHOTO_W];
    const uint32_t npix = cell * cell;
    memset(s_redmap, 0, sizeof(s_redmap));
    memset(s_sr, 0, sizeof(s_sr)); memset(s_sg, 0, sizeof(s_sg)); memset(s_sb, 0, sizeof(s_sb));
    res->red_sum = 0; res->red_max = 0;

    /* 읽기 포인터 리셋: RRST LOW 동안 클럭 여러 번 (FireCamera: 8번) */
    {
        int k;
        PIN_LO(OE_PORT, OE_PIN);
        PIN_LO(RRST_PORT, RRST_PIN);
        for (k = 0; k < 8; k++) { RCLK_LO(); __NOP(); __NOP(); RCLK_HI(); __NOP(); __NOP(); }
        RCLK_LO();
        PIN_HI(RRST_PORT, RRST_PIN);
    }

    for (y = 0; y < sh; y++) {
        uint32_t by = y / cell, ry = y % cell;
        for (x = 0; x < sw; x++) {
            hi = fifo_byte();
            lo = fifo_byte();
            r = (uint8_t)(hi & 0xF8);
            g = (uint8_t)(((hi & 0x07) << 5) | ((lo & 0xE0) >> 3));
            b = (uint8_t)((lo & 0x1F) << 3);
            {
                uint32_t bx = x / cell, idx = by * P3_PHOTO_W + bx;
                if (is_red(r, g, b)) {
                    s_redmap[idx] = 1;
                    res->red_sum += r;
                    if (r > res->red_max) res->red_max = r;
                }
                s_sr[bx] += r; s_sg[bx] += g; s_sb[bx] += b;
            }
        }
        if (ry == cell - 1) {                                  /* 칸 줄 끝: 평균 → RGB332 (반올림) */
            for (x = 0; x < P3_PHOTO_W; x++) {
                uint32_t ar = s_sr[x] / npix + 16, ag = s_sg[x] / npix + 16, ab = s_sb[x] / npix + 32;
                res->img[by * P3_PHOTO_W + x] = to_rgb332((uint8_t)(ar > 255 ? 255 : ar), (uint8_t)(ag > 255 ? 255 : ag), (uint8_t)(ab > 255 ? 255 : ab));
                s_sr[x] = s_sg[x] = s_sb[x] = 0;
            }
        }
    }
    /* 다 읽으면 DONE일 때만 IDLE로 (12/12): 무조건 IDLE로 덮으면, 그사이 Capture task(우선순위 높음)가
       걸어 둔 다음 촬영(ARMED)이 지워져 한 번 걸러 600 ms 타임아웃 */
    __disable_irq();
    if (s_cs == CS_DONE) s_cs = CS_IDLE;
    __enable_irq();
    g_cam.last_read_ms = millis() - t0;
    finish_result(res, s_redmap);
    g_cam.frames_ok++;
    return 0;
}

/* 고화질 사진 (12/12): 방금 읽은 프레임을 FIFO 처음부터 다시 읽음. WEN=0이고 다음 촬영을 안 걸었으면 그대로 남아 있음
   (AL422B DRAM은 카메라 PCLK(WCK)이 계속 돌아서 지워지지 않음) */
void cam_full_begin(void)
{
    int k;
    PIN_LO(OE_PORT, OE_PIN);
    PIN_LO(RRST_PORT, RRST_PIN);
    for (k = 0; k < 8; k++) { RCLK_LO(); __NOP(); __NOP(); RCLK_HI(); __NOP(); __NOP(); }
    RCLK_LO();
    PIN_HI(RRST_PORT, RRST_PIN);
}
void cam_full_read(uint8_t *buf, uint32_t n) { while (n--) *buf++ = fifo_byte(); }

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
