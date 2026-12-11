// hw.cpp
// 센서 읽기와 출력 장치 제어.
//
// 수업에서 배운 기법이 실제로 쓰이는 곳:
//   - 외부 인터럽트 INT0, INT1 : 버튼 두 개
//   - Timer2 (레지스터 직접 설정) : 부저 소리
//   - Timer0 PWM (analogWrite)   : DC모터 속도
//   - Timer1 (Servo 라이브러리)  : 서보
//   - ADC (analogRead)           : 가변저항, 조도센서
#include "hw.h"
#include "config.h"
#include <Servo.h>
#include <Adafruit_NeoPixel.h>
#include <DHT.h>

static Servo servo;
static Adafruit_NeoPixel ring(NEOPIXEL_COUNT, PIN_NEOPIXEL, NEO_GRBW + NEO_KHZ800);  // RGBW 링
static DHT dht(PIN_DHT, DHT22);

// 버튼 ISR이 세우는 플래그
static volatile uint8_t  swFlags = 0;
static volatile uint32_t lastPressMs[2] = {0, 0};

// update()가 주기적으로 읽어 둔 센서 값. 게임 코드는 이 값만 쓴다.
static uint16_t potVal = 0, ldrVal = 0, distVal = 0;
static int16_t  tempVal = 0, humVal = 0;
static bool     dhtOk = false;
static uint32_t lastAdcMs = 0, lastUsMs = 0, lastDhtMs = 0;

static uint32_t beepEndMs = 0;
static bool     beepTimed = false;
static uint32_t lastRingMs = 0;

// ---------------------------------------------------------------
// 인터럽트
// ---------------------------------------------------------------

// 버튼 ISR: 채터링 제거 후 플래그만 세우고, 처리는 loop()의 Game::update()에서 한다.
static void onStartPressed() {
  uint32_t now = millis();
  if (now - lastPressMs[0] > DEBOUNCE_MS) {
    lastPressMs[0] = now;
    swFlags |= Hw::SW_START;
  }
}

static void onConfirmPressed() {
  uint32_t now = millis();
  if (now - lastPressMs[1] > DEBOUNCE_MS) {
    lastPressMs[1] = now;
    swFlags |= Hw::SW_CONFIRM;
  }
}

// Timer2 비교일치마다 부저 핀(PD4) 토글 → 구형파
ISR(TIMER2_COMPA_vect) {
  PORTD ^= _BV(PD4);
}

// ---------------------------------------------------------------
// 초음파 거리 측정
// ---------------------------------------------------------------
// pulseIn에 타임아웃을 줘서 물체가 없어도 최대 12ms만 멈추게 했다.
static uint16_t measureDistance() {
  digitalWrite(PIN_US_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_US_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_US_TRIG, LOW);

  uint32_t us = pulseIn(PIN_US_ECHO, HIGH, US_TIMEOUT_US);
  if (us == 0) return 0;              // 측정 실패
  return us * 343UL / 2000UL;         // mm = us × 0.343 / 2 (정수 계산)
}

namespace Hw {

void init() {
  // 내부 풀업 → 누르면 LOW → FALLING 에지 인터럽트
  pinMode(PIN_SW_START, INPUT_PULLUP);
  pinMode(PIN_SW_CONFIRM, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_SW_START), onStartPressed, FALLING);
  attachInterrupt(digitalPinToInterrupt(PIN_SW_CONFIRM), onConfirmPressed, FALLING);

  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_MOTOR_PWM, OUTPUT);
  pinMode(PIN_MOTOR_IN1, OUTPUT);
  pinMode(PIN_MOTOR_IN2, OUTPUT);
  pinMode(PIN_US_TRIG, OUTPUT);
  pinMode(PIN_US_ECHO, INPUT);
  pinMode(PIN_STATUS_LED, OUTPUT);
  pinMode(PIN_LASER_LED, OUTPUT);
  pinMode(PIN_RELAY, OUTPUT);

  relay(false);
  laser(false);
  motor(0);
  statusLed(false);

  servo.attach(PIN_SERVO);
  servoDeg(SERVO_LOCK_DEG);

  ring.begin();
  ring.setBrightness(NEOPIXEL_BRIGHTNESS);
  ring.clear();
  ring.show();

  dht.begin();
  potVal = analogRead(PIN_POT);
  ldrVal = analogRead(PIN_LDR);
}

