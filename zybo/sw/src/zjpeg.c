/* zjpeg.c — 작은 baseline JPEG 인코더 (12/12)
 *  Zybo가 Nucleo에서 받은 160x120 RGB565 사진을 2~4 KB JPEG로 줄여 HC-12(9600 bps)로 내려보냄.
 *  순서: RGB→YCbCr, 4:2:0(색은 2x2 평균), 8x8 DCT, 양자화(품질 1~100), 지그재그, 표준 Huffman.
 *  결과는 PC GUI(Pillow)로 그대로 열림.
 */
#include <string.h>
#include "zjpeg.h"

/* 자연 순서 i → 지그재그 위치 */
static const uint8_t s_zz[64] = {
     0,  1,  5,  6, 14, 15, 27, 28,  2,  4,  7, 13, 16, 26, 29, 42,
     3,  8, 12, 17, 25, 30, 41, 43,  9, 11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63 };

static const uint8_t s_q_lum[64] = {
    16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68,109,103, 77, 24, 35, 55, 64, 81,104,113, 92,
    49, 64, 78, 87,103,121,120,101, 72, 92, 95, 98,112,100,103, 99 };
static const uint8_t s_q_chr[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99 };

/* 표준 Huffman 표 (JPEG Annex K): 길이별 개수[16], 값 */
static const uint8_t s_dc_lum_bits[16] = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 };
static const uint8_t s_dc_chr_bits[16] = { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0 };
static const uint8_t s_dc_vals[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t s_ac_lum_bits[16] = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d };
static const uint8_t s_ac_lum_vals[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
    0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
    0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
    0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa };
static const uint8_t s_ac_chr_bits[16] = { 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77 };
static const uint8_t s_ac_chr_vals[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
    0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
    0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
    0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
    0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
    0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa };

typedef struct { uint16_t code[256]; uint8_t size[256]; } huff_t;

typedef struct {
    uint8_t *out; int n, max, err;
    uint32_t acc; int nbits;
} bw_t;

static void put8(bw_t *w, uint8_t b) { if (w->n < w->max) w->out[w->n++] = b; else w->err = 1; }
static void put16(bw_t *w, uint16_t v) { put8(w, (uint8_t)(v >> 8)); put8(w, (uint8_t)v); }

static void put_bits(bw_t *w, uint32_t code, int size)
{
    w->acc = (w->acc << size) | (code & ((1u << size) - 1u));
    w->nbits += size;
    while (w->nbits >= 8) {
        uint8_t b = (uint8_t)(w->acc >> (w->nbits - 8));
        put8(w, b);
        if (b == 0xFF) put8(w, 0x00);                 /* 바이트 채움 */
        w->nbits -= 8;
    }
}

static void build_huff(huff_t *h, const uint8_t bits[16], const uint8_t *vals)
{
    int len, i, k = 0;
    uint16_t code = 0;
    memset(h, 0, sizeof(*h));
    for (len = 1; len <= 16; len++) {
        for (i = 0; i < bits[len - 1]; i++) { h->code[vals[k]] = code++; h->size[vals[k]] = (uint8_t)len; k++; }
        code <<= 1;
    }
}

static int s_hdr_len;            /* 마지막 인코딩의 머리 길이 (SOS까지) */
int zjpeg_header_len(void) { return s_hdr_len; }

/* c(u)/2 * cos((2x+1)u pi/16) — 미리 계산 (Zybo 빌드는 libm을 안 씀) */
static const float s_cos[8][8] = {
    { 0.353553391f, 0.353553391f, 0.353553391f, 0.353553391f, 0.353553391f, 0.353553391f, 0.353553391f, 0.353553391f },
    { 0.490392640f, 0.415734806f, 0.277785117f, 0.097545161f, -0.097545161f, -0.277785117f, -0.415734806f, -0.490392640f },
    { 0.461939766f, 0.191341716f, -0.191341716f, -0.461939766f, -0.461939766f, -0.191341716f, 0.191341716f, 0.461939766f },
    { 0.415734806f, -0.097545161f, -0.490392640f, -0.277785117f, 0.277785117f, 0.490392640f, 0.097545161f, -0.415734806f },
    { 0.353553391f, -0.353553391f, -0.353553391f, 0.353553391f, 0.353553391f, -0.353553391f, -0.353553391f, 0.353553391f },
    { 0.277785117f, -0.490392640f, 0.097545161f, 0.415734806f, -0.415734806f, -0.097545161f, 0.490392640f, -0.277785117f },
    { 0.191341716f, -0.461939766f, 0.461939766f, -0.191341716f, -0.191341716f, 0.461939766f, -0.461939766f, 0.191341716f },
    { 0.097545161f, -0.277785117f, 0.415734806f, -0.490392640f, 0.490392640f, -0.415734806f, 0.277785117f, -0.097545161f }
};

