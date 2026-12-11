/*
 * uno_testbed.ino — 테스트베드(무대) Arduino Uno (FreeRTOS) — 다른 보드와 통신하지 않음
 *
 *  핀: D5 = 모터 드라이버 ENA (PWM 속도), D7/D8 = IN1/IN2 (방향)
 *      D9 / D10 / D11 = 산불 LED A / B / C (PWM으로 불꽃처럼 깜빡임), D4 = 시나리오 버튼 (INPUT_PULLUP)
 *      D2 = 포토인터럽터 OUT (지상국과 같은 신호선, INT0), D3 = 태양 LED (밝은 LED면 트랜지스터로)
 *  USB(Serial 115200): 'help'
 *
 *  시나리오 (버튼 누를 때마다 다음): 0 모두 끔 → 1 A → 2 B → 3 C → 4 A+B+C → 0 ...
 *
 *  회전
 *   - speed N / stop : 한 방향 연속 회전 (최종 시스템)
 *   - lap  : 차광판이 포토인터럽터를 다시 가리기 시작하면 정지 (처음엔 차광판까지, 그다음부터 정확히 한 바퀴)
 *   - back : 반대 방향으로 같은 방식 (USB 선 풀기)
 *   한 바퀴 동안 돌았으면 "LAP period=…"를 출력 (지상국 값과 비교용)
 *
 *  일식 (SunTask): 패스 시작(차광판이 가리기 시작) 시각을 기준으로
 *   ecl_start% 지점에서 태양 LED를 끄고 ecl_len% 동안 유지 (한 바퀴 시간은 직접 잰 값, 처음엔 40초)
 *
 *  Task         우선순위  FreeRTOS 기능
 *  MotorTask       2      부드럽게 가속(ramp), vTaskDelayUntil
 *  FireTask        1      불꽃 깜빡임 50 ms, queue로 시나리오 받음
 *  ButtonTask      2      버튼·콘솔 → queue로 시나리오 전달, lap/back 정지
 *  SunTask         3      포토인터럽터 ISR → binary semaphore → vTaskDelayUntil로 일식 시작·끝
 */
#include <Arduino_FreeRTOS.h>
#include <queue.h>
#include <semphr.h>

#define PIN_ENA  5
#define PIN_IN1  7
#define PIN_IN2  8
#define PIN_BTN  4
#define PIN_PASS 2
#define PIN_SUN  3
const uint8_t FIRE_PIN[3] = { 9, 10, 11 };

static QueueHandle_t scenQ;
static SemaphoreHandle_t passSem;
static volatile uint8_t targetSpeed = 150, curSpeed;
static uint8_t scenario;

/* 포토인터럽터 */
static uint8_t passBlockedLevel = HIGH;        /* 가려졌을 때 레벨 ('pol'로 반전) */
static volatile uint32_t passStartMs, prevPassStartMs;
static volatile uint8_t passFlag;              /* ISR → ButtonTask: 새 패스 시작 */
static uint32_t lapMs = 40000UL;               /* 직접 잰 한 바퀴 시간 (처음엔 40초) */

/* 회전 모드: 0 연속, 1 lap, 2 back */
static uint8_t lapMode, lapSpeed = 150;
static bool reverseDir;
static uint32_t lapStartMs;

/* 일식 */
static uint8_t eclStartPct = 50, eclLenPct = 35, sunMode = 2;   /* sunMode 0 끔, 1 켬, 2 자동 */
static bool sunOn = true;

static void logs(const __FlashStringHelper *m, long v)
{
  Serial.print(F("[TST][INF][t=")); Serial.print(millis()); Serial.print(F("] ")); Serial.print(m); Serial.println(v);
}

static void setDir(bool rev) { reverseDir = rev; digitalWrite(PIN_IN1, rev ? LOW : HIGH); digitalWrite(PIN_IN2, rev ? HIGH : LOW); }
static void sun(bool on) { sunOn = on; digitalWrite(PIN_SUN, on ? HIGH : LOW); }

static void MotorTask(void *)
{
  TickType_t last = xTaskGetTickCount();
  setDir(false);                                                 /* 기본: 한 방향 */
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(60));
    if (lapMode) curSpeed = targetSpeed;                         /* lap/back은 바로 그 속도 (한 바퀴 시간 왜곡 줄임) */
    else if (curSpeed < targetSpeed) curSpeed++;
    else if (curSpeed > targetSpeed) curSpeed--;
    analogWrite(PIN_ENA, curSpeed);
  }
}

