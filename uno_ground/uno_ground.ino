/*
 * uno_ground.ino — 지상국 Arduino Uno (FreeRTOS)
 *
 *  핀: D8 = HC-12 TXD (AltSoftSerial RX), D9 = HC-12 RXD (AltSoftSerial TX), D12 = HC-12 SET (HIGH = 평상)
 *      D2 = 포토인터럽터 OUT (INT0), D7 = 부저, A1/A2/A3 = RGB LED R/G/B
 *      D4 = 버튼1 SAFE 해제, D6 = 버튼2 SAFE 진입, A0 = 버튼3 사진 다시 받기 (모두 INPUT_PULLUP, 누르면 GND)
 *  USB(Serial 115200): PC 모니터 / 시리얼 모니터에 로그와 사진 데이터 출력. 'help' 입력 가능.
 *
 *  Task        우선순위  하는 일                                  FreeRTOS 기능
 *  RadioTask      2      무선 수신 → 경보/사진/위성 상태 처리      binary semaphore(ACK 알림), mutex(무선 송신)
 *  PassTask       2      포토인터럽터 → BEACON/LOS, 버튼 → CMD     binary semaphore FromISR, ACK 기다리며 재전송
 *  (Timer)        3      부저·LED 끄기, 위성 신호 끊김 감시        software timer
 *  RAM이 2 KB라 task는 2개 + timer로 최소화, 사진은 저장하지 않고 받는 즉시 PC로 출력.
 *
 *  한 바퀴 시간: 포토인터럽터 인터럽트 시각(ISR의 millis)으로 한 바퀴(패스 시작 간격)와 패스 길이를 계산해
 *  BEACON payload [lap_ms(4), pass_ms(2)]에 실어 보냄. 패스가 끝날 때 PC에 "LAP period=… pass=… avg=… n=…" 출력.
 */
#include <Arduino_FreeRTOS.h>
#include <semphr.h>
#include <timers.h>
#include <AltSoftSerial.h>
#include <util/delay.h>
extern "C" {
#include "p3_proto.h"
}

#define PIN_SET   12
#define PIN_PASS  2
#define PIN_BUZ   7
#define PIN_R     A1
#define PIN_G     A2
#define PIN_B     A3
#define PIN_BTN1  4
#define PIN_BTN2  6
#define PIN_BTN3  A0

AltSoftSerial radio;
static SemaphoreHandle_t txMutex, ackSem, passSem, logMutex;
static TimerHandle_t buzTimer, satTimer;
static p3_parser_t parser;
static uint8_t txSeq, waitType, waitSeq;
static uint8_t passBlockedLevel = HIGH;      /* 포토인터럽터가 가려졌을 때의 출력 레벨 ('pol' 명령으로 반전) */
static uint8_t inPass, satMode = 0xFF, lastFault;
static uint16_t rxFrames, crcErr, acksOk, acksFail;
static uint8_t dlId = 0xFF, dlChunks, dlGot[P3_NACK_BYTES];   /* 12/12: 받는 중인 사진과 받은 조각 bit (PHOTO_END에 NACK으로 답) */
static uint32_t lastSatHb;
/* 한 바퀴 시간: 포토인터럽터 인터럽트 시각으로 계산 (무선 재전송 지연과 무관) */
static volatile uint32_t edgeMs;            /* ISR: 마지막으로 신호가 바뀐 시각 */
static uint32_t passStartMs, lapMs, lapSum; /* lapMs = 이번 패스 시작 - 지난 패스 시작 */
static uint16_t passMs, lapCount;           /* passMs = 지난 패스 길이 */

/* ---------------- 로그 ---------------- */
static void logBegin(const __FlashStringHelper *lv)
{
  xSemaphoreTake(logMutex, portMAX_DELAY);
  Serial.print(F("[GND]["));
  Serial.print(lv);
  Serial.print(F("][t="));
  Serial.print(millis());
  Serial.print(F("] "));
}
/* p3_type_name()/p3_mode_name()은 switch 테이블(254 B)+문자열이 RAM(.data)에 올라가 Uno RAM이 부족해짐
   -> 지상국은 플래시(F()) 문자열로 직접 출력 */