static void fdct(const float in[64], float out[64])
{
    float tmp[64];
    int u, v, x, y;
    for (y = 0; y < 8; y++)                            /* 가로 */
        for (u = 0; u < 8; u++) {
            float s = 0;
            for (x = 0; x < 8; x++) s += in[y * 8 + x] * s_cos[u][x];
            tmp[y * 8 + u] = s;
        }
    for (u = 0; u < 8; u++)                            /* 세로 */
        for (v = 0; v < 8; v++) {
            float s = 0;
            for (y = 0; y < 8; y++) s += tmp[y * 8 + u] * s_cos[v][y];
            out[v * 8 + u] = s;
        }
}

static int bit_size(int v) { int n = 0; if (v < 0) v = -v; while (v) { n++; v >>= 1; } return n; }

static void encode_block(bw_t *w, const float blk[64], const uint8_t q[64], int *dc_prev,
                         const huff_t *hdc, const huff_t *hac)
{
    float f[64];
    int zz[64], i, last = 0, run = 0, diff, sz;
    fdct(blk, f);
    for (i = 0; i < 64; i++) {
        float t = f[i] / (float)q[i];
        zz[s_zz[i]] = (int)(t < 0 ? t - 0.5f : t + 0.5f);
    }
    diff = zz[0] - *dc_prev; *dc_prev = zz[0];
    sz = bit_size(diff);
    put_bits(w, hdc->code[sz], hdc->size[sz]);
    if (sz) put_bits(w, (uint32_t)(diff < 0 ? diff - 1 : diff), sz);
    for (i = 63; i > 0 && zz[i] == 0; i--) { }
    last = i;
    for (i = 1; i <= last; i++) {
        if (zz[i] == 0) { run++; continue; }
        while (run > 15) { put_bits(w, hac->code[0xF0], hac->size[0xF0]); run -= 16; }
        sz = bit_size(zz[i]);
        put_bits(w, hac->code[(run << 4) | sz], hac->size[(run << 4) | sz]);
        put_bits(w, (uint32_t)(zz[i] < 0 ? zz[i] - 1 : zz[i]), sz);
        run = 0;
    }
    if (last < 63) put_bits(w, hac->code[0x00], hac->size[0x00]);   /* EOB */
}

static void rgb_at(const uint8_t *src, int w, int h, int x, int y, float *r, float *g, float *b)
{
    const uint8_t *p;
    uint8_t hi, lo;
    if (x >= w) x = w - 1;
    if (y >= h) y = h - 1;                             /* 가장자리 복제 */
    p = src + (y * w + x) * 2;
    hi = p[0]; lo = p[1];
    *r = (float)(hi & 0xF8); *r += *r / 32.0f;          /* 5비트 → 0..255 */
    *g = (float)(((hi & 0x07) << 5) | ((lo & 0xE0) >> 3)); *g += *g / 64.0f;
    *b = (float)((lo & 0x1F) << 3); *b += *b / 32.0f;
}

static void write_dht(bw_t *w, uint8_t cls_id, const uint8_t bits[16], const uint8_t *vals, int nvals)
{
    int i;
    put8(w, cls_id);
    for (i = 0; i < 16; i++) put8(w, bits[i]);
    for (i = 0; i < nvals; i++) put8(w, vals[i]);
}

