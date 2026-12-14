/*
 * Project 3 | 테스트베드 전용 Arduino Uno R3 + Arduino_FreeRTOS — AS5600 판 (12/14)
 * uno_testbed.ino(포토인터럽터 판)에서 포토인터럽터만 AS5600 각도 센서로 바꾼 것. 나머지 명령·핀은 같다.
 *
 * AS5600: VCC 5V, GND, SDA A4, SCL A5, DIR GND (OUT, GPO는 비움). 자석은 원판과 같이 도는 축 끝 중앙.
 * 패스: 원판 각도가 0°(zero로 정한 곳) ~ passDeg° 안이면 패스. 이때 D2 = HIGH 출력 → 지상국 Uno D2로 감.
 *       (지상국은 포토인터럽터가 가린 것과 똑같이 받는다. 포토인터럽터 DO 선은 반드시 뺄 것)
 * 한 바퀴 = 패스 시작(AOS) 간격. 궤도 일식 = 각도 구간 (기본 131°부터 126° = 한 바퀴의 35 %, ecl A L)에서 태양 LED 끔.
 * 새 명령: ang | ang on | ang off | zero | pass D   (zero·pass 값은 EEPROM에 저장, 껐다 켜도 남음)
 *
 * 모터 D5=ENA, D7=IN1, A1=IN2. 태양 D3/D6/D12/A0. 산불 D9/D10/D11. 산불 버튼 D4-GND (무작위 1~3곳), 소화 버튼 A2-GND.
 * Wire 라이브러리는 RAM(약 200 B)을 많이 써서 쓰지 않고, TWI 레지스터를 직접 읽는다.
 * USB 시리얼 115200 bps, 줄바꿈 전송.
 */
#include <Arduino_FreeRTOS.h>
#include <Arduino.h>
#include <queue.h>
#include <string.h>
#include <EEPROM.h>

static const uint8_t PIN_ENA = 5, PIN_IN1 = 7, PIN_IN2 = A1;
static const uint8_t SUN_PIN[] = {3, 6, 12, A0};
static const uint8_t FIRE_PIN[] = {9, 10, 11};   // 위치 A, B, C
static const uint8_t PIN_BUTTON = 4;             // 산불 버튼: 누를 때마다 A·B·C 중 1~3곳을 무작위로 켬
static const uint8_t PIN_BUTTON_OUT = A2;        // 소화 버튼: 산불 모두 끔
static const uint8_t PIN_PASS = 2;               // 출력: 패스 중 PASS_LEVEL → 지상국 Uno D2
static const uint8_t PASS_LEVEL = HIGH;          // 지상국 기본값(가려지면 HIGH)과 같게
static const uint16_t JOG_MS = 300;

static const uint8_t AS_ADDR = 0x36;             // AS5600 I2C 주소
static const uint16_t ANG_HYST = 6;              // 패스 경계 떨림 방지 (6/4096 바퀴 ≈ 0.5°)
static const uint8_t EE_MAGIC = 0x5A;            // EEPROM 0: 표시, 1~2: zeroRaw, 3: passDeg, 4~5: eclStartDeg, 6~7: eclLenDeg

struct MotorCommand {
  uint8_t duty;
  bool timed;
};