static void printTypeName(uint8_t t)
{
  switch (t) {
  case P3_T_HEARTBEAT:   Serial.print(F("HB")); break;
  case P3_T_FIRE:        Serial.print(F("FIRE")); break;
  case P3_T_PHOTO_CHUNK: Serial.print(F("PHOTO_CHUNK")); break;
  case P3_T_PHOTO_INFO:  Serial.print(F("PHOTO_INFO")); break;
  case P3_T_MEAS:        Serial.print(F("MEAS")); break;
  case P3_T_CAND:        Serial.print(F("CAND")); break;
  case P3_T_ALERT:       Serial.print(F("ALERT")); break;
  case P3_T_SAT_FAULT:   Serial.print(F("SAT_FAULT")); break;
  case P3_T_TM:          Serial.print(F("TM")); break;
  case P3_T_BEACON:      Serial.print(F("BEACON")); break;
  case P3_T_LOS:         Serial.print(F("LOS")); break;
  case P3_T_CMD:         Serial.print(F("CMD")); break;
  case P3_T_POWER:       Serial.print(F("POWER")); break;
  case P3_T_MODE:        Serial.print(F("MODE")); break;
  case P3_T_PING:        Serial.print(F("PING")); break;
  case P3_T_PONG:        Serial.print(F("PONG")); break;
  case P3_T_ACK:         Serial.print(F("ACK")); break;
  default:               Serial.print(F("UNKNOWN")); break;
  }
}
static void printModeName(uint8_t m)
{
  if (m == P3_MODE_BOOT) Serial.print(F("BOOT"));
  else if (m == P3_MODE_NOMINAL) Serial.print(F("NOMINAL"));
  else if (m == P3_MODE_LOWPWR) Serial.print(F("LOWPWR"));
  else if (m == P3_MODE_SAFE) Serial.print(F("SAFE"));
  else Serial.print('?');
}
static void logEnd() { Serial.println(); xSemaphoreGive(logMutex); }
static void logLine(const __FlashStringHelper *lv, const __FlashStringHelper *msg) { logBegin(lv); Serial.print(msg); logEnd(); }

extern int __heap_start, *__brkval;
static int freeRam() { int v; return (int)&v - (__brkval == 0 ? (int)&__heap_start : (int)__brkval); }

static void rgb(uint8_t r, uint8_t g, uint8_t b) { digitalWrite(PIN_R, r); digitalWrite(PIN_G, g); digitalWrite(PIN_B, b); }

/* ---------------- 무선 송신 ---------------- */
static void radioSendSeq(uint8_t type, uint8_t seq, const uint8_t *p, uint8_t len)
{
  uint8_t buf[P3_MAX_FRAME];
  size_t n = p3_encode(buf, type, seq, p, len);
  xSemaphoreTake(txMutex, portMAX_DELAY);
  radio.write(buf, n);
  radio.flushOutput();
  xSemaphoreGive(txMutex);
}
static void sendAck(uint8_t type, uint8_t seq) { uint8_t p[2] = { type, seq }; radioSendSeq(P3_T_ACK, ++txSeq, p, 2); }

/* ACK 받을 때까지 최대 4번 (300 ms 간격 + 랜덤 대기) */
static bool radioReliable(uint8_t type, const uint8_t *p, uint8_t len)
{
  uint8_t seq = ++txSeq;
  waitType = type; waitSeq = seq;
  xSemaphoreTake(ackSem, 0);
  for (uint8_t i = 0; i <= P3_MAX_RETRY; i++) {
    if (i) vTaskDelay(pdMS_TO_TICKS(random(20, 140)));
    radioSendSeq(type, seq, p, len);
    if (xSemaphoreTake(ackSem, pdMS_TO_TICKS(P3_ACK_TIMEOUT_MS)) == pdTRUE) { waitType = 0; acksOk++; return true; }
  }
  waitType = 0; acksFail++;
  logBegin(F("ERR")); Serial.print(F("RADIO_NO_ACK ")); printTypeName(type);
  Serial.print(F(" (satellite off? HC-12 wiring/channel?) -> E-RADIO-ACK")); logEnd();
  return false;
}

