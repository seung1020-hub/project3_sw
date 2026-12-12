/* p3_proto.c — 공통 통신 규칙 구현 (p3_proto.h 참고) */
#include "p3_proto.h"

uint8_t p3_crc8_step(uint8_t crc, uint8_t b)
{
    uint8_t i;
    crc ^= b;
    for (i = 0; i < 8; i++)
        crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    return crc;
}

uint8_t p3_crc8(const uint8_t *d, size_t n)
{
    uint8_t crc = 0;
    while (n--) crc = p3_crc8_step(crc, *d++);
    return crc;
}

size_t p3_encode(uint8_t *out, uint8_t type, uint8_t seq, const uint8_t *payload, uint8_t len)
{
    uint8_t i, crc = 0;
    if (len > P3_MAX_PAYLOAD) len = P3_MAX_PAYLOAD;
    out[0] = P3_START;
    out[1] = type;
    out[2] = seq;
    out[3] = len;
    for (i = 0; i < len; i++) out[4 + i] = payload[i];
    for (i = 1; i < (uint8_t)(4 + len); i++) crc = p3_crc8_step(crc, out[i]);
    out[4 + len] = crc;
    return (size_t)len + 5;
}

enum { PS_START = 0, PS_TYPE, PS_SEQ, PS_LEN, PS_PAY, PS_CRC };

void p3_parser_init(p3_parser_t *p)
{
    uint8_t *b = (uint8_t *)p;
    size_t i;
    for (i = 0; i < sizeof(*p); i++) b[i] = 0;
    p->state = PS_START;
}

int p3_parser_feed(p3_parser_t *p, uint8_t b)
{
    switch (p->state) {
    case PS_START:
        if (b == P3_START) { p->state = PS_TYPE; p->crc = 0; }
        else p->sync_skip++;
        return 0;
    case PS_TYPE:
        p->f.type = b; p->crc = p3_crc8_step(p->crc, b); p->state = PS_SEQ; return 0;
    case PS_SEQ:
        p->f.seq = b;  p->crc = p3_crc8_step(p->crc, b); p->state = PS_LEN; return 0;
    case PS_LEN:
        if (b > P3_MAX_PAYLOAD) { p->len_err++; p->state = PS_START; return -1; }
        p->f.len = b;  p->crc = p3_crc8_step(p->crc, b); p->idx = 0;
        p->state = b ? PS_PAY : PS_CRC;
        return 0;
    case PS_PAY:
        p->f.payload[p->idx++] = b; p->crc = p3_crc8_step(p->crc, b);
        if (p->idx >= p->f.len) p->state = PS_CRC;
        return 0;
    case PS_CRC:
    default:
        p->state = PS_START;
        if (b == p->crc) { p->ok_count++; return 1; }
        p->crc_err++;
        return -1;
    }
}

int p3_needs_ack(uint8_t type)
{
    switch (type) {
    case P3_T_ALERT: case P3_T_SAT_FAULT:   /* PHOTO_CHUNK은 12/12부터 ACK 없이 연달아 → 끝에 PHOTO_END/NACK */
    case P3_T_CMD: case P3_T_BEACON: case P3_T_LOS:
        return 1;
    default:
        return 0;
    }
}

const char *p3_type_name(uint8_t type)
{
    switch (type) {
    case P3_T_HEARTBEAT:   return "HB";
    case P3_T_FIRE:        return "FIRE";
    case P3_T_PHOTO_CHUNK: return "PHOTO_CHUNK";
    case P3_T_PHOTO_INFO:  return "PHOTO_INFO";
    case P3_T_MEAS:        return "MEAS";
    case P3_T_CAND:        return "CAND";
    case P3_T_ALERT:       return "ALERT";
    case P3_T_SAT_FAULT:   return "SAT_FAULT";
    case P3_T_TM:          return "TM";
    case P3_T_BEACON:      return "BEACON";
    case P3_T_LOS:         return "LOS";
    case P3_T_CMD:         return "CMD";
    case P3_T_POWER:       return "POWER";
    case P3_T_MODE:        return "MODE";
    case P3_T_PING:        return "PING";
    case P3_T_PONG:        return "PONG";
    case P3_T_ACK:         return "ACK";
    default:               return "UNKNOWN";
    }
}

const char *p3_mode_name(uint8_t mode)
{
    switch (mode) {
    case P3_MODE_BOOT:    return "BOOT";
    case P3_MODE_NOMINAL: return "NOMINAL";
    case P3_MODE_LOWPWR:  return "LOWPWR";
    case P3_MODE_SAFE:    return "SAFE";
    default:              return "?";
    }
}