static QueueHandle_t motorQ, sunQ, fireQ;
static volatile uint8_t motorPwm = 0, sunOn = 0;   // status용, 각각 1바이트
static uint8_t scenario = 0;                      // 산불 위치 bit0=A bit1=B bit2=C (ConsoleTask에서만 갱신)
struct Button { uint8_t pin, stable, diff; };
struct Debounce { bool was; uint8_t same; };    // 패스·일식 경계 판정용
static Button btnFire = {PIN_BUTTON, HIGH, 0}, btnOut = {PIN_BUTTON_OUT, HIGH, 0};
// 한 바퀴·패스 시간 (ConsoleTask에서만 갱신). AOS = 패스 시작, LOS = 패스 끝
static uint32_t aosMs, lapMs, lapSum;
static uint16_t passMs, lapCount;
// 궤도 일식 (12/14): 패스처럼 각도 구간 eclStartDeg ~ eclStartDeg+eclLenDeg 동안 태양 끔. 속도·무게가 바뀌어도 늘 같은 곳.
// 기본 126° = 한 바퀴의 35 % (고도 400~600 km 저궤도 위성의 일식 비율 약 35~38 %), 패스 반대편이 가운데.
static uint16_t eclStartDeg = 131, eclLenDeg = 126;
static volatile uint8_t eclOrbit = 1;    // 1 = 각도 구간 일식, 0 = 패스 동안만 끔 (ecl pass)
static volatile uint8_t inEcl = 0;       // ConsoleTask가 계산 → SunTask가 읽음
// AS5600 (ConsoleTask에서만 읽고 씀. inPass만 SunTask도 읽음)
static uint16_t rawNow, zeroRaw = 0;
static uint8_t passDeg = 27, asStat = 0xFF, asOk = 0, angStream = 0;   // asStat 0xFF = I2C 응답 없음
static volatile uint8_t inPass = 0;

// ---------------- AS5600: TWI 직접 사용 (100 kHz, 시간 초과 시 버스 초기화) ----------------
static void twiInit() {
  TWCR = 0;
  TWSR = 0;
  TWBR = 72;                 // 16 MHz / (16 + 2*72) = 100 kHz
  TWCR = _BV(TWEN);
}

// 버스 복구 (12/14): 선이 순간 끊기면 AS5600이 SDA를 LOW로 잡은 채 멈춤 → TWI 재초기화로는 안 풀림.
// TWI를 끄고 SCL을 9번 흔든 뒤 STOP을 만든다. 핀은 open-drain처럼 (LOW로 당기거나 풀업으로 놓기만)
static void twiRecover() {
  TWCR = 0;
  PORTC |= _BV(PC4) | _BV(PC5);                 // A4=SDA, A5=SCL 풀업
  DDRC &= ~(_BV(PC4) | _BV(PC5));
  for (uint8_t i = 0; i < 9 && !(PINC & _BV(PC4)); ++i) {
    DDRC |= _BV(PC5); PORTC &= ~_BV(PC5); delayMicroseconds(5);   // SCL LOW
    DDRC &= ~_BV(PC5); PORTC |= _BV(PC5); delayMicroseconds(5);   // SCL 놓기
  }
  DDRC |= _BV(PC4); PORTC &= ~_BV(PC4); delayMicroseconds(5);     // STOP: SCL HIGH에서 SDA LOW → HIGH
  DDRC &= ~_BV(PC4); PORTC |= _BV(PC4); delayMicroseconds(5);
  twiInit();
}

static bool twiGo(uint8_t cr) {
  TWCR = cr;
  for (uint16_t n = 0; n < 20000; ++n)   // 약 8 ms 안에 끝나지 않으면 실패
    if (TWCR & _BV(TWINT)) return true;
  return false;
}

static uint8_t twiSt() { return TWSR & 0xF8; }

// reg부터 n바이트 읽기. 성공하면 true
static bool asRead(uint8_t reg, uint8_t *buf, uint8_t n) {
  bool ok = false;
  if (!twiGo(_BV(TWINT) | _BV(TWSTA) | _BV(TWEN)) || twiSt() != 0x08) goto done;   // START
  TWDR = AS_ADDR << 1;
  if (!twiGo(_BV(TWINT) | _BV(TWEN)) || twiSt() != 0x18) goto done;                // 주소+W, ACK
  TWDR = reg;
  if (!twiGo(_BV(TWINT) | _BV(TWEN)) || twiSt() != 0x28) goto done;                // 레지스터, ACK
  if (!twiGo(_BV(TWINT) | _BV(TWSTA) | _BV(TWEN)) || twiSt() != 0x10) goto done;   // 다시 START
  TWDR = (AS_ADDR << 1) | 1;
  if (!twiGo(_BV(TWINT) | _BV(TWEN)) || twiSt() != 0x40) goto done;                // 주소+R, ACK
  for (uint8_t i = 0; i < n; ++i) {
    if (!twiGo(_BV(TWINT) | _BV(TWEN) | (i + 1 < n ? _BV(TWEA) : 0))) goto done;
    buf[i] = TWDR;
  }
  ok = true;
done:
  TWCR = _BV(TWINT) | _BV(TWSTO) | _BV(TWEN);   // STOP
  if (!ok) {
    static uint8_t fails;
    if (++fails >= 3) { fails = 0; twiRecover(); }   // 3번 연달아 실패하면 버스 복구
    else twiInit();
  }
  return ok;
}

