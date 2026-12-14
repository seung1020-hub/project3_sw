/*
 * Project 3 | 테스트베드 전용 Arduino Uno R3 + Arduino_FreeRTOS
 * 원판 모터 1개 + 태양 LED 4개 + 산불 LED 3개. 포토인터럽터 DO → D2. 가려지면 태양만 꺼진다.
 * 모터 D5=ENA, D7=IN1, A1=IN2. 태양 D3/D6/D12/A0. 산불 D9/D10/D11.
 * 선택 버튼 D4-GND 또는 "s 0" ~ "s 4"로 산불 위치 변경 (없음/A/B/C/모두).
 * A1은 디지털 출력으로 사용한다. 업로드할 때는 모터 전원을 끄고 ENA-GND에 10 kΩ 풀다운을 권장한다.
 * ENA 점퍼 제거. LED마다 330옴 직렬 저항. 배선과 전원은 README.txt 참고.
 * 모터 정격과 실제 공급 전압을 확인한 뒤 시험할 것. PWM은 전압 보호 기능이 아님.
 * USB 시리얼 115200 bps, 줄바꿈 전송. 예: sun on / sun off / speed 100 / stop
 * 12/12 추가: 포토인터럽터로 한 바퀴 주기(AOS 간격)와 패스 시간 계산 ("[PHOTO] AOS lap=… / LOS pass=…", status, lapreset).
 * 12/12 추가: 궤도 일식 = LOS 뒤 한 바퀴의 ecl 시작 %부터 길이 % 동안 태양 LED 끔 (기본 15 35, 실제 저궤도 일식 약 35 %).
 *            'ecl S L'로 바꿈, 'ecl pass' = 예전 방식(포토인터럽터가 가린 동안만 끔).
 */
#include <Arduino_FreeRTOS.h>
#include <Arduino.h>
#include <queue.h>
#include <string.h>

static const uint8_t PIN_ENA = 5, PIN_IN1 = 7, PIN_IN2 = A1;
static const uint8_t SUN_PIN[] = {3, 6, 12, A0};
static const uint8_t FIRE_PIN[] = {9, 10, 11};   // 위치 A, B, C
static const uint8_t PIN_BUTTON = 4;
static const uint8_t PIN_PHOTO = 2;
static const uint8_t PHOTO_BLOCKED = HIGH;  // 가렸을 때 D2가 0인 모듈은 LOW로 변경
static const uint16_t JOG_MS = 300;

struct MotorCommand {
  uint8_t duty;
  bool timed;
};

static QueueHandle_t motorQ, sunQ, fireQ;
static volatile uint8_t motorPwm = 0, sunOn = 0;   // status용, 각각 1바이트
static uint8_t scenario = 0;                      // ConsoleTask에서만 갱신
static uint8_t stableButton, diffCount;
// 한 바퀴·패스 시간 (ConsoleTask에서만 갱신). AOS = 가려지기 시작, LOS = 풀림
static uint32_t aosMs, lapMs, lapSum;
static uint16_t passMs, lapCount;
// 궤도 일식: LOS 뒤 한 바퀴의 eclStartPct %에서 eclLenPct % 동안 태양 끔. SunTask가 읽으므로 32비트 값은 critical section으로
static volatile uint32_t losMs, lapForEcl;
static volatile uint8_t eclOrbit = 1, eclStartPct = 15, eclLenPct = 35;
static volatile uint8_t eclNow;          // SunTask가 계산한 일식 상태 → USB task가 바뀔 때 출력 (SunTask 스택 절약)

// 태양 LED 4개의 출력은 여기서만 바꾼다.
static void sun(bool on) {
  for (uint8_t pin : SUN_PIN) digitalWrite(pin, on ? HIGH : LOW);
  sunOn = on;
}

static void setMotor(uint8_t duty) {
  if (!duty) {
    analogWrite(PIN_ENA, 0);   // ENA 차단. 원판은 관성으로 더 돌 수 있음
    digitalWrite(PIN_IN1, LOW);
    digitalWrite(PIN_IN2, LOW);
  } else {
    if (!motorPwm) {
      digitalWrite(PIN_IN1, HIGH);
      digitalWrite(PIN_IN2, LOW);
    }
    analogWrite(PIN_ENA, duty);
  }
  motorPwm = duty;
}