/* ---------------- 경보음 / 위성 감시 (software timer) ---------------- */
static void buzzOff(TimerHandle_t) { noTone(PIN_BUZ); rgb(0, inPass, inPass); }
static uint8_t buzLevel = 2;   /* 12/16: 다시 원래 크기(2)가 기본. 12/12: 0 끔, 1 작게(낮은 음, 짧게), 2 원래 크기 — 'buz N' */
static void alarm(uint16_t freq, uint16_t ms, bool red)
{
  /* 1: 낮은 음을 60 ms만 (피에조는 낮은 음·짧은 소리가 훨씬 작게 들림), 빨간 LED는 원래 시간만큼 */
  if (buzLevel == 1) tone(PIN_BUZ, 400, 60); else if (buzLevel == 2) tone(PIN_BUZ, freq);
  if (red) rgb(1, 0, 0); xTimerChangePeriod(buzTimer, pdMS_TO_TICKS(ms), 0); xTimerStart(buzTimer, 0); }
static void satWatch(TimerHandle_t)
{
  if (lastSatHb && millis() - lastSatHb > 3500) {          /* 위성 HB 1 s 주기 → 3번 이상 없음 */
    logLine(F("WRN"), F("SAT_SIGNAL_LOST no satellite heartbeat >3.5s (Zybo running? HC-12?)"));
    lastSatHb = 0;
  }
}

/* ---------------- 수신 처리 ---------------- */
static void printE4(int32_t v) { Serial.print(v / 10000); Serial.print('.'); int32_t f = v % 10000; if (f < 0) f = -f; if (f < 1000) Serial.print('0'); if (f < 100) Serial.print('0'); if (f < 10) Serial.print('0'); Serial.print(f); }
static void printHex(const uint8_t *d, uint8_t n) { for (uint8_t i = 0; i < n; i++) { if (d[i] < 16) Serial.print('0'); Serial.print(d[i], HEX); } }