// STATUS(0x0B) + RAW ANGLE(0x0C~0x0D)를 한 번에 읽는다.
static void updateAngle() {
  uint8_t b[3];
  if (asRead(0x0B, b, 3)) {
    asStat = b[0];
    rawNow = ((uint16_t)(b[1] & 0x0F) << 8) | b[2];
    asOk = (b[0] & 0x20) ? 1 : 0;              // MD = 자석 감지
  } else {
    asStat = 0xFF;
    asOk = 0;
  }
}

static uint16_t relAngle() { return (uint16_t)(rawNow - zeroRaw) & 0x0FFF; }
static uint16_t degToRaw(uint16_t d) { return (uint16_t)((uint32_t)d * 4096UL / 360UL); }
static uint16_t passWidthRaw() { return degToRaw(passDeg); }

// r이 [s, s+w) 구간 안인가 (0~4095, 0을 넘어가도 됨). 이미 안이면(was) 경계를 ±ANG_HYST 넓혀 떨림 방지
static bool inArc(uint16_t r, uint16_t s, uint16_t w, bool was) {
  const uint16_t d = (r - s) & 0x0FFF;
  return was ? (((uint16_t)(r - s + ANG_HYST) & 0x0FFF) < w + 2 * ANG_HYST) : (d >= ANG_HYST && d + ANG_HYST < w);
}

// 3번(약 45 ms) 연속 같은 값일 때만 상태를 바꿈. 바뀌면 true
static bool settle(Debounce &db, bool now) {
  if (now == db.was) { db.same = 0; return false; }
  if (++db.same < 3) return false;
  db.same = 0;
  db.was = now;
  return true;
}

static void printDeg(uint16_t raw) {          // 0~4095 → 소수 1자리 도
  const uint16_t d = (uint16_t)((uint32_t)raw * 3600UL / 4096UL);
  Serial.print(d / 10); Serial.print('.'); Serial.print(d % 10);
}

static void saveAngleConfig() {
  EEPROM.update(0, EE_MAGIC);
  EEPROM.update(1, (uint8_t)(zeroRaw & 0xFF));
  EEPROM.update(2, (uint8_t)(zeroRaw >> 8));
  EEPROM.update(3, passDeg);
  EEPROM.update(4, (uint8_t)(eclStartDeg & 0xFF));
  EEPROM.update(5, (uint8_t)(eclStartDeg >> 8));
  EEPROM.update(6, (uint8_t)(eclLenDeg & 0xFF));
  EEPROM.update(7, (uint8_t)(eclLenDeg >> 8));
}

static void loadAngleConfig() {
  if (EEPROM.read(0) != EE_MAGIC) return;
  zeroRaw = (EEPROM.read(1) | ((uint16_t)EEPROM.read(2) << 8)) & 0x0FFF;
  const uint8_t p = EEPROM.read(3);
  if (p >= 2 && p <= 180) passDeg = p;
  const uint16_t es = EEPROM.read(4) | ((uint16_t)EEPROM.read(5) << 8), el = EEPROM.read(6) | ((uint16_t)EEPROM.read(7) << 8);
  if (es < 360 && el >= 1 && el <= 300) { eclStartDeg = es; eclLenDeg = el; }   // 처음(0xFFFF)이면 기본값
}

