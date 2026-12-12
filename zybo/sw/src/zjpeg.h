/* zjpeg.h — 작은 baseline JPEG 인코더 (Zybo: 카메라 160x120 사진 압축, 12/12)
 *  입력: RGB565, 픽셀마다 [상위 바이트, 하위 바이트] 순서 (OV7670 FIFO에서 읽은 그대로)
 *  출력: JFIF baseline, YCbCr 4:2:0, 표준 Huffman 표
 *  반환: JPEG 바이트 수, out_max를 넘으면 -1
 */
#ifndef ZJPEG_H
#define ZJPEG_H
#include <stdint.h>

int zjpeg_encode_rgb565(const uint8_t *src, int w, int h, int quality, uint8_t *out, int out_max);
/* 머리(SOI~SOS) 길이. 표준 표·같은 크기면 항상 같음 → 무선으로는 본문만 보내고 PC가 머리를 다시 만듦 */
int zjpeg_header_len(void);

#endif
