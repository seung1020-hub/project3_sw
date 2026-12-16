/*
 * uno_eps.ino — 위성 전력(EPS) Arduino Uno (FreeRTOS)
 *
 *  핀: A0 = 조도센서(LDR) 출력, D8 = Zybo JD3 에서 오는 선 (AltSoftSerial RX), D9 = Zybo JD4 로 가는 선 (TX, 1k/2k 분압 필수!)
 *      D4, D5 = 부하 LED (카메라·무선 전력이라고 가정), D6, D7, D10, D11 = 전력 토큰 LED (남은 토큰 수)
 *  USB(Serial 115200): 디버그 로그, 'help'
 *
 *  동작: 조도 → 낮/일식 판단 → 가상 배터리 충전/방전 → 100 ms마다 Zybo로 POWER 보고
 *        전력 토큰 4개 = counting semaphore. 부하(LED)를 켤 때 토큰을 가져가고 끌 때 돌려줌.
 *        Zybo가 저전력/SAFE 모드를 알려오면 부하를 꺼서 토큰 반납.
 *
 *  Task        우선순위  FreeRTOS 기능
 *  PowerTask      2      vTaskDelayUntil(100 ms), counting semaphore(토큰), mutex(송신)
 *  LinkTask       2      Zybo MODE 수신 → 부하 조절, 콘솔
 */
#include <Arduino_FreeRTOS.h>
#include <semphr.h>
#include <AltSoftSerial.h>
extern "C" {
#include "p3_proto.h"
}

#define PIN_LDR A0
const uint8_t LOAD_PIN[2]  = { 4, 5 };
const uint8_t TOKEN_PIN[4] = { 6, 7, 10, 11 };

AltSoftSerial zybo;
static SemaphoreHandle_t tokens, txMutex, logMutex;
static p3_parser_t parser;
static uint8_t seq, satMode = P3_MODE_NOMINAL, loadOn[2];
static int16_t ldr, thr = 150;            /* 이 값보다 어두우면 일식 (12/16: 300 → 150, 무대 태양 LED 밝기에 맞춤) */
static int8_t force = -1;                 /* -1 자동, 0 강제 낮, 1 강제 일식 */
static uint16_t battX10 = 800;            /* 80.0 % */
static uint16_t rxFrames, crcErr;
static uint32_t lastModeMs;

static void logBegin(const __FlashStringHelper *lv)
{
  xSemaphoreTake(logMutex, portMAX_DELAY);
  Serial.print(F("[EPS][")); Serial.print(lv); Serial.print(F("][t=")); Serial.print(millis()); Serial.print(F("] "));
}
static void logEnd() { Serial.println(); xSemaphoreGive(logMutex); }

static void send(uint8_t type, const uint8_t *p, uint8_t len)
{
  uint8_t buf[P3_MAX_FRAME];
  size_t n = p3_encode(buf, type, ++seq, p, len);
  xSemaphoreTake(txMutex, portMAX_DELAY);
  zybo.write(buf, n);
  xSemaphoreGive(txMutex);
}

static void showTokens()
{
  uint8_t n = (uint8_t)uxSemaphoreGetCount(tokens);
  for (uint8_t i = 0; i < 4; i++) digitalWrite(TOKEN_PIN[i], i < n ? HIGH : LOW);
}

/* 부하 켜기 = 토큰 1개 가져가기, 끄기 = 반납 */
static void setLoad(uint8_t i, bool on)
{
  if (on == (bool)loadOn[i]) return;
  if (on) {
    if (xSemaphoreTake(tokens, 0) != pdTRUE) { logBegin(F("WRN")); Serial.print(F("NO_TOKEN load")); Serial.print(i); Serial.print(F(" stays off")); logEnd(); return; }
  } else xSemaphoreGive(tokens);
  loadOn[i] = on;
  digitalWrite(LOAD_PIN[i], on);
  showTokens();
}

static void applyMode()
{
  bool on = (satMode == P3_MODE_NOMINAL);
  setLoad(0, on);                                   /* 카메라 전력 */
  setLoad(1, satMode != P3_MODE_SAFE);              /* 무선 전력 (저전력에서도 유지) */
}

static void PowerTask(void *)
{
  TickType_t last = xTaskGetTickCount();
  uint8_t eclipsePrev = 0xFF, n = 0;
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(100));
    ldr = analogRead(PIN_LDR);
    uint8_t eclipse = force >= 0 ? force : (ldr < thr);
    /* 가상 배터리: 낮 +0.3%/s, 일식 -0.2%/s, 부하 1개당 -0.1%/s (100 ms 단위) */
    int16_t d = eclipse ? -2 : 3;
    d -= loadOn[0] + loadOn[1];
    int16_t b = (int16_t)battX10 + (d > 0 ? (n % 10 < d ? 1 : 0) : -(n % 10 < -d ? 1 : 0));
    battX10 = (uint16_t)constrain(b, 0, 1000);
    n++;
    if (eclipse != eclipsePrev) {
      logBegin(F("INF")); Serial.print(eclipse ? F("ECLIPSE (dark) ldr=") : F("SUN ldr=")); Serial.print(ldr); Serial.print(F(" thr=")); Serial.print(thr); logEnd();
      eclipsePrev = eclipse;
    }
    uint8_t p[5];
    p[0] = P3_BOARD_EPS;
    p[1] = (uint8_t)(ldr >> 2);
    p[2] = (uint8_t)(battX10 / 10);
    p[3] = (uint8_t)uxSemaphoreGetCount(tokens);
    p[4] = eclipse;
    send(P3_T_POWER, p, 5);                          /* Zybo는 이것을 heartbeat로도 씀 */
    if (lastModeMs && millis() - lastModeMs > 2000) {
      logBegin(F("WRN")); Serial.print(F("ZYBO_SILENT no MODE msg >2s (D8<-JD3 wire? Zybo running?)")); logEnd();
      lastModeMs = 0;
    }
  }
}