// 센서별로 주기가 달라서 각각 millis()로 따로 관리 (delay 없음)
void update() {
  uint32_t now = millis();

  if (now - lastAdcMs >= ADC_PERIOD_MS) {
    lastAdcMs = now;
    potVal = analogRead(PIN_POT);
    ldrVal = analogRead(PIN_LDR);
  }

  if (now - lastUsMs >= US_PERIOD_MS) {
    lastUsMs = now;
    distVal = measureDistance();
  }

  if (now - lastDhtMs >= DHT_PERIOD_MS) {
    lastDhtMs = now;
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (!isnan(t) && !isnan(h)) {        // 읽기 실패(NaN)는 버림
      tempVal = t * 10;
      humVal  = h * 10;
      dhtOk = true;
    }
  }

  if (beepTimed && now >= beepEndMs) {
    silence();
  }
}

uint8_t takeSwitches() {
  // ISR과 동시에 접근하지 않도록 잠깐 막음
  noInterrupts();
  uint8_t flags = swFlags;
  swFlags = 0;
  interrupts();
  return flags;
}

uint16_t pot()      { return potVal; }
uint16_t ldr()      { return ldrVal; }
uint16_t ldrNow()   { return analogRead(PIN_LDR); }
uint16_t distMm()   { return distVal; }
int16_t  tempX10()  { return tempVal; }
int16_t  humX10()   { return humVal; }
bool     dhtValid() { return dhtOk; }

void laser(bool on)     { digitalWrite(PIN_LASER_LED, on ? HIGH : LOW); }
void relay(bool on)     { digitalWrite(PIN_RELAY, on ? RELAY_ON_LEVEL : RELAY_OFF_LEVEL); }
void statusLed(bool on) { digitalWrite(PIN_STATUS_LED, on ? HIGH : LOW); }

void servoDeg(uint8_t deg) {
  if (deg > 180) deg = 180;
  servo.write(deg);
}

// 턴테이블은 한 방향만 돌면 돼서 정방향/정지만 구현
void motor(uint8_t pwm) {
  if (pwm == 0) {
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    analogWrite(PIN_MOTOR_PWM, 0);
  } else {
    digitalWrite(PIN_MOTOR_IN1, HIGH);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    analogWrite(PIN_MOTOR_PWM, pwm);
  }
}

// ---------------------------------------------------------------
// 부저: Timer2를 CTC 모드로 직접 설정
// ---------------------------------------------------------------
// tone() 대신 직접 구현한 이유: Servo가 Timer1을 쓰고, 효과음 재생 중에도
// 다른 처리가 멈추지 않게 하려고.
//   OCR2A = F_CPU / (2 × 128 × f) − 1   (토글이라 ×2, 분주비 128)
//   예) 1000Hz → 61.   OCR2A가 8비트라 약 245Hz가 최저음.
void tone(uint16_t freqHz) {
  if (freqHz < 250) {
    silence();
    return;
  }
  uint32_t ocr = F_CPU / (2UL * 128UL * freqHz) - 1;
  if (ocr > 255) ocr = 255;

  noInterrupts();
  TCCR2A = _BV(WGM21);              // CTC 모드
  TCCR2B = _BV(CS22) | _BV(CS20);   // 분주비 128 (CS22=1, CS21=0, CS20=1)
  OCR2A  = ocr;
  TCNT2  = 0;
  TIMSK2 |= _BV(OCIE2A);            // 비교일치 인터럽트 켜기
  interrupts();
}

void beep(uint16_t freqHz, uint16_t ms) {
  tone(freqHz);
  beepEndMs = millis() + ms;
  beepTimed = true;
}

void silence() {
  TIMSK2 &= ~_BV(OCIE2A);   // 인터럽트 끄기
  TCCR2B = 0;               // 타이머 멈춤
  PORTD &= ~_BV(PD4);       // 부저 핀은 LOW로
  beepTimed = false;
}

// ---------------------------------------------------------------
// NeoPixel 링
// ---------------------------------------------------------------
// show()가 약 0.6ms 인터럽트를 끄므로 UART 수신 보호를 위해 30ms에 한 번만 갱신
bool ringDue() { return millis() - lastRingMs >= 30; }

void ringClear() { ring.clear(); }

void ringPixel(uint8_t i, uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  ring.setPixelColor(i % NEOPIXEL_COUNT, ring.Color(r, g, b, w));   // 16 이상은 한 바퀴 돌아서
}

void ringFill(uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  ring.fill(ring.Color(r, g, b, w));
}

void ringShow() {
  lastRingMs = millis();
  ring.show();
}

}