int zjpeg_encode_rgb565(const uint8_t *src, int w, int h, int quality, uint8_t *out, int out_max)
{
    static huff_t hdl, hal, hdc, hac;                  /* 큼 → static (task 스택 아낌) */
    uint8_t ql[64], qc[64];
    int i, scale, mx, my, dcy = 0, dcb = 0, dcr = 0;
    bw_t bw;
    memset(&bw, 0, sizeof(bw));
    bw.out = out; bw.max = out_max;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    for (i = 0; i < 64; i++) {
        int a = (s_q_lum[i] * scale + 50) / 100, b = (s_q_chr[i] * scale + 50) / 100;
        ql[i] = (uint8_t)(a < 1 ? 1 : a > 255 ? 255 : a);
        qc[i] = (uint8_t)(b < 1 ? 1 : b > 255 ? 255 : b);
    }
    build_huff(&hdl, s_dc_lum_bits, s_dc_vals);
    build_huff(&hal, s_ac_lum_bits, s_ac_lum_vals);
    build_huff(&hdc, s_dc_chr_bits, s_dc_vals);
    build_huff(&hac, s_ac_chr_bits, s_ac_chr_vals);

    /* 머리 */
    put16(&bw, 0xFFD8);
    put16(&bw, 0xFFE0); put16(&bw, 16);
    put8(&bw, 'J'); put8(&bw, 'F'); put8(&bw, 'I'); put8(&bw, 'F'); put8(&bw, 0);
    put16(&bw, 0x0101); put8(&bw, 0); put16(&bw, 1); put16(&bw, 1); put8(&bw, 0); put8(&bw, 0);
    put16(&bw, 0xFFDB); put16(&bw, 2 + 2 * 65);
    put8(&bw, 0); { uint8_t t[64]; for (i = 0; i < 64; i++) t[s_zz[i]] = ql[i]; for (i = 0; i < 64; i++) put8(&bw, t[i]); }
    put8(&bw, 1); { uint8_t t[64]; for (i = 0; i < 64; i++) t[s_zz[i]] = qc[i]; for (i = 0; i < 64; i++) put8(&bw, t[i]); }
    put16(&bw, 0xFFC0); put16(&bw, 17); put8(&bw, 8);
    put16(&bw, (uint16_t)h); put16(&bw, (uint16_t)w); put8(&bw, 3);
    put8(&bw, 1); put8(&bw, 0x22); put8(&bw, 0);      /* Y  2x2 */
    put8(&bw, 2); put8(&bw, 0x11); put8(&bw, 1);      /* Cb 1x1 */
    put8(&bw, 3); put8(&bw, 0x11); put8(&bw, 1);      /* Cr 1x1 */
    put16(&bw, 0xFFC4); put16(&bw, 2 + 4 * 17 + 12 + 162 + 12 + 162);
    write_dht(&bw, 0x00, s_dc_lum_bits, s_dc_vals, 12);
    write_dht(&bw, 0x10, s_ac_lum_bits, s_ac_lum_vals, 162);
    write_dht(&bw, 0x01, s_dc_chr_bits, s_dc_vals, 12);
    write_dht(&bw, 0x11, s_ac_chr_bits, s_ac_chr_vals, 162);
    put16(&bw, 0xFFDA); put16(&bw, 12); put8(&bw, 3);
    put8(&bw, 1); put8(&bw, 0x00); put8(&bw, 2); put8(&bw, 0x11); put8(&bw, 3); put8(&bw, 0x11);
    put8(&bw, 0); put8(&bw, 63); put8(&bw, 0);
    s_hdr_len = bw.n;

    /* 16x16 MCU: Y 4블록 + Cb + Cr */
    for (my = 0; my < h; my += 16)
        for (mx = 0; mx < w; mx += 16) {
            float ys[256], cb[64], cr[64], blk[64];
            int x, y, k;
            for (i = 0; i < 64; i++) cb[i] = cr[i] = 0;
            for (y = 0; y < 16; y++)
                for (x = 0; x < 16; x++) {
                    float r, g, b;
                    rgb_at(src, w, h, mx + x, my + y, &r, &g, &b);
                    ys[y * 16 + x] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
                    cb[(y / 2) * 8 + x / 2] += 0.25f * (-0.168736f * r - 0.331264f * g + 0.5f * b);
                    cr[(y / 2) * 8 + x / 2] += 0.25f * (0.5f * r - 0.418688f * g - 0.081312f * b);
                }
            for (k = 0; k < 4; k++) {
                int ox = (k & 1) * 8, oy = (k >> 1) * 8;
                for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) blk[y * 8 + x] = ys[(oy + y) * 16 + ox + x];
                encode_block(&bw, blk, ql, &dcy, &hdl, &hal);
            }
            encode_block(&bw, cb, qc, &dcb, &hdc, &hac);
            encode_block(&bw, cr, qc, &dcr, &hdc, &hac);
        }
    if (bw.nbits) put_bits(&bw, 0x7F, 7);              /* 남은 비트를 1로 채움 */
    put16(&bw, 0xFFD9);
    return bw.err ? -1 : bw.n;
}
