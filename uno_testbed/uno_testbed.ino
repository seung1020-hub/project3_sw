/*
 * uno_testbed.ino — 테스트베드(무대) Arduino Uno (FreeRTOS) — 다른 보드와 통신하지 않음
 *
 *  핀
 *   D5  = L298N ENA (모터 1 PWM, 점퍼 캡 빼고 연결)   D7 / D8   = IN1 / IN2
 *   D6  = L298N ENB (모터 2 PWM, 점퍼 캡 빼고 연결)   D12 / D13 = IN3 / IN4   (TWO_MOTORS 1일 때)
 *   D9 / D10 / D11 = 산불 LED A / B / C (각 220 옴, PWM으로 불꽃처럼 깜빡임)
 *   D4  = 시나리오 버튼 (반대쪽 GND, INPUT_PULLUP)
 *   D2  = 포토인터럽터 OUT (지상국 D2와 같은 신호선, INT0)
 *   D3  = 태양 LED (여러 개면 NPN 트랜지스터로: D3 - 1k - 베이스)
 *   L298N GND = 모터 전원(-) + Uno GND (공통 필수)
 *  USB(Serial 115200, 줄 끝 "새 줄"): 'help'
 *
 *  산불 시나리오 (버튼 누를 때마다 다음): 0 끔 → 1 A → 2 B → 3 C → 4 A+B+C → 5 랜덤 → 0 ...
 *   5 랜덤 (켤 때 기본): fireSec초마다 A/B/C 아무 조합(직전과 다르게)
 *
 *  회전
 *   - speed N / stop : 한 방향 연속 회전 (최종 시스템). 두 모터에 같은 PWM
 *   - lap  : 차광판이 포토인터럽터를 다시 가리기 시작하면 정지 (처음엔 차광판까지, 그다음부터 정확히 한 바퀴)
 *   - back : 반대 방향으로 같은 방식 (USB 선 풀기)
 *   - 킥 스타트: 멈춰 있다가 돌기 시작할 때 kickMs 동안 255 (정지마찰 이기기)
 *   - 최소 PWM: 이 값 아래로는 안 내려감. find로 찾고 min N으로 설정
 *   - 자동 부스트(boost on): 한 바퀴가 첫 바퀴보다 30% 넘게 느리거나 멈춘 것 같으면 PWM을 올림
 *   한 바퀴 돌 때마다 "LAP period=…" 출력 (지상국 값과 비교용)
 *
 *  포토인터럽터 없이 시험: 'pass' = 패스 한 번 흉내, 'autopass N' = N초마다 흉내 (한 바퀴 N초처럼 동작)
 *
 *  일식 (SunTask): 패스 시작(차광판이 가리기 시작) 시각을 기준으로
 *   ecl_start% 지점에서 태양 LED를 끄고 ecl_len% 동안 유지 (한 바퀴 시간은 직접 잰 값, 처음엔 40초)
 *
 *  Task         우선순위  FreeRTOS 기능
 *  MotorTask       2      킥·부드러운 가속(ramp), vTaskDelayUntil
 *  FireTask        1      불꽃 깜빡임 50 ms, queue로 시나리오 받음, 랜덤 조합
 *  ButtonTask      2      버튼·콘솔 → queue로 시나리오 전달, lap/back 정지, 부스트
 *  SunTask         3      포토인터럽터 ISR → binary semaphore → vTaskDelayUntil로 일식 시작·끝
 */
#include <Arduino_FreeRTOS.h>
#include <queue.h>
#include <semphr.h>

#define TWO_MOTORS  1      /* 모터 2개(원판 양쪽 반대편)면 1 */
#define M2_REVERSE  0      /* 모터 2가 반대로 돌면 1 (또는 OUT3/OUT4 선을 바꿔 꽂기) */

#define PIN_ENA  5
#define PIN_IN1  7
#define PIN_IN2  8
#define PIN_ENB  6
#define PIN_IN3  12
#define PIN_IN4  13
#define PIN_BTN  4
#define PIN_PASS 2
#define PIN_SUN  3
const uint8_t FIRE_PIN[3] = { 9, 10, 11 };

#define SCEN_RANDOM 5
static QueueHandle_t scenQ;
static SemaphoreHandle_t passSem;
static volatile uint8_t targetSpeed = 0, curSpeed;
static uint8_t scenario = SCEN_RANDOM, fireSec = 10, fireMask;

/* 모터 토크 */
static uint16_t kickMs = 800;                  /* 0 = 끔 */
static uint8_t minPwm = 0, boost = 0;
static bool boostOn = false;
static volatile bool findMode;
static uint32_t expectMs, lastStallMs;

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