static void handle(const p3_frame_t *f)
{
  rxFrames++;
  if (p3_needs_ack(f->type)) sendAck(f->type, f->seq);
  switch (f->type) {
  case P3_T_ACK:
    if (f->len >= 2 && f->payload[0] == waitType && f->payload[1] == waitSeq) xSemaphoreGive(ackSem);
    break;
  case P3_T_ALERT: {
    int32_t lat = (int32_t)p3_get_u32(&f->payload[1]), lon = (int32_t)p3_get_u32(&f->payload[5]);
    logBegin(F("INF")); Serial.print(F("ALERT site=")); Serial.print((char)f->payload[0]);
    Serial.print(F(" lat=")); printE4(lat);
    Serial.print(F(" lon=")); printE4(lon);
    Serial.print(F(" photo=")); Serial.print(f->payload[9]); logEnd();
    alarm(2000, 1500, true);
    break;
  }
  case P3_T_SAT_FAULT:
    if (lastFault != f->payload[0]) {
      lastFault = f->payload[0];
      logBegin(F("ERR")); Serial.print(F("SAT_FAULT reason=")); Serial.print(f->payload[0]);
      Serial.print(F(" detail=")); Serial.print(f->len > 1 ? f->payload[1] : 0);
      Serial.print(F(" (1=PL watchdog 2=Nucleo HB 3=EPS HB 4=manual 5=task wdt) -> press button1 to clear")); logEnd();
      alarm(600, 2500, true);
    }
    break;
  case P3_T_HEARTBEAT:
    lastSatHb = millis();
    if (f->payload[1] != satMode) {
      satMode = f->payload[1];
      logBegin(F("INF")); Serial.print(F("SAT_MODE ")); printModeName(satMode); logEnd();
      if (satMode == P3_MODE_SAFE) alarm(600, 2500, true);
      else lastFault = 0;
    }
    break;
  case P3_T_PHOTO_INFO:
    logBegin(F("INF")); Serial.print(F("PHOTO_INFO id=")); Serial.print(f->payload[0]);
    Serial.print(F(" chunks=")); Serial.print(f->payload[3]);
    if (f->len >= 7) { Serial.print(F(" codec=")); Serial.print(f->payload[4]); Serial.print(F(" bytes=")); Serial.print(p3_get_u16(&f->payload[5])); }
    if (f->len >= 8) { Serial.print(F(" w=")); Serial.print(f->payload[1]); Serial.print(F(" h=")); Serial.print(f->payload[2]); Serial.print(F(" q=")); Serial.print(f->payload[7]); }
    logEnd();
    if (f->payload[0] != dlId) { dlId = f->payload[0]; memset(dlGot, 0, sizeof(dlGot)); }   /* 같은 id면 이어 받기 */
    dlChunks = f->payload[3];
    break;
  case P3_T_PHOTO_END: {                                    /* 위성이 조각을 다 보냄 → 빠진 조각 bitmap으로 답 */
    uint8_t p[1 + P3_NACK_BYTES], i, miss = 0;
    p[0] = f->payload[0];
    for (i = 0; i < P3_NACK_BYTES; i++) {
      uint8_t m = (f->payload[0] == dlId) ? (uint8_t)~dlGot[i] : 0xFF;
      uint8_t base = (uint8_t)(i * 8), k;
      for (k = 0; k < 8; k++) if (f->payload[0] == dlId && base + k >= dlChunks) m &= (uint8_t)~(1u << k);   /* 없는 조각 번호는 0 */
      p[1 + i] = m;
      for (k = 0; k < 8; k++) if (m & (1u << k)) miss++;
    }
    radioSendSeq(P3_T_PHOTO_NACK, ++txSeq, p, sizeof(p));
    logBegin(F("INF")); Serial.print(F("PHOTO_END id=")); Serial.print(f->payload[0]); Serial.print(F(" missing=")); Serial.print(miss); logEnd();
    break;
  }
  case P3_T_TM: {                                           /* 위성 상태 보고 1초마다 → PC GUI가 읽음 */
    const uint8_t *p = f->payload;
    lastSatHb = millis();
    xSemaphoreTake(logMutex, portMAX_DELAY);
    Serial.print(F("TM mode=")); Serial.print(p[P3_TM_MODE]); Serial.print(F(" batt=")); Serial.print(p[P3_TM_BATT]);
    Serial.print(F(" flags=")); Serial.print(p[P3_TM_FLAGS]); Serial.print(F(" slots=")); Serial.print(p[P3_TM_SLOTS]);
    Serial.print(F(" fault=")); Serial.print(p[P3_TM_FAULT]); Serial.print(F(" detail=")); Serial.print(p[P3_TM_FAULT_DETAIL]);
    Serial.print(F(" cmd=")); Serial.print(p[P3_TM_LAST_CMD]); Serial.print(F(" cmd_seq=")); Serial.print(p[P3_TM_LAST_CMD_SEQ]);
    Serial.print(F(" cmd_res=")); Serial.print(p[P3_TM_LAST_CMD_RES]); Serial.print(F(" fire=")); Serial.print(p[P3_TM_FIRE_COUNT]);
    Serial.print(F(" retry=")); Serial.print(p3_get_u16(&p[P3_TM_RETRY])); Serial.print(F(" crc=")); Serial.print(p3_get_u16(&p[P3_TM_CRC_ERR]));
    Serial.print(F(" up=")); Serial.print(p3_get_u16(&p[P3_TM_UPTIME])); Serial.print(F(" deg=")); Serial.print(p3_get_u16(&p[P3_TM_ORBIT]));
    Serial.print(F(" alert_max=")); Serial.print(p3_get_u16(&p[P3_TM_ALERT_MAX])); Serial.print(F(" feat=")); Serial.print(p[P3_TM_FEATURES]);
    Serial.print(F(" next=")); Serial.print(p[P3_TM_PHOTO_NEXT]);
    Serial.print(F(" ldr=")); Serial.println(f->len > P3_TM_LIGHT ? (uint16_t)p[P3_TM_LIGHT] * 4 : 0);   /* 12/15 */
    xSemaphoreGive(logMutex);
    break;
  }
  case P3_T_PHOTO_CHUNK:
    if (f->payload[0] == dlId && f->payload[1] < P3_DL_MAX_CHUNKS) dlGot[f->payload[1] >> 3] |= (uint8_t)(1u << (f->payload[1] & 7));
    xSemaphoreTake(logMutex, portMAX_DELAY);
    Serial.print(F("PHOTO_CHUNK id=")); Serial.print(f->payload[0]); Serial.print(F(" idx=")); Serial.print(f->payload[1]);
    Serial.print(F(" data=")); printHex(&f->payload[2], f->len - 2); Serial.println();
    xSemaphoreGive(logMutex);
    break;
  case P3_T_PONG:
    logBegin(F("INF")); Serial.print(F("PONG rtt=")); Serial.print(millis() - p3_get_u32(f->payload)); Serial.print(F("ms")); logEnd();
    break;
  case P3_T_PING:
    radioSendSeq(P3_T_PONG, ++txSeq, f->payload, f->len);
    break;
  default:
    logBegin(F("WRN")); Serial.print(F("RX_UNEXPECTED ")); printTypeName(f->type); logEnd();
  }
}