static void MotorTask(void *) {
  TickType_t wait = portMAX_DELAY;
  for (;;) {
    MotorCommand cmd;
    if (xQueueReceive(motorQ, &cmd, wait) == pdPASS) {
      setMotor(cmd.duty);
      // 짧은 시험 중에도 stop 명령을 바로 받을 수 있다.
      wait = cmd.timed ? pdMS_TO_TICKS(JOG_MS) + 1 : portMAX_DELAY;
    } else {
      if (wait != portMAX_DELAY) setMotor(0);
      wait = portMAX_DELAY;
    }
  }
}

static void SunTask(void *) {
  uint8_t requested = 0;  // run 또는 sun on으로 켠 상태를 기억
  for (;;) {
    uint8_t on;
    // 켜기 요청 중에만 한 틱마다 확인한다. 끄기 명령은 즉시 받는다.
    if (xQueueReceive(sunQ, &on, requested ? 1 : portMAX_DELAY) == pdPASS) {
      requested = on;
    }
    bool dark;
    if (!eclOrbit) {
      dark = digitalRead(PIN_PHOTO) == PHOTO_BLOCKED;           // 예전 방식: 가린 동안만
    } else {
      uint32_t los, lap;
      taskENTER_CRITICAL(); los = losMs; lap = lapForEcl; taskEXIT_CRITICAL();
      if (!lap) lap = 40000UL;                                   // 첫 바퀴: 40초로 계산
      const uint32_t s0 = lap / 100 * eclStartPct, s1 = s0 + lap / 100 * eclLenPct, t = millis() - los;
      dark = los && t >= s0 && t < s1;                           // LOS 뒤 s0~s1 = 궤도 일식
      eclNow = dark;
    }
    const bool light = requested && !dark;
    if (light != sunOn) sun(light);
  }
}

// 선택한 위치만 약 50 ms마다 밝기를 바꾼다. 0번이면 새 입력까지 대기한다.
static void showFire(uint8_t mode) {
  for (uint8_t i = 0; i < 3; ++i) {
    bool lit = (mode == 4 || mode == i + 1);
    analogWrite(FIRE_PIN[i], lit ? (uint8_t)random(120, 256) : 0);
  }
}

static void FireTask(void *) {
  uint8_t mode = 0;
  const TickType_t period = pdMS_TO_TICKS(50);
  for (;;) {
    uint8_t next;
    TickType_t wait = mode ? (period ? period : 1) : portMAX_DELAY;
    if (xQueueReceive(fireQ, &next, wait) == pdPASS) mode = next;
    showFire(mode);
  }
}

static void requestMotor(uint8_t duty, bool timed) {
  MotorCommand cmd = {duty, timed};
  xQueueOverwrite(motorQ, &cmd);
}

static void requestSun(uint8_t on) {
  xQueueOverwrite(sunQ, &on);
}

static void requestFire(uint8_t mode) {
  scenario = mode;
  xQueueOverwrite(fireQ, &mode);
}

static void syncButton() {
  stableButton = digitalRead(PIN_BUTTON);
  diffCount = 0;
}

// 입력이 3회 연속으로 바뀐 상태일 때만 확정한다. 길게 눌러도 한 번만 동작한다.
static bool buttonPressed() {
  uint8_t level = digitalRead(PIN_BUTTON);
  if (level == stableButton) { diffCount = 0; return false; }
  if (++diffCount < 3) return false;
  diffCount = 0;
  stableButton = level;
  return level == LOW;
}

// 음수, 범위 초과, 잘린 명령 때문에 모터가 임의의 속도로 출발하지 않도록 검사한다.
static int parsePwm(const char *s) {
  if (!*s) return -1;
  int n = 0;
  while (*s) {
    if (*s < '0' || *s > '9') return -1;
    n = n * 10 + (*s++ - '0');
    if (n > 255) return -1;
  }
  return n;
}

static void statusLine() {
  Serial.print(F("PWM=")); Serial.print(motorPwm);
  Serial.print(F(" SUN=")); Serial.print(sunOn ? F("ON") : F("OFF"));
  Serial.print(F(" FIRE=")); Serial.print(scenario);
  Serial.print(F(" LAP=")); Serial.print(lapMs); Serial.print(F("ms PASS=")); Serial.print(passMs);
  Serial.print(F("ms AVG=")); Serial.print(lapCount ? lapSum / lapCount : 0); Serial.print(F("ms N=")); Serial.print(lapCount);
  if (eclOrbit) { Serial.print(F(" ECL=LOS+")); Serial.print(eclStartPct); Serial.print(F("%/")); Serial.print(eclLenPct); Serial.println(F("%")); }
  else Serial.println(F(" ECL=pass"));
}

