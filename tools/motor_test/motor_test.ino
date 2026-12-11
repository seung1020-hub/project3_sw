/*
 * motor_test.ino - 회전판 모터 작동 확인 (모터 1개, 테스트베드 Uno, FreeRTOS 없음)
 *
 * 기능:
 *   - 킥 스타트: 정지 -> 회전 때 255를 잠깐 넣어 정지마찰을 이김
 *   - 최소 PWM: 이 값 아래로는 안 내려감 (안 도는 구간 건너뜀)
 *   - 자동 부스트: 한 바퀴가 기대보다 30% 이상 느리면 PWM을 올림
 *   - 최소 PWM 찾기(find): 0부터 올리며 돌기 시작하는 값을 사람이 확인
 *
 * 핀 (uno_testbed.ino와 같음)
 *   D5  = L298N ENA (PWM, 점퍼 캡 빼고 연결)   D7 = IN1   D8 = IN2
 *   D2  = 포토인터럽터 OUT (VCC 5V, GND)   없어도 동작, 있으면 한 바퀴 시간 측정
 *   L298N 12V = 모터 전원(+), GND = 모터 전원(-) + Uno GND (공통 필수)
 *
 * 시리얼 모니터 115200, 줄 끝 "새 줄(Newline)":
 *   0~255      속도(PWM). 예) 120
 *   f / r      정방향 / 역방향 (멈춘 뒤 바꿈)
 *   s          정지
 *   kick N     킥 시간 ms (0 = 끔, 기본 300)
 *   min N      최소 PWM (기본 0 = 끔, find 결과 + 10 추천)
 *   boost on|off  자동 부스트 (기본 off, 포토인터럽터 필요)
 *   find       최소 PWM 찾기: 0부터 5씩 올림 -> 판이 움직이기 시작하면 아무 키나 입력
 *   ?          상태
 */

#define PIN_ENA 5
#define PIN_IN1 7
#define PIN_IN2 8
#define PIN_PI  2

int  target = 0, cur = 0;
bool forward = true;
int  minPwm = 0, boost = 0;
int  kickMs = 300;
bool boostOn = false;

volatile unsigned long lastHit = 0, period = 0;
volatile bool newLap = false;
unsigned long expectMs = 0;          // 첫 바퀴 시간을 기대값으로 씀

void onFlag() {
  unsigned long now = millis();
  if (now - lastHit > 1000) {        // 1초 안의 떨림 무시
    if (lastHit) { period = now - lastHit; newLap = true; }
    lastHit = now;
  }
}

void applyDir() {
  digitalWrite(PIN_IN1, forward ? HIGH : LOW);
  digitalWrite(PIN_IN2, forward ? LOW : HIGH);
}

void out(int pwm) {                  // 실제로 모터에 내보내는 값
  int p = 0;
  if (pwm > 0) p = constrain(max(pwm + boost, minPwm), 0, 255);
  analogWrite(PIN_ENA, p);
}

void status() {
  Serial.print(F("target=")); Serial.print(target);
  Serial.print(F(" cur=")); Serial.print(cur);
  Serial.print(F(" out=")); Serial.print(cur > 0 ? constrain(max(cur + boost, minPwm), 0, 255) : 0);
  Serial.print(F(" dir=")); Serial.print(forward ? F("F") : F("R"));
  Serial.print(F(" min=")); Serial.print(minPwm);
  Serial.print(F(" kick=")); Serial.print(kickMs);
  Serial.print(F(" boost=")); Serial.println(boostOn ? boost : -1);
}

void findMin() {                     // 0부터 올리며 사람이 "움직였다"고 알려 주면 그 값
  Serial.println(F("FIND: PWM을 0부터 5씩 올림 (1.5초 간격). 판이 움직이기 시작하면 아무 키나 + Enter"));
  while (Serial.available()) Serial.read();
  for (int p = 0; p <= 255; p += 5) {
    analogWrite(PIN_ENA, p);
    Serial.print(F("  pwm=")); Serial.println(p);
    unsigned long t0 = millis();
    while (millis() - t0 < 1500) {
      if (Serial.available()) {
        while (Serial.available()) Serial.read();
        out(0); cur = 0; target = 0;
        Serial.print(F("FIND_RESULT start_pwm=")); Serial.print(p);
        Serial.print(F("  -> 추천: min ")); Serial.println(min(p + 10, 255));
        return;
      }
    }
  }
  out(0); cur = 0; target = 0;
  Serial.println(F("FIND_RESULT 255까지 안 움직임 -> 전원 전압, 배선, 기어 걸림 확인"));
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_ENA, OUTPUT); pinMode(PIN_IN1, OUTPUT); pinMode(PIN_IN2, OUTPUT);
  pinMode(PIN_PI, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_PI), onFlag, FALLING);   // 안 잡히면 RISING
  applyDir();
  out(0);
  Serial.println(F("motor_test ready: 0~255 | f r s | kick N | min N | boost on/off | find | ?"));
  status();
}

void loop() {
  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line == "s") target = 0;
    else if (line == "f" || line == "r") {
      bool want = (line == "f");
      if (want != forward) { out(0); cur = 0; delay(300); forward = want; applyDir(); }
    }
    else if (line.startsWith("kick ")) kickMs = constrain(line.substring(5).toInt(), 0, 2000);
    else if (line.startsWith("min "))  minPwm = constrain(line.substring(4).toInt(), 0, 255);
    else if (line == "boost on")  { boostOn = true; boost = 0; expectMs = 0; }
    else if (line == "boost off") { boostOn = false; boost = 0; }
    else if (line == "find") findMin();
    else if (line == "?") { }
    else if (line.length()) target = constrain(line.toInt(), 0, 255);
    status();
  }

  // 킥 스타트: 멈춰 있다가 돌기 시작할 때
  if (cur == 0 && target > 0 && kickMs > 0) {
    analogWrite(PIN_ENA, 255);
    delay(kickMs);
    cur = max(target, minPwm);
    Serial.print(F("KICK ")); Serial.print(kickMs); Serial.println(F(" ms"));
  }

  // 천천히 목표 속도로 (0 -> 255 약 2.5초)
  if (cur < target) cur++;
  else if (cur > target) cur--;
  out(cur);

  // 한 바퀴 시간 + 자동 부스트
  if (newLap) {
    newLap = false;
    if (boostOn) {
      if (expectMs == 0) expectMs = period;                       // 첫 바퀴 = 기대값
      else if (period > expectMs * 13 / 10 && boost < 100) boost += 10;   // 30% 넘게 느림 -> 힘 추가
      else if (period < expectMs * 11 / 10 && boost > 0) boost -= 5;      // 정상 -> 천천히 원래대로
    }
    Serial.print(F("LAP ")); Serial.print(period / 1000.0, 2);
    Serial.print(F(" s  pwm=")); Serial.print(cur);
    Serial.print(F(" boost=")); Serial.println(boost);
  }
  if (boostOn && cur > 0 && lastHit && expectMs && millis() - lastHit > expectMs * 2 && boost < 100) {
    boost += 10; lastHit = millis();                               // 판이 너무 안 옴 = 멈춤 의심
    Serial.print(F("STALL? boost=")); Serial.println(boost);
  }

  delay(10);
}