static volatile bool rawDump;
static void RadioTask(void *)
{
  for (;;) {
    while (radio.available()) {
      uint8_t b = (uint8_t)radio.read();
      if (rawDump) { if (b < 16) Serial.print('0'); Serial.print(b, HEX); Serial.print(' '); }
      int r = p3_parser_feed(&parser, b);
      if (r == 1) handle(&parser.f);
      else if (r < 0) { crcErr++; logLine(F("WRN"), F("RX_CRC_ERR (radio noise / far away) -> E-LINK-CRC")); }
    }
    vTaskDelay(1);
  }
}

/* ---------------- 포토인터럽터 / 버튼 / 콘솔 ---------------- */
static void passIsr() { BaseType_t w = pdFALSE; edgeMs = millis(); xSemaphoreGiveFromISR(passSem, &w); if (w) portYIELD_FROM_ISR(); }

static void sendCmdArg(uint8_t code, const __FlashStringHelper *name, uint8_t arg)
{
  uint8_t p[2] = { code, arg };
  logBegin(F("INF")); Serial.print(F("CMD ")); Serial.print(name); Serial.print(F(" arg=")); Serial.print(arg); logEnd();
  if (radioReliable(P3_T_CMD, p, 2)) logLine(F("INF"), F("CMD_ACKED"));
}
static void sendCmd(uint8_t code, const __FlashStringHelper *name) { sendCmdArg(code, name, 0); }

static void passEdge(bool blocked, uint32_t t)
{
  if (blocked == inPass) return;
  inPass = blocked;
  rgb(0, inPass, inPass);
  if (inPass) {
    if (passStartMs && t - passStartMs > 3000) {             /* 두 번째 패스부터 한 바퀴 시간 */
      lapMs = t - passStartMs;
      if (lapCount < 1000) { lapSum += lapMs; lapCount++; }
    }
    passStartMs = t;
    uint8_t p[6];
    p3_put_u32(p, lapMs);                                    /* 0 = 아직 모름 */
    p3_put_u16(&p[4], passMs);
    logLine(F("INF"), F("PASS_START photointerrupter blocked -> BEACON"));
    radioReliable(P3_T_BEACON, p, 6);
  } else {
    if (passStartMs) passMs = (uint16_t)min(t - passStartMs, 65535UL);
    logBegin(F("INF")); Serial.print(F("LAP period=")); Serial.print(lapMs); Serial.print(F(" pass=")); Serial.print(passMs);
    Serial.print(F(" avg=")); Serial.print(lapCount ? lapSum / lapCount : 0); Serial.print(F(" n=")); Serial.print(lapCount); logEnd();
    logLine(F("INF"), F("PASS_END -> LOS"));
    radioReliable(P3_T_LOS, NULL, 0);
  }
}