static void handleLine(const char *s) {
  if (!strcmp(s, "help")) {
    Serial.println(F("sun on | sun off | jog N | run N | speed N | stop | all off | status"));
    Serial.println(F("s 0=off | s 1=A | s 2=B | s 3=C | s 4=ABC | D4 button=next"));
    Serial.println(F("run = motor + sun, stop = motor only, jog = ~300 ms. N=1..255, speed accepts 0."));
    Serial.println(F("lapreset = clear lap/pass statistics (AOS interval, pass length)"));
    Serial.println(F("ecl S L = eclipse from LOS+S% of lap for L% (default 15 35) | ecl pass = sun off only while blocked"));
    return;
  }
  if (!strcmp(s, "sun on")) requestSun(1);
  else if (!strcmp(s, "sun off")) requestSun(0);
  else if (!strncmp(s, "s ", 2)) {
    if (s[2] < '0' || s[2] > '4' || s[3]) {
      Serial.println(F("ERR use s 0..4"));
      return;
    }
    requestFire((uint8_t)(s[2] - '0'));
  }
  else if (!strcmp(s, "stop")) requestMotor(0, false);
  else if (!strcmp(s, "lapreset")) { aosMs = lapMs = lapSum = 0; passMs = lapCount = 0; }
  else if (!strcmp(s, "ecl pass")) eclOrbit = 0;
  else if (!strncmp(s, "ecl ", 4)) {
    const char *sp = strchr(s + 4, ' ');
    int a = atoi(s + 4), l = sp ? atoi(sp + 1) : -1;
    if (a < 0 || a > 100 || l < 1 || a + l > 100) { Serial.println(F("ERR use ecl START% LEN% (sum <= 100) or ecl pass")); return; }
    eclStartPct = (uint8_t)a; eclLenPct = (uint8_t)l; eclOrbit = 1;
  }
  else if (!strcmp(s, "all off")) {
    requestMotor(0, false);
    requestSun(0);
    requestFire(0);
    syncButton();
  }
  else if (!strncmp(s, "run ", 4) || !strncmp(s, "jog ", 4) || !strncmp(s, "speed ", 6)) {
    bool speedOnly = s[0] == 's';
    int n = parsePwm(s + (speedOnly ? 6 : 4));
    if (n < 0 || (!n && !speedOnly)) {
      Serial.println(F("ERR PWM: 1..255, speed accepts 0"));
      return;
    }
    if (s[0] == 'r') requestSun(1);
    requestMotor((uint8_t)n, s[0] == 'j');
  } else if (strcmp(s, "status")) {
    Serial.println(F("ERR command, type help"));
    return;
  }
  statusLine();
}

// 태양 LED가 꺼져 있어도 센서를 확인한다. 상태가 바뀔 때만 한 줄 출력한다.
// 12/12: 3번(약 45 ms) 연속 같은 값일 때만 인정(떨림 무시). 가려지기 시작(AOS)마다 한 바퀴 주기, 풀릴 때(LOS) 패스 시간.
static void reportPhotoChange() {
  static bool wasBlocked = false;
  static uint8_t sameCount;
  const uint8_t level = digitalRead(PIN_PHOTO);
  const bool blocked = level == PHOTO_BLOCKED;
  if (blocked == wasBlocked) { sameCount = 0; return; }
  if (++sameCount < 3) return;
  sameCount = 0;
  wasBlocked = blocked;
  const uint32_t now = millis();
  if (blocked) {
    if (aosMs) {
      lapMs = now - aosMs;                                   // 한 바퀴 = 지난 AOS → 이번 AOS
      if (lapCount < 1000) { lapSum += lapMs; lapCount++; }
      if (lapMs > 3000) { taskENTER_CRITICAL(); lapForEcl = lapMs; taskEXIT_CRITICAL(); }   // 일식 계산용
    }
    aosMs = now;
    Serial.print(F("[PHOTO] 포토인터럽터 감지 (AOS)  D2=")); Serial.print(level);
    if (lapCount) {
      Serial.print(F("  lap=")); Serial.print(lapMs); Serial.print(F("ms avg="));
      Serial.print(lapSum / lapCount); Serial.print(F("ms n=")); Serial.println(lapCount);
    } else Serial.println(F("  lap=- (first)"));
  } else {
    if (aosMs) passMs = (uint16_t)min(now - aosMs, 65535UL);  // 패스 = AOS → LOS
    taskENTER_CRITICAL(); losMs = now; taskEXIT_CRITICAL();    // 궤도 일식 기준
    Serial.print(F("[PHOTO] 포토인터럽터 감지 해제 (LOS)  D2=")); Serial.print(level);
    Serial.print(F("  pass=")); Serial.print(passMs); Serial.println(F("ms"));
  }
}