static void angLine() {
  uint8_t agc = 0;
  const bool agcOk = asRead(0x1A, &agc, 1);
  Serial.print(F("[ANG] deg=")); printDeg(relAngle());
  Serial.print(F(" raw=")); Serial.print(rawNow);
  if (asStat == 0xFF) { Serial.println(F(" ERR no I2C (VCC, GND, SDA=A4, SCL=A5)")); return; }
  Serial.print(F(" MD=")); Serial.print((asStat >> 5) & 1);
  Serial.print(F(" ML=")); Serial.print((asStat >> 4) & 1);
  Serial.print(F(" MH=")); Serial.print((asStat >> 3) & 1);
  Serial.print(F(" AGC=")); if (agcOk) Serial.print(agc); else Serial.print('?');
  Serial.print(F(" pass=")); Serial.println(inPass);
}

// ---------------- 출력 장치 ----------------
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
    const bool dark = eclOrbit ? inEcl : inPass;               // 각도 구간 일식 / 예전 방식: 패스 동안만
    const bool light = requested && !dark;
    if (light != sunOn) sun(light);
  }
}

// 켠 위치(bit)만 약 50 ms마다 밝기를 바꾼다. 0이면 새 입력까지 대기한다.
static void showFire(uint8_t mode) {
  for (uint8_t i = 0; i < 3; ++i) {
    bool lit = mode & (1 << i);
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

static void syncButton(Button &b) {
  b.stable = digitalRead(b.pin);
  b.diff = 0;
}
static void syncButtons() { syncButton(btnFire); syncButton(btnOut); }

// 입력이 3회 연속(약 45 ms) 바뀐 상태일 때만 확정한다. 길게 눌러도 한 번만 동작한다.
static bool buttonPressed(Button &b) {
  uint8_t level = digitalRead(b.pin);
  if (level == b.stable) { b.diff = 0; return false; }
  if (++b.diff < 3) return false;
  b.diff = 0;
  b.stable = level;
  return level == LOW;
}

static void printFire(uint8_t m) {
  if (!m) { Serial.print('0'); return; }
  for (uint8_t i = 0; i < 3; ++i) if (m & (1 << i)) Serial.print((char)('A' + i));
}

// 산불 버튼: 1~7 중 지금과 다른 조합 (한 곳 3가지, 두 곳 3가지, 세 곳 1가지)
static void fireRandom() {
  uint8_t m;
  do m = (uint8_t)random(1, 8); while (m == scenario);
  requestFire(m);
  Serial.print(F("[FIRE] ON ")); printFire(m); Serial.println(F(" (button)"));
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
  Serial.print(F(" FIRE=")); printFire(scenario);
  Serial.print(F(" LAP=")); Serial.print(lapMs); Serial.print(F("ms PASS=")); Serial.print(passMs);
  Serial.print(F("ms AVG=")); Serial.print(lapCount ? lapSum / lapCount : 0); Serial.print(F("ms N=")); Serial.print(lapCount);
  Serial.print(F(" ANG=")); if (asOk) printDeg(relAngle()); else Serial.print(F("ERR"));
  Serial.print(F(" PASSW=")); Serial.print(passDeg);
  if (eclOrbit) { Serial.print(F(" ECL=")); Serial.print(eclStartDeg); Serial.print('+'); Serial.print(eclLenDeg); Serial.println(F("deg")); }
  else Serial.println(F(" ECL=pass"));
}

static void handleLine(const char *s) {
  if (!strcmp(s, "help")) {
    Serial.println(F("sun on | sun off | jog N | run N | speed N | stop | all off | status"));
    Serial.println(F("s 0=off | s 1=A | s 2=B | s 3=C | s 4=ABC | s AC (any of A B C) | s r = random"));
    Serial.println(F("D4 button = random fire 1~3 sites | A2 button = fire out"));
    Serial.println(F("run = motor + sun, stop = motor only, jog = ~300 ms. N=1..255, speed accepts 0."));
    Serial.println(F("lapreset = clear lap/pass statistics (AOS interval, pass length)"));
    Serial.println(F("ecl A L = eclipse from A deg for L deg (default 131 126 = 35%, saved) | ecl pass = sun off only in pass"));
    Serial.println(F("ang = angle once | ang on/off = every 200 ms | zero = here is 0 deg | zero mid = here is pass middle | pass D = pass width deg (2..180)"));
    return;
  }
  if (!strcmp(s, "ang")) { angLine(); return; }
  if (!strcmp(s, "ang on")) { angStream = 1; return; }
  if (!strcmp(s, "ang off")) { angStream = 0; return; }
  if (!strcmp(s, "zero") || !strcmp_P(s, PSTR("zero mid"))) {   // PSTR: 문자열을 RAM에 두지 않음
    if (!asOk) { Serial.println(F("ERR AS5600 (type ang)")); return; }
    const bool mid = s[4] == ' ';              // zero mid = 지금 위치를 패스 한가운데로 (12/15)
    zeroRaw = (rawNow - (mid ? passWidthRaw() / 2 : 0)) & 0x0FFF;
    saveAngleConfig();
    Serial.print(F("[ANG] zero set (saved), here = ")); printDeg(relAngle()); Serial.println(F(" deg"));
  }
  else if (!strncmp(s, "pass ", 5)) {
    const int d = parsePwm(s + 5);
    if (d < 2 || d > 180) { Serial.println(F("ERR use pass 2..180")); return; }
    passDeg = (uint8_t)d;
    saveAngleConfig();
  }
  else if (!strcmp(s, "sun on")) requestSun(1);
  else if (!strcmp(s, "sun off")) requestSun(0);
  else if (!strncmp(s, "s ", 2)) {
    static const uint8_t OLD[] = {0, 1, 2, 4, 7};   // 예전 번호: 0 끔, 1 A, 2 B, 3 C, 4 ABC
    const char *p = s + 2;
    uint8_t m = 0;
    if (!strcmp(p, "r")) { fireRandom(); return; }
    if (p[0] >= '0' && p[0] <= '4' && !p[1]) m = OLD[p[0] - '0'];
    else {
      for (; *p; ++p) {
        char c = *p & ~0x20;                       // 소문자도
        if (c < 'A' || c > 'C') { Serial.println(F("ERR use s 0..4, s A / BC / ABC, s r")); return; }
        m |= 1 << (c - 'A');
      }
    }
    requestFire(m);
  }
  else if (!strcmp(s, "stop")) requestMotor(0, false);
  else if (!strcmp(s, "lapreset")) { aosMs = lapMs = lapSum = 0; passMs = lapCount = 0; }
  else if (!strcmp(s, "ecl pass")) eclOrbit = 0;
  else if (!strncmp(s, "ecl ", 4)) {
    const char *sp = strchr(s + 4, ' ');
    int a = atoi(s + 4), l = sp ? atoi(sp + 1) : -1;
    if (a < 0 || a > 359 || l < 1 || l > 300) { Serial.println(F("ERR use ecl START_DEG LEN_DEG (0..359, 1..300) or ecl pass")); return; }
    eclStartDeg = (uint16_t)a; eclLenDeg = (uint16_t)l; eclOrbit = 1;
    saveAngleConfig();
  }
  else if (!strcmp(s, "all off")) {
    requestMotor(0, false);
    requestSun(0);
    requestFire(0);
    syncButtons();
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

// 센서 상태가 바뀔 때만 한 줄 출력 (I2C 끊김, 자석 없음, 정상)
static void reportSensorChange() {
  static uint8_t was = 0xEE;
  const uint8_t now = asStat == 0xFF ? 2 : (asOk ? 0 : 1);
  if (now == was) return;
  was = now;
  if (now == 0) Serial.println(F("[ANG] AS5600 OK (magnet detected)"));
  else if (now == 1) Serial.println(F("[ANG][ERR] magnet not detected (MD=0): magnet over chip, gap 0.5~3 mm"));
  else Serial.println(F("[ANG][ERR] AS5600 no I2C: check VCC 5V, GND, SDA=A4, SCL=A5"));
}

// 각도가 패스 구간(0 ~ passDeg) 안인지 판단. 경계 ±0.5° 히스테리시스 + 3번(약 45 ms) 연속일 때만 인정.
// 패스 시작(AOS)마다 한 바퀴 주기, 패스 끝(LOS)에 패스 시간. D2로 지상국에 패스 신호.
static void reportPassChange() {
  static Debounce db;
  const bool now = asOk && inArc(relAngle(), 0, passWidthRaw(), db.was);
  if (!settle(db, now)) return;
  inPass = now;
  digitalWrite(PIN_PASS, now ? PASS_LEVEL : !PASS_LEVEL);
  const uint32_t t = millis();
  if (now) {
    if (aosMs) {
      lapMs = t - aosMs;                                     // 한 바퀴 = 지난 AOS → 이번 AOS
      if (lapCount < 1000) { lapSum += lapMs; lapCount++; }
    }
    aosMs = t;
    Serial.print(F("[PASS] AOS deg=")); printDeg(relAngle());
    if (lapCount) {
      Serial.print(F("  lap=")); Serial.print(lapMs); Serial.print(F("ms avg="));
      Serial.print(lapSum / lapCount); Serial.print(F("ms n=")); Serial.println(lapCount);
    } else Serial.println(F("  lap=- (first)"));
  } else {
    if (aosMs) passMs = (uint16_t)min(t - aosMs, 65535UL);  // 패스 = AOS → LOS
    Serial.print(F("[PASS] LOS deg=")); if (asOk) printDeg(relAngle()); else Serial.print(F("ERR"));
    Serial.print(F("  pass=")); Serial.print(passMs); Serial.println(F("ms"));
  }
}

// 일식 구간(각도) 판단과 시작·끝 출력. 센서가 끊기면 일식 아님(태양 켬). 태양은 SunTask가 inEcl을 보고 켜고 끔
static void reportEclipseChange() {
  static Debounce db;
  const bool now = asOk && inArc(relAngle(), degToRaw(eclStartDeg), degToRaw(eclLenDeg), db.was);
  if (!settle(db, now)) return;
  inEcl = now;
  if (!eclOrbit) return;
  Serial.print(now ? F("[SUN] eclipse start deg=") : F("[SUN] eclipse end deg=")); printDeg(relAngle());
  Serial.println();
}

static void ConsoleTask(void *) {
  char line[24];
  uint8_t used = 0;
  bool bad = false;
  uint32_t lastAng = 0;
  for (;;) {
    updateAngle();
    reportSensorChange();
    reportPassChange();
    reportEclipseChange();
    if (angStream && millis() - lastAng >= 200) { lastAng = millis(); angLine(); }
    if (buttonPressed(btnFire)) fireRandom();
    if (buttonPressed(btnOut) && scenario) {
      requestFire(0);
      Serial.println(F("[FIRE] OUT (button)"));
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
  pinMode(PIN_PASS, OUTPUT);
  digitalWrite(PIN_PASS, !PASS_LEVEL);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_BUTTON_OUT, INPUT_PULLUP);
  syncButtons();
  randomSeed(analogRead(A3) ^ micros());   // 빈 핀 A3 잡음
  pinMode(SDA, INPUT_PULLUP);      // 모듈 풀업 + 내부 풀업
  pinMode(SCL, INPUT_PULLUP);
  twiInit();
  loadAngleConfig();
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
      xTaskCreate(ConsoleTask, "USB", 240, NULL, 1, NULL) != pdPASS) {
    Serial.println(F("ERR FreeRTOS RAM"));
    for (;;) {}
  }
  Serial.println(F("P3 TESTBED AS5600 | motor, sun and fire OFF | 115200, newline | help"));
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