static char line[20];
static uint8_t lineLen;
static void console()
{
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (lineLen < sizeof(line) - 1) line[lineLen++] = c; continue; }
    if (!lineLen) continue;
    line[lineLen] = 0; lineLen = 0;
    if (!strcmp(line, "help")) {
      xSemaphoreTake(logMutex, portMAX_DELAY);
      Serial.println(F("help status beacon los lapreset clear safe down fault feat XX ping at atrx raw buz 0-2 pol | buttons: D4 clear, D6 safe, A0 photo again"));
      xSemaphoreGive(logMutex);
    } else if (!strcmp(line, "status")) {
      logBegin(F("INF")); Serial.print(F("STATUS pass=")); Serial.print(inPass); Serial.print(F(" photo_pin=")); Serial.print(digitalRead(PIN_PASS));
      Serial.print(F(" blocked_level=")); Serial.print(passBlockedLevel); Serial.print(F(" sat_mode=")); printModeName(satMode);
      Serial.print(F(" rx=")); Serial.print(rxFrames); Serial.print(F(" crc_err=")); Serial.print(crcErr);
      Serial.print(F(" ack_ok=")); Serial.print(acksOk); Serial.print(F(" ack_fail=")); Serial.print(acksFail);
      Serial.print(F(" lap=")); Serial.print(lapMs); Serial.print(F(" pass=")); Serial.print(passMs);
      Serial.print(F(" stack_free=")); Serial.print(uxTaskGetStackHighWaterMark(NULL)); logEnd();
    } else if (!strcmp(line, "beacon")) passEdge(true, millis());
    else if (!strcmp(line, "los")) passEdge(false, millis());
    else if (!strcmp(line, "lapreset")) { lapMs = lapSum = passStartMs = 0; passMs = lapCount = 0; logLine(F("INF"), F("LAP statistics reset")); }
    else if (!strcmp(line, "clear")) sendCmd(P3_CMD_SAFE_CLEAR, F("SAFE_CLEAR"));
    else if (!strcmp(line, "safe")) sendCmd(P3_CMD_SAFE_ENTER, F("SAFE_ENTER"));
    else if (!strcmp(line, "down")) sendCmd(P3_CMD_DOWNLINK_REQ, F("DOWNLINK_REQ"));
    else if (!strcmp(line, "fault")) sendCmdArg(P3_CMD_FAULT_INJECT, F("FAULT_INJECT"), 1);
    else if (!strncmp(line, "feat ", 5)) sendCmdArg(P3_CMD_FEATURE_SET, F("FEATURE_SET"), (uint8_t)strtol(line + 5, NULL, 16));
    else if (!strcmp(line, "ping")) { uint8_t p[4]; p3_put_u32(p, millis()); radioSendSeq(P3_T_PING, ++txSeq, p, 4); logLine(F("INF"), F("PING sent")); }
    else if (!strcmp(line, "pol")) { passBlockedLevel = !passBlockedLevel; logLine(F("INF"), F("photointerrupter polarity inverted")); }
    else if (!strncmp(line, "buz ", 4)) { buzLevel = (uint8_t)constrain(atoi(line + 4), 0, 2); logBegin(F("INF")); Serial.print(F("BUZZER level=")); Serial.print(buzLevel); Serial.print(F(" (0 off, 1 quiet, 2 loud)")); logEnd(); }
    else if (!strcmp(line, "raw")) { rawDump = !rawDump; Serial.print(F("RAW dump ")); Serial.println(rawDump); }
    else if (!strcmp(line, "atrx")) {
      char c; uint32_t t0;
      digitalWrite(PIN_SET, LOW); vTaskDelay(pdMS_TO_TICKS(80));
      while (radio.available()) radio.read();
      radio.print(F("AT+RX"));
      t0 = millis(); Serial.print(F("AT+RX reply: "));
      while (millis() - t0 < 600) { if (radio.available()) { c = radio.read(); Serial.print(c >= 32 ? c : ' '); } else vTaskDelay(1); }
      Serial.println();
      digitalWrite(PIN_SET, HIGH); vTaskDelay(pdMS_TO_TICKS(80));
    }
    else if (!strcmp(line, "at")) {
      char resp[12]; uint8_t n = 0; uint32_t t0;
      digitalWrite(PIN_SET, LOW); vTaskDelay(pdMS_TO_TICKS(80));
      while (radio.available()) radio.read();
      radio.print(F("AT"));
      t0 = millis();
      while (millis() - t0 < 500 && n < sizeof(resp) - 1) { if (radio.available()) { char c = radio.read(); if (c >= 32) resp[n++] = c; } else vTaskDelay(1); }
      resp[n] = 0;
      digitalWrite(PIN_SET, HIGH); vTaskDelay(pdMS_TO_TICKS(80));
      logBegin(strstr(resp, "OK") ? F("INF") : F("ERR")); Serial.print(F("HC12_AT reply='")); Serial.print(resp);
      Serial.print(strstr(resp, "OK") ? F("' OK") : F("' FAIL (D8<-TXD, D9->RXD, D12->SET, 5V/GND) -> E-RADIO-AT")); logEnd();
    } else { logBegin(F("WRN")); Serial.print(F("unknown '")); Serial.print(line); Serial.print(F("' (help)")); logEnd(); }
  }
}