// 일식 시작·끝 출력 (SunTask는 스택이 작아 여기서 출력)
static void reportEclipseChange() {
  static uint8_t was;
  const uint8_t now = eclNow;
  if (now == was) return;
  was = now;
  if (now) {
    uint32_t lap; taskENTER_CRITICAL(); lap = lapForEcl; taskEXIT_CRITICAL();
    if (!lap) lap = 40000UL;
    Serial.print(F("[SUN] eclipse start  LOS+")); Serial.print(lap / 100 * eclStartPct);
    Serial.print(F("ms len=")); Serial.print(lap / 100 * eclLenPct); Serial.println(F("ms"));
  } else Serial.println(F("[SUN] eclipse end"));
}

static void ConsoleTask(void *) {
  char line[24];
  uint8_t used = 0;
  bool bad = false;
  for (;;) {
    reportPhotoChange();
    reportEclipseChange();
    if (buttonPressed()) {
      requestFire((uint8_t)((scenario + 1) % 5));
      statusLine();
    }
    while (Serial.available() > 0) {
      int c = Serial.read();
      if (c == '\n' || c == '\r') {
        if (bad) Serial.println(F("ERR line"));
        else if (used) { line[used] = 0; handleLine(line); }
        bad = false;
        used = 0;
      } else if (c >= 32 && c <= 126 && used < sizeof(line) - 1) {
        line[used++] = (char)c;
      } else bad = true;
    }
    vTaskDelay(1);
  }
}

void setup() {
  pinMode(PIN_ENA, OUTPUT);
  pinMode(PIN_IN1, OUTPUT);
  pinMode(PIN_IN2, OUTPUT);
  setMotor(0);
  for (uint8_t pin : SUN_PIN) pinMode(pin, OUTPUT);
  sun(false);
  for (uint8_t pin : FIRE_PIN) pinMode(pin, OUTPUT);
  showFire(0);
  pinMode(PIN_PHOTO, INPUT_PULLUP);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  syncButton();
  Serial.begin(115200);
  // 힙 여유 (12/14): 기본 힙 끝(RAMEND-128)이면 스케줄러가 Idle/Timer task를 만들 때 malloc 실패 → 아무 출력 없이 멈춤.
  // 스케줄러 시작 뒤 main 스택은 안 쓰이므로 setup 깊이만큼만 남김 (지상국 Uno와 같은 방법)
  { extern char *__malloc_heap_end; __malloc_heap_end = (char *)(RAMEND - 96); }
  motorQ = xQueueCreate(1, sizeof(MotorCommand));
  sunQ = xQueueCreate(1, sizeof(uint8_t));
  fireQ = xQueueCreate(1, sizeof(uint8_t));
  if (!motorQ || !sunQ || !fireQ ||
      xTaskCreate(MotorTask, "Motor", 128, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(SunTask, "Sun", 128, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(FireTask, "Fire", 128, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(ConsoleTask, "USB", 224, NULL, 1, NULL) != pdPASS) {
    Serial.println(F("ERR FreeRTOS RAM"));
    for (;;) {}
  }
  Serial.println(F("P3 TESTBED | motor, sun and fire OFF | 115200, newline | help"));
}

void loop() {}

// RAM 부족·스택 넘침을 시리얼로 알림 (라이브러리 기본은 아무 출력 없이 멈춤, 12/14)
extern "C" void vApplicationMallocFailedHook(void) {
  Serial.println(F("\n[TST][ERR] MALLOC_FAILED (RAM)")); Serial.flush();
  for (;;) {}
}
extern "C" void vApplicationStackOverflowHook(TaskHandle_t, char *name) {
  Serial.print(F("\n[TST][ERR] STACK_OVERFLOW task=")); Serial.println(name); Serial.flush();
  for (;;) {}
}