static void setDir(bool rev)
{
  reverseDir = rev;
  digitalWrite(PIN_IN1, rev ? LOW : HIGH); digitalWrite(PIN_IN2, rev ? HIGH : LOW);
#if TWO_MOTORS
  bool r2 = rev ^ M2_REVERSE;
  digitalWrite(PIN_IN3, r2 ? LOW : HIGH); digitalWrite(PIN_IN4, r2 ? HIGH : LOW);
#endif
}
static void motorWrite(uint8_t p)              /* 두 모터에 같은 PWM */
{
  analogWrite(PIN_ENA, p);
#if TWO_MOTORS
  analogWrite(PIN_ENB, p);
#endif
}
static uint8_t outPwm(uint8_t pwm)             /* 최소 PWM·부스트 적용한 실제 출력 */
{
  if (!pwm) return 0;
  int p = pwm + boost;
  if (p < minPwm) p = minPwm;
  return (uint8_t)constrain(p, 0, 255);
}
static void sun(bool on) { sunOn = on; digitalWrite(PIN_SUN, on ? HIGH : LOW); }

static void MotorTask(void *)
{
  TickType_t last = xTaskGetTickCount();
  setDir(false);                                                 /* 기본: 한 방향 */
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(60));
    if (findMode) continue;                                      /* find 중에는 ButtonTask가 직접 씀 */
    if (curSpeed == 0 && targetSpeed > 0 && kickMs) {            /* 킥 스타트 */
      motorWrite(255);
      logs(F("KICK ms="), kickMs);
      vTaskDelay(pdMS_TO_TICKS(kickMs));
      curSpeed = max(targetSpeed, minPwm);
      last = xTaskGetTickCount();
    }
    if (lapMode) curSpeed = targetSpeed;                         /* lap/back은 바로 그 속도 (한 바퀴 시간 왜곡 줄임) */
    else if (curSpeed < targetSpeed) curSpeed++;
    else if (curSpeed > targetSpeed) curSpeed--;
    motorWrite(outPwm(curSpeed));
  }
}