static void PassTask(void *)
{
  uint8_t prevBtn = 0x07;
  EIFR = bit(INTF0);                                    /* 부팅 중 쌓인 엣지 플래그 제거 */
  attachInterrupt(digitalPinToInterrupt(PIN_PASS), passIsr, CHANGE);
  for (;;) {
    xSemaphoreTake(passSem, pdMS_TO_TICKS(30));         /* 포토인터럽터 인터럽트 또는 30 ms */
    vTaskDelay(pdMS_TO_TICKS(5));                       /* 떨림 제거 */
    { /* 디바운스: HC-12 송신 순간 D2가 짧게 튀는 것 무시 -> 같은 값이 80 ms 이상 유지돼야 인정 */
      static bool cand; static uint32_t candSince, candEdge;
      bool blk = digitalRead(PIN_PASS) == passBlockedLevel;
      uint32_t t; noInterrupts(); t = edgeMs; interrupts();
      if (blk != cand) { cand = blk; candSince = millis(); candEdge = t ? t : candSince; }
      else if (blk != inPass && millis() - candSince >= 80) passEdge(blk, candEdge);
    }

    uint8_t b = (digitalRead(PIN_BTN1) ? 1 : 0) | (digitalRead(PIN_BTN2) ? 2 : 0) | (digitalRead(PIN_BTN3) ? 4 : 0);
    uint8_t pressed = 0;
    { /* 디바운스 (12/12): HC-12 송신 때 버튼선(D6)이 짧게 LOW로 튀어 SAFE_ENTER가 혼자 나감 -> 같은 값이 60 ms 이상 유지돼야 인정 */
      static uint8_t bCand = 0x07; static uint32_t bSince;
      if (b != bCand) { bCand = b; bSince = millis(); }
      else if (b != prevBtn && millis() - bSince >= 60) { pressed = prevBtn & ~b; prevBtn = b; }   /* HIGH → LOW */
    }
    if (pressed & 1) sendCmd(P3_CMD_SAFE_CLEAR, F("SAFE_CLEAR (button1)"));
    if (pressed & 2) sendCmd(P3_CMD_SAFE_ENTER, F("SAFE_ENTER (button2)"));
    if (pressed & 4) sendCmd(P3_CMD_DOWNLINK_REQ, F("DOWNLINK_REQ (button3)"));
    console();
  }
}