static void FireTask(void *)
{
  uint8_t s = 0;
  for (;;) {
    xQueueReceive(scenQ, &s, pdMS_TO_TICKS(50));     /* 새 시나리오 or 50 ms */
    for (uint8_t i = 0; i < 3; i++) {
      bool on = (s == i + 1) || (s == 4);
      analogWrite(FIRE_PIN[i], on ? (uint8_t)random(120, 256) : 0);   /* 불꽃 흔들림 */
    }
  }
}

/* 포토인터럽터: 가리기 시작하는 순간만 "패스 시작" (200 ms 안의 떨림은 무시) */
static void passIsr()
{
  if (digitalRead(PIN_PASS) != passBlockedLevel) return;
  uint32_t t = millis();
  if (t - passStartMs < 200) return;
  prevPassStartMs = passStartMs;
  passStartMs = t;
  passFlag = 1;
  BaseType_t w = pdFALSE;
  xSemaphoreGiveFromISR(passSem, &w);
  if (w) taskYIELD();
}

static uint16_t msToTicks(uint32_t ms) { return (uint16_t)(ms / portTICK_PERIOD_MS); }

/* 일식: 패스 시작을 기준으로 시각 계산 → vTaskDelayUntil로 정확히 끄고 켬 */
static void SunTask(void *)
{
  for (;;) {
    xSemaphoreTake(passSem, portMAX_DELAY);
    if (sunMode != 2) continue;
    TickType_t base = xTaskGetTickCount();
    uint32_t startMs = lapMs * eclStartPct / 100, lenMs = lapMs * eclLenPct / 100;
    vTaskDelayUntil(&base, msToTicks(startMs));
    if (sunMode != 2) continue;
    sun(false); logs(F("SUN off (eclipse) for ms="), lenMs);
    vTaskDelayUntil(&base, msToTicks(lenMs));
    if (sunMode == 2) { sun(true); logs(F("SUN on"), 0); }
  }
}

static void setScenario(uint8_t s)
{
  scenario = s % 5;
  xQueueOverwrite(scenQ, &scenario);
  logs(F("SCENARIO "), scenario);
}

static void startLap(bool rev)
{
  setDir(rev);
  lapMode = rev ? 2 : 1;
  lapStartMs = millis();
  targetSpeed = lapSpeed;
  logs(rev ? F("BACK start, stop at next flag. speed=") : F("LAP start, stop at next flag. speed="), lapSpeed);
}

static void onPassStart()
{
  uint32_t t, prev;
  noInterrupts(); t = passStartMs; prev = prevPassStartMs; interrupts();
  if (prev && t - prev > 3000 && t - prev < 600000UL && (!lapMode || prev >= lapStartMs)) {
    lapMs = t - prev;                                            /* 연속으로 돌았을 때만 한 바퀴 시간 */
    logs(F("LAP period="), lapMs);
  }
  if (lapMode) {
    targetSpeed = 0; curSpeed = 0; analogWrite(PIN_ENA, 0);
    logs(lapMode == 2 ? F("BACK done (flag), ms=") : F("LAP done (flag), ms="), t - lapStartMs);
    lapMode = 0;
    setDir(false);
  }
}

