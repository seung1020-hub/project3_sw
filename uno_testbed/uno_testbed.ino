/*
 * uno_testbed.ino — 테스트베드(무대) Arduino Uno (FreeRTOS) — 다른 보드와 통신하지 않음
 *
 *  핀: D5 = 모터 드라이버 ENA (PWM 속도), D7/D8 = IN1/IN2 (방향, 한 방향 고정)
 *      D9 / D10 / D11 = 산불 LED A / B / C (PWM으로 불꽃처럼 깜빡임), D4 = 시나리오 버튼 (INPUT_PULLUP)
 *  USB(Serial 115200): 'help'
 *
 *  시나리오 (버튼 누를 때마다 다음): 0 모두 끔 → 1 A → 2 B → 3 C → 4 A+B+C → 0 ...
 *
 *  Task         우선순위  FreeRTOS 기능
 *  MotorTask       2      부드럽게 가속(ramp), vTaskDelayUntil
 *  FireTask        1      불꽃 깜빡임 50 ms, queue로 시나리오 받음
 *  ButtonTask      2      버튼·콘솔 → queue로 시나리오 전달
 */
#include <Arduino_FreeRTOS.h>
#include <queue.h>

#define PIN_ENA 5
#define PIN_IN1 7
#define PIN_IN2 8
#define PIN_BTN 4
const uint8_t FIRE_PIN[3] = { 9, 10, 11 };

static QueueHandle_t scenQ;
static volatile uint8_t targetSpeed = 150, curSpeed;
static uint8_t scenario;

static void logs(const __FlashStringHelper *m, int v)
{
  Serial.print(F("[TST][INF][t=")); Serial.print(millis()); Serial.print(F("] ")); Serial.print(m); Serial.println(v);
}

static void MotorTask(void *)
{
  TickType_t last = xTaskGetTickCount();
  digitalWrite(PIN_IN1, HIGH); digitalWrite(PIN_IN2, LOW);       /* 한 방향 */
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(60));
    if (curSpeed < targetSpeed) curSpeed++;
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

static void setScenario(uint8_t s)
{
  scenario = s % 5;
  xQueueOverwrite(scenQ, &scenario);
  logs(F("SCENARIO "), scenario);
}

static void ButtonTask(void *)
{
  uint8_t prev = HIGH;
  char line[12]; uint8_t n = 0;
  for (;;) {
    uint8_t b = digitalRead(PIN_BTN);
    if (prev == HIGH && b == LOW) setScenario(scenario + 1);
    prev = b;
    while (Serial.available()) {
      char c = Serial.read();
      if (c != '\n' && c != '\r') { if (n < sizeof(line) - 1) line[n++] = c; continue; }
      if (!n) continue;
      line[n] = 0; n = 0;
      if (!strcmp(line, "help")) Serial.println(F("help | s 0..4 (scenario) | speed 0..255 | stop | status"));
      else if (line[0] == 's' && line[1] == ' ') setScenario((uint8_t)atoi(line + 2));
      else if (!strncmp(line, "speed ", 6)) { targetSpeed = (uint8_t)atoi(line + 6); logs(F("SPEED "), targetSpeed); }
      else if (!strcmp(line, "stop")) { targetSpeed = 0; logs(F("SPEED "), 0); }
      else if (!strcmp(line, "status")) { logs(F("STATUS speed="), curSpeed); logs(F("STATUS scenario="), scenario); logs(F("STATUS stack_free="), uxTaskGetStackHighWaterMark(NULL)); }
      else Serial.println(F("unknown (help)"));
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

void setup()
{
  Serial.begin(115200);
  pinMode(PIN_ENA, OUTPUT); pinMode(PIN_IN1, OUTPUT); pinMode(PIN_IN2, OUTPUT);
  pinMode(PIN_BTN, INPUT_PULLUP);
  for (uint8_t i = 0; i < 3; i++) pinMode(FIRE_PIN[i], OUTPUT);
  Serial.println(F("\n=========================================="));
  Serial.println(F(" P3 TESTBED (turntable + fire LEDs) fw 1.0.0"));
  Serial.println(F(" button D4 = next scenario | help"));
  Serial.println(F("=========================================="));
  /* 부팅 점검: 산불 LED A, B, C 차례로 */
  for (uint8_t i = 0; i < 3; i++) { digitalWrite(FIRE_PIN[i], HIGH); delay(250); digitalWrite(FIRE_PIN[i], LOW); }
  scenQ = xQueueCreate(1, 1);
  if (!scenQ || xTaskCreate(MotorTask, "Motor", 128, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(FireTask, "Fire", 128, NULL, 1, NULL) != pdPASS ||
      xTaskCreate(ButtonTask, "Btn", 192, NULL, 2, NULL) != pdPASS) { Serial.println(F("[TST][ERR] OUT_OF_RAM")); for (;;); }
  logs(F("SELFTEST fire LEDs A,B,C blinked once; motor ramps to "), targetSpeed);
}

void loop() { }