void setup()
{
  Serial.begin(115200);
  radio.begin(9600);
  pinMode(PIN_SET, OUTPUT); digitalWrite(PIN_SET, HIGH);
  pinMode(PIN_PASS, INPUT_PULLUP);
  pinMode(PIN_BUZ, OUTPUT);
  pinMode(PIN_R, OUTPUT); pinMode(PIN_G, OUTPUT); pinMode(PIN_B, OUTPUT);
  pinMode(PIN_BTN1, INPUT_PULLUP); pinMode(PIN_BTN2, INPUT_PULLUP); pinMode(PIN_BTN3, INPUT_PULLUP);
  randomSeed(analogRead(A5));
  p3_parser_init(&parser);

  Serial.println();
  Serial.println(F("=========================================="));
  Serial.println(F(" P3 GROUND STATION (Uno, FreeRTOS) fw 1.1.0-dev"));
  Serial.println(F(" HC-12 D8/D9 9600 | photointerrupter D2 | type help"));
  Serial.println(F("=========================================="));

  /* 힙 여유 확보: 라이브러리 기본 힙 끝(RAMEND-128)이면 Idle/Timer 태스크 생성 때 malloc이 아슬아슬하게 실패할 수 있음.
     스케줄러 시작 뒤 main 스택은 안 쓰이므로 setup/스케줄러 시작 중 필요한 깊이(~60 B)만 남김. */
  { extern char *__malloc_heap_end; __malloc_heap_end = (char *)(RAMEND - 96); }
  txMutex = xSemaphoreCreateMutex();
  logMutex = xSemaphoreCreateMutex();
  ackSem = xSemaphoreCreateBinary();
  passSem = xSemaphoreCreateBinary();
  buzTimer = xTimerCreate("buz", pdMS_TO_TICKS(500), pdFALSE, NULL, buzzOff);
  satTimer = xTimerCreate("sat", pdMS_TO_TICKS(1000), pdTRUE, NULL, satWatch);
  if (!txMutex || !logMutex || !ackSem || !passSem || !buzTimer || !satTimer) { Serial.println(F("[GND][ERR] OUT_OF_RAM creating objects -> E-UNO-RAM")); for (;;); }
  xTimerStart(satTimer, 0);
  /* attachInterrupt는 PassTask 시작 시 수행: 스케줄러 시작 전에 ISR이 yield하면 리셋 루프 */

  if (xTaskCreate(RadioTask, "Radio", 200, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(PassTask, "Pass", 160, NULL, 2, NULL) != pdPASS) {
    Serial.println(F("[GND][ERR] OUT_OF_RAM creating tasks -> E-UNO-RAM")); for (;;);
  }
  /* 부팅 점검: RGB 순서대로, 부저 짧게 */
  /* 스케줄러 시작 전이라 delay()(=vTaskDelay)를 쓰면 멈춤 -> busy-wait 사용 */
  rgb(1, 0, 0); _delay_ms(150); rgb(0, 1, 0); _delay_ms(150); rgb(0, 0, 1); _delay_ms(150); rgb(0, 0, 0);
  if (buzLevel) tone(PIN_BUZ, buzLevel == 1 ? 400 : 1500, buzLevel == 1 ? 40 : 80);
  Serial.print(F("[GND][INF][t=")); Serial.print(millis()); Serial.print(F("] SELFTEST photointerrupter_pin=")); Serial.print(digitalRead(PIN_PASS));
  Serial.print(F(" (block it: value must change) free_ram~")); Serial.println(freeRam());
}

void loop() { }   /* FreeRTOS idle task에서 호출됨 — 사용 안 함 */

/* ---- 12/12: 스택 넘침·malloc 실패를 시리얼로 알림 (라이브러리 기본은 D13 LED만 깜빡임) ---- */
extern "C" void vApplicationStackOverflowHook(TaskHandle_t, char *name)
{
  Serial.print(F("\n[GND][ERR] STACK_OVERFLOW task=")); Serial.println(name); Serial.flush();
  for (;;) { }
}
extern "C" void vApplicationMallocFailedHook(void)
{
  Serial.println(F("\n[GND][ERR] MALLOC_FAILED")); Serial.flush();
  for (;;) { }
}