static void ButtonTask(void *)
{
  uint8_t prev = HIGH;
  char line[16]; uint8_t n = 0;
  for (;;) {
    uint8_t b = digitalRead(PIN_BTN);
    if (prev == HIGH && b == LOW) setScenario(scenario + 1);
    prev = b;
    if (passFlag) { passFlag = 0; onPassStart(); }
    while (Serial.available()) {
      char c = Serial.read();
      if (c != '\n' && c != '\r') { if (n < sizeof(line) - 1) line[n++] = c; continue; }
      if (!n) continue;
      line[n] = 0; n = 0;
      if (!strcmp(line, "help")) Serial.println(F("help | s 0..4 | speed 0..255 | stop | lap | back | lapspeed N | sun on/off/auto | ecl START% LEN% | pol | status"));
      else if (line[0] == 's' && line[1] == ' ') setScenario((uint8_t)atoi(line + 2));
      else if (!strncmp(line, "speed ", 6)) { lapMode = 0; setDir(false); targetSpeed = (uint8_t)atoi(line + 6); logs(F("SPEED "), targetSpeed); }
      else if (!strcmp(line, "stop")) { lapMode = 0; targetSpeed = 0; logs(F("SPEED "), 0); }
      else if (!strcmp(line, "lap")) startLap(false);
      else if (!strcmp(line, "back")) startLap(true);
      else if (!strncmp(line, "lapspeed ", 9)) { lapSpeed = (uint8_t)atoi(line + 9); logs(F("LAPSPEED "), lapSpeed); }
      else if (!strcmp(line, "sun on")) { sunMode = 1; sun(true); logs(F("SUN manual on"), 1); }
      else if (!strcmp(line, "sun off")) { sunMode = 0; sun(false); logs(F("SUN manual off"), 0); }
      else if (!strcmp(line, "sun auto")) { sunMode = 2; sun(true); logs(F("SUN auto (eclipse by pass timing)"), 2); }
      else if (!strncmp(line, "ecl ", 4)) {
        char *sp = strchr(line + 4, ' ');
        eclStartPct = (uint8_t)atoi(line + 4);
        if (sp) eclLenPct = (uint8_t)atoi(sp + 1);
        logs(F("ECLIPSE start%="), eclStartPct); logs(F("ECLIPSE len%="), eclLenPct);
      }
      else if (!strcmp(line, "pol")) { passBlockedLevel = !passBlockedLevel; logs(F("PHOTO polarity blocked_level="), passBlockedLevel); }
      else if (!strcmp(line, "status")) {
        logs(F("STATUS speed="), curSpeed); logs(F("STATUS dir_reverse="), reverseDir); logs(F("STATUS lap_mode="), lapMode);
        logs(F("STATUS lap_ms="), lapMs); logs(F("STATUS photo_pin="), digitalRead(PIN_PASS));
        logs(F("STATUS sun="), sunOn); logs(F("STATUS scenario="), scenario);
        logs(F("STATUS stack_free="), uxTaskGetStackHighWaterMark(NULL));
      }
      else Serial.println(F("unknown (help)"));
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

/* setup()은 FreeRTOS 시작 전: 라이브러리가 delay()를 vTaskDelay()로 바꾸므로 여기서 쓰면 setup이 꼬임 → 바쁜 대기 */
static void bootWait(uint16_t ms) { while (ms--) delayMicroseconds(1000); }

void setup()
{
  Serial.begin(115200);
  pinMode(PIN_ENA, OUTPUT); pinMode(PIN_IN1, OUTPUT); pinMode(PIN_IN2, OUTPUT);
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_PASS, INPUT_PULLUP);
  pinMode(PIN_SUN, OUTPUT);
  for (uint8_t i = 0; i < 3; i++) pinMode(FIRE_PIN[i], OUTPUT);
  Serial.println(F("\n=========================================="));
  Serial.println(F(" P3 TESTBED (turntable + fire/sun LEDs) fw 1.1.0-dev"));
  Serial.println(F(" button D4 = next scenario | photointerrupter D2 | sun D3 | help"));
  Serial.println(F("=========================================="));
  /* 부팅 점검: 산불 LED A, B, C 차례로, 태양 LED 켬 */
  for (uint8_t i = 0; i < 3; i++) { digitalWrite(FIRE_PIN[i], HIGH); bootWait(250); digitalWrite(FIRE_PIN[i], LOW); }
  sun(true);
  scenQ = xQueueCreate(1, 1);
  passSem = xSemaphoreCreateBinary();
  if (!scenQ || !passSem || xTaskCreate(MotorTask, "Motor", 128, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(FireTask, "Fire", 128, NULL, 1, NULL) != pdPASS ||
      xTaskCreate(ButtonTask, "Btn", 208, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(SunTask, "Sun", 128, NULL, 3, NULL) != pdPASS) { Serial.println(F("[TST][ERR] OUT_OF_RAM")); for (;;); }
  attachInterrupt(digitalPinToInterrupt(PIN_PASS), passIsr, CHANGE);
  logs(F("SELFTEST fire LEDs A,B,C blinked once, sun on; motor ramps to "), targetSpeed);
  logs(F("SELFTEST photointerrupter_pin="), digitalRead(PIN_PASS));
}

void loop() { }