static void FireTask(void *)
{
  uint8_t s = scenario;
  uint32_t nextMs = 0;
  for (;;) {
    if (xQueueReceive(scenQ, &s, pdMS_TO_TICKS(50)) == pdPASS) nextMs = millis();   /* 새 시나리오 or 50 ms */
    if (s == SCEN_RANDOM) {
      if ((long)(millis() - nextMs) >= 0) {
        uint8_t m;
        do { m = (uint8_t)random(0, 8); } while (m == fireMask);   /* 0..7 = 꺼짐 ~ 전부, 직전과 다르게 */
        fireMask = m;
        nextMs = millis() + (uint32_t)fireSec * 1000UL;
        logs(F("FIRE random (bit0=A bit1=B bit2=C) mask="), fireMask);
      }
    } else {
      fireMask = (s == 0) ? 0 : (s == 4) ? 7 : (uint8_t)(1 << (s - 1));
    }
    for (uint8_t i = 0; i < 3; i++)
      analogWrite(FIRE_PIN[i], (fireMask & (1 << i)) ? (uint8_t)random(120, 256) : 0);   /* 불꽃 흔들림 */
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

/* 포토인터럽터 없이 시험: 'pass' 또는 'autopass N'이 ISR과 같은 "패스 시작"을 만듦 */
static uint8_t autoPassSec;                    /* 0 = 끔 */
static void fakePass()
{
  noInterrupts();
  prevPassStartMs = passStartMs;
  passStartMs = millis();
  passFlag = 1;
  interrupts();
  xSemaphoreGive(passSem);
  logs(F("PASS (simulated) at ms="), passStartMs);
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
  scenario = s % 6;
  xQueueOverwrite(scenQ, &scenario);
  logs(F("SCENARIO (0 off,1 A,2 B,3 C,4 all,5 random) "), scenario);
}

static void startLap(bool rev)
{
  setDir(rev);
  lapMode = rev ? 2 : 1;
  lapStartMs = millis();
  targetSpeed = lapSpeed;
  logs(rev ? F("BACK start, stop at next flag. speed=") : F("LAP start, stop at next flag. speed="), lapSpeed);
}

static void stopMotor()
{
  lapMode = 0; targetSpeed = 0; curSpeed = 0; motorWrite(0);
}

static void onPassStart()
{
  uint32_t t, prev;
  noInterrupts(); t = passStartMs; prev = prevPassStartMs; interrupts();
  if (prev && t - prev > 3000 && t - prev < 600000UL && (!lapMode || prev >= lapStartMs)) {
    lapMs = t - prev;                                            /* 연속으로 돌았을 때만 한 바퀴 시간 */
    logs(F("LAP period="), lapMs);
    if (boostOn && !lapMode) {                                   /* 자동 부스트: 첫 바퀴를 기대값으로 */
      if (!expectMs) expectMs = lapMs;
      else if (lapMs > expectMs * 13 / 10 && boost < 100) { boost += 10; logs(F("BOOST up (slow lap) boost="), boost); }
      else if (lapMs < expectMs * 11 / 10 && boost > 0) { boost -= 5; logs(F("BOOST down boost="), boost); }
    }
  }
  if (lapMode) {
    uint8_t m = lapMode;
    stopMotor();
    logs(m == 2 ? F("BACK done (flag), ms=") : F("LAP done (flag), ms="), t - lapStartMs);
    setDir(false);
  }
}

/* 최소 PWM 찾기: 0부터 5씩 올리다가 사람이 아무 키나 입력하면 그 값 */
static void findMin()
{
  stopMotor();
  findMode = true;
  vTaskDelay(pdMS_TO_TICKS(100));
  Serial.println(F("FIND: PWM 0 -> 255 by 5 (1.5 s each). Type any key + Enter when the disc starts to move"));
  while (Serial.available()) Serial.read();
  for (int p = 0; p <= 255; p += 5) {
    motorWrite((uint8_t)p);
    logs(F("  pwm="), p);
    for (uint8_t k = 0; k < 50; k++) {
      vTaskDelay(pdMS_TO_TICKS(30));
      if (Serial.available()) {
        while (Serial.available()) Serial.read();
        motorWrite(0); findMode = false;
        logs(F("FIND_RESULT start_pwm="), p);
        logs(F("  -> recommend: min "), min(p + 10, 255));
        return;
      }
    }
  }
  motorWrite(0); findMode = false;
  Serial.println(F("FIND_RESULT no move up to 255 -> check motor power, wiring, gear"));
}

static void ButtonTask(void *)
{
  uint8_t prev = HIGH;
  char line[20]; uint8_t n = 0;
  for (;;) {
    uint8_t b = digitalRead(PIN_BTN);
    if (prev == HIGH && b == LOW) setScenario(scenario + 1);
    prev = b;
    if (autoPassSec && millis() - passStartMs >= (uint32_t)autoPassSec * 1000UL) fakePass();
    if (passFlag) { passFlag = 0; onPassStart(); }
    if (boostOn && curSpeed > 0 && expectMs && boost < 100) {    /* 판이 너무 안 옴 = 멈춤 의심 */
      uint32_t ref = max((uint32_t)passStartMs, lastStallMs);
      if (ref && millis() - ref > expectMs * 2) { boost += 10; lastStallMs = millis(); logs(F("STALL? boost="), boost); }
    }
    while (Serial.available()) {
      char c = Serial.read();
      if (c != '\n' && c != '\r') { if (n < sizeof(line) - 1) line[n++] = c; continue; }
      if (!n) continue;
      line[n] = 0; n = 0;
      if (!strcmp(line, "help")) {
        Serial.println(F("help | s 0..5 (5=random) | fire N (random sec) | speed 0..255 | stop | dir f/r | lap | back | lapspeed N"));
        Serial.println(F("kick N (ms, 0=off) | min N | boost on/off | find | sun on/off/auto | ecl START% LEN% | pol | status"));
        Serial.println(F("no photointerrupter: pass (one fake pass) | autopass N (fake pass every N s, 0=off)"));
      }
      else if (line[0] == 's' && line[1] == ' ') setScenario((uint8_t)atoi(line + 2));
      else if (!strncmp(line, "fire ", 5)) { fireSec = (uint8_t)constrain(atoi(line + 5), 1, 250); setScenario(SCEN_RANDOM); logs(F("FIRE random every sec="), fireSec); }
      else if (!strncmp(line, "speed ", 6)) { lapMode = 0; setDir(reverseDir); targetSpeed = (uint8_t)atoi(line + 6); logs(F("SPEED "), targetSpeed); }
      else if (!strcmp(line, "stop")) { lapMode = 0; targetSpeed = 0; logs(F("SPEED "), 0); }
      else if (!strcmp(line, "dir f") || !strcmp(line, "dir r")) {
        bool rev = line[4] == 'r';
        if (rev != reverseDir) { stopMotor(); vTaskDelay(pdMS_TO_TICKS(300)); setDir(rev); }
        logs(F("DIR reverse="), rev);
      }
      else if (!strcmp(line, "lap")) startLap(false);
      else if (!strcmp(line, "back")) startLap(true);
      else if (!strncmp(line, "lapspeed ", 9)) { lapSpeed = (uint8_t)atoi(line + 9); logs(F("LAPSPEED "), lapSpeed); }
      else if (!strncmp(line, "kick ", 5)) { kickMs = (uint16_t)constrain(atol(line + 5), 0, 2000); logs(F("KICK ms="), kickMs); }
      else if (!strncmp(line, "min ", 4)) { minPwm = (uint8_t)constrain(atoi(line + 4), 0, 255); logs(F("MIN pwm="), minPwm); }
      else if (!strcmp(line, "boost on")) { boostOn = true; boost = 0; expectMs = 0; lastStallMs = 0; logs(F("BOOST on (needs photointerrupter)"), 1); }
      else if (!strcmp(line, "boost off")) { boostOn = false; boost = 0; logs(F("BOOST off"), 0); }
      else if (!strcmp(line, "find")) findMin();
      else if (!strcmp(line, "sun on")) { sunMode = 1; sun(true); logs(F("SUN manual on"), 1); }
      else if (!strcmp(line, "sun off")) { sunMode = 0; sun(false); logs(F("SUN manual off"), 0); }
      else if (!strcmp(line, "sun auto")) { sunMode = 2; sun(true); logs(F("SUN auto (eclipse by pass timing)"), 2); }
      else if (!strncmp(line, "ecl ", 4)) {
        char *sp = strchr(line + 4, ' ');
        eclStartPct = (uint8_t)atoi(line + 4);
        if (sp) eclLenPct = (uint8_t)atoi(sp + 1);
        logs(F("ECLIPSE start%="), eclStartPct); logs(F("ECLIPSE len%="), eclLenPct);
      }
      else if (!strcmp(line, "pass")) fakePass();
      else if (!strncmp(line, "autopass ", 9)) {
        autoPassSec = (uint8_t)constrain(atoi(line + 9), 0, 250);
        if (autoPassSec) fakePass();                             /* 지금을 첫 패스로 */
        logs(F("AUTOPASS every sec (0=off)="), autoPassSec);
      }
      else if (!strcmp(line, "pol")) { passBlockedLevel = !passBlockedLevel; logs(F("PHOTO polarity blocked_level="), passBlockedLevel); }
      else if (!strcmp(line, "status")) {
        logs(F("STATUS speed="), curSpeed); logs(F("STATUS out_pwm="), outPwm(curSpeed)); logs(F("STATUS dir_reverse="), reverseDir);
        logs(F("STATUS motors="), TWO_MOTORS ? 2 : 1); logs(F("STATUS kick_ms="), kickMs); logs(F("STATUS min_pwm="), minPwm);
        logs(F("STATUS boost="), boostOn ? boost : -1); logs(F("STATUS lap_mode="), lapMode);
        logs(F("STATUS lap_ms="), lapMs); logs(F("STATUS photo_pin="), digitalRead(PIN_PASS));
        logs(F("STATUS sun="), sunOn); logs(F("STATUS scenario="), scenario); logs(F("STATUS fire_mask="), fireMask);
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
#if TWO_MOTORS
  pinMode(PIN_ENB, OUTPUT); pinMode(PIN_IN3, OUTPUT); pinMode(PIN_IN4, OUTPUT);
#endif
  motorWrite(0);
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_PASS, INPUT_PULLUP);
  pinMode(PIN_SUN, OUTPUT);
  for (uint8_t i = 0; i < 3; i++) pinMode(FIRE_PIN[i], OUTPUT);
  randomSeed(analogRead(A5) ^ micros());        /* A5는 아무 데도 안 꽂음 → 매번 다른 랜덤 순서 */
  Serial.println(F("\n=========================================="));
  Serial.println(F(" P3 TESTBED (turntable 2 motors + fire/sun LEDs) fw 1.1.1-dev"));
  Serial.println(F(" button D4 = next scenario | photointerrupter D2 | sun D3 | help"));
  Serial.println(F("=========================================="));
  /* 부팅 점검: 산불 LED A, B, C 차례로, 태양 LED 켬 */
  for (uint8_t i = 0; i < 3; i++) { digitalWrite(FIRE_PIN[i], HIGH); bootWait(250); digitalWrite(FIRE_PIN[i], LOW); }
  sun(true);
  scenQ = xQueueCreate(1, 1);
  passSem = xSemaphoreCreateBinary();
  if (!scenQ || !passSem || xTaskCreate(MotorTask, "Motor", 160, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(FireTask, "Fire", 140, NULL, 1, NULL) != pdPASS ||
      xTaskCreate(ButtonTask, "Btn", 240, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(SunTask, "Sun", 128, NULL, 3, NULL) != pdPASS) { Serial.println(F("[TST][ERR] OUT_OF_RAM")); for (;;); }
  attachInterrupt(digitalPinToInterrupt(PIN_PASS), passIsr, CHANGE);
  logs(F("SELFTEST fire LEDs A,B,C blinked once, sun on, fire scenario=random, motors="), TWO_MOTORS ? 2 : 1);
  logs(F("SELFTEST photointerrupter_pin="), digitalRead(PIN_PASS));
  Serial.println(F("motor is stopped: type 'speed 150' to start (kick 800 ms first)"));
}

void loop() { }