static char line[16];
static uint8_t lineLen;
static void console()
{
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (lineLen < sizeof(line) - 1) line[lineLen++] = c; continue; }
    if (!lineLen) continue;
    line[lineLen] = 0; lineLen = 0;
    if (!strcmp(line, "help")) { logBegin(F("INF")); Serial.print(F("cmds: status | thr <0-1023> | sun | dark | auto | batt <0-100>")); logEnd(); }
    else if (!strcmp(line, "status")) {
      logBegin(F("INF")); Serial.print(F("STATUS ldr=")); Serial.print(ldr); Serial.print(F(" thr=")); Serial.print(thr);
      Serial.print(F(" batt=")); Serial.print(battX10 / 10); Serial.print(F("% tokens=")); Serial.print(uxSemaphoreGetCount(tokens));
      Serial.print(F(" loads=")); Serial.print(loadOn[0]); Serial.print(loadOn[1]); Serial.print(F(" sat_mode=")); Serial.print(p3_mode_name(satMode));
      Serial.print(F(" rx=")); Serial.print(rxFrames); Serial.print(F(" crc_err=")); Serial.print(crcErr);
      Serial.print(F(" stack_free=")); Serial.print(uxTaskGetStackHighWaterMark(NULL)); logEnd();
    }
    else if (!strncmp(line, "thr ", 4)) { thr = atoi(line + 4); logBegin(F("INF")); Serial.print(F("thr=")); Serial.print(thr); logEnd(); }
    else if (!strcmp(line, "sun")) force = 0;
    else if (!strcmp(line, "dark")) force = 1;
    else if (!strcmp(line, "auto")) force = -1;
    else if (!strncmp(line, "batt ", 5)) battX10 = (uint16_t)atoi(line + 5) * 10;
    else { logBegin(F("WRN")); Serial.print(F("unknown (help)")); logEnd(); }
  }
}

static void LinkTask(void *)
{
  for (;;) {
    while (zybo.available()) {
      int r = p3_parser_feed(&parser, (uint8_t)zybo.read());
      if (r == 1) {
        rxFrames++;
        if (parser.f.type == P3_T_MODE && parser.f.len >= 1) {
          if (!lastModeMs) { logBegin(F("INF")); Serial.print(F("ZYBO_CONNECTED")); logEnd(); }
          lastModeMs = millis();
          if (parser.f.payload[0] != satMode) {
            satMode = parser.f.payload[0];
            logBegin(F("INF")); Serial.print(F("MODE ")); Serial.print(p3_mode_name(satMode)); logEnd();
            applyMode();
          }
        } else if (parser.f.type == P3_T_PING) send(P3_T_PONG, parser.f.payload, parser.f.len);
      } else if (r < 0) { crcErr++; logBegin(F("WRN")); Serial.print(F("RX_CRC_ERR -> E-LINK-CRC")); logEnd(); }
    }
    console();
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}

/* setup()은 FreeRTOS 시작 전: 라이브러리가 delay()를 vTaskDelay()로 바꾸므로 여기서 쓰면 setup이 꼬임 → 바쁜 대기 */
static void bootWait(uint16_t ms) { while (ms--) delayMicroseconds(1000); }

void setup()
{
  Serial.begin(115200);
  zybo.begin(9600);
  for (uint8_t i = 0; i < 2; i++) pinMode(LOAD_PIN[i], OUTPUT);
  for (uint8_t i = 0; i < 4; i++) pinMode(TOKEN_PIN[i], OUTPUT);
  p3_parser_init(&parser);
  Serial.println();
  Serial.println(F("=========================================="));
  Serial.println(F(" P3 EPS (power) Uno, FreeRTOS fw 1.0.0"));
  Serial.println(F(" Zybo link D8(RX)/D9(TX) 9600 | LDR A0 | help"));
  Serial.println(F("=========================================="));
  tokens = xSemaphoreCreateCounting(4, 4);
  txMutex = xSemaphoreCreateMutex();
  logMutex = xSemaphoreCreateMutex();
  if (!tokens || !txMutex || !logMutex) { Serial.println(F("[EPS][ERR] OUT_OF_RAM -> E-UNO-RAM")); for (;;); }
  /* 부팅 점검: LED 전부 한 번 켜기 */
  for (uint8_t i = 0; i < 4; i++) digitalWrite(TOKEN_PIN[i], HIGH);
  for (uint8_t i = 0; i < 2; i++) digitalWrite(LOAD_PIN[i], HIGH);
  bootWait(400);
  for (uint8_t i = 0; i < 2; i++) digitalWrite(LOAD_PIN[i], LOW);
  applyMode();
  Serial.print(F("[EPS][INF][t=")); Serial.print(millis()); Serial.print(F("] SELFTEST ldr=")); Serial.print(analogRead(PIN_LDR));
  Serial.println(F(" (cover the sensor: value must drop)"));
  if (xTaskCreate(PowerTask, "Power", 200, NULL, 2, NULL) != pdPASS || xTaskCreate(LinkTask, "Link", 200, NULL, 2, NULL) != pdPASS) {
    Serial.println(F("[EPS][ERR] OUT_OF_RAM creating tasks -> E-UNO-RAM")); for (;;);
  }
}

void loop() { }
