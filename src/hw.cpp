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
#if NEOPIXEL_RGBW
static Adafruit_NeoPixel ring(NEOPIXEL_COUNT, PIN_NEOPIXEL, NEO_GRBW + NEO_KHZ800);  // RGBW 링
#else
static Adafruit_NeoPixel ring(NEOPIXEL_COUNT, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);   // RGB 링
#endif
static DHT dht(PIN_DHT, DHT22);

// 버튼 ISR이 세우는 플래그
static volatile uint8_t  swFlags = 0;
static volatile uint32_t lastPressMs[2] = {0, 0};
// 손을 뗄 때도 접점이 튀면서 FALLING이 생겨 한 번 누른 게 두 번으로 잡혔다.
// 그래서 한 번 받으면 잠그고(armed=false), 버튼이 50ms 이상 계속 떨어져 있어야 다시 받는다.
static volatile bool armed[2] = {true, true};
static uint32_t releasedSince[2] = {0, 0};
const uint16_t RELEASE_STABLE_MS = 50;
// 실제 보드에서 조도센서를 가릴 때(부저 "삑")마다 SW2가 저절로 눌린 것처럼 잡혔다.
// 부저 전류가 GND를 흔들 때 내부 풀업(약 35kΩ)만 걸린 D3에 짧은 잡음 펄스가 생겨 FALLING으로 보인 것.
// 그래서 ISR은 "눌린 것 같다(pending)"까지만 표시하고, loop()에서 핀이 20ms 이상 LOW로 유지될 때만 진짜 누름으로 인정한다.
// 잡음 펄스는 수 µs라 이 확인을 통과하지 못하고, 사람 손가락은 최소 수십 ms를 누른다.
static volatile bool     pending[2] = {false, false};
static volatile uint32_t pendingSince[2] = {0, 0};
const uint16_t PRESS_CONFIRM_MS = 20;

// update()가 주기적으로 읽어 둔 센서 값. 게임 코드는 이 값만 쓴다.
static uint16_t potVal = 0, ldrVal = 0, distVal = 0;
static int16_t  tempVal = 0, humVal = 0;
static bool     dhtOk = false;
static uint32_t lastAdcMs = 0, lastUsMs = 0, lastDhtMs = 0;

static uint32_t beepEndMs = 0;
static bool     beepTimed = false;
static uint32_t lastRingMs = 0;

// === 인터럽트 ===

// 버튼 ISR: 채터링 제거 후 플래그만 세우고, 처리는 loop()의 game_update()에서 한다.
static void onStartPressed() {
  uint32_t now = millis();
  if (armed[0] && now - lastPressMs[0] > DEBOUNCE_MS) {
    armed[0] = false;
    lastPressMs[0] = now;
    pending[0] = true;
    pendingSince[0] = now;
  }
}

static void onConfirmPressed() {
  uint32_t now = millis();
  if (armed[1] && now - lastPressMs[1] > DEBOUNCE_MS) {
    armed[1] = false;
    lastPressMs[1] = now;
    pending[1] = true;
    pendingSince[1] = now;
  }
}

// Timer2 비교일치마다 부저 핀(PD4) 토글 → 구형파
ISR(TIMER2_COMPA_vect) {
  PORTD ^= _BV(PD4);
}

// === 초음파 거리 측정 ===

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

void hw_init() {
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

  hw_relay(false);
  hw_laser(false);
  hw_motor(0);
  hw_statusLed(false);

  servo.attach(PIN_SERVO);
  hw_servoDeg(SERVO_LOCK_DEG);

  ring.begin();
  ring.setBrightness(NEOPIXEL_BRIGHTNESS);
  ring.clear();
  ring.show();

  dht.begin();
  potVal = analogRead(PIN_POT);
  ldrVal = analogRead(PIN_LDR);
}

// 센서별로 주기가 달라서 각각 millis()로 따로 관리 (delay 없음)
// 버튼이 떨어진 채로 50ms 유지되면 다음 누름을 받을 수 있게 다시 연다
static void rearmButtons(uint32_t now) {
  const uint8_t pins[2] = { PIN_SW_START, PIN_SW_CONFIRM };
  const uint8_t bits[2] = { SW_START, SW_CONFIRM };
  for (uint8_t i = 0; i < 2; i++) {
    // ISR이 잡은 눌림을 확인: 20ms 동안 계속 LOW면 진짜, 그 전에 HIGH로 돌아가면 잡음으로 버림
    if (pending[i]) {
      if (digitalRead(pins[i]) == HIGH) {
        pending[i] = false;                                   // 잡음 펄스: 없던 일로 하고 바로 다시 받을 수 있게
        armed[i] = true;
        lastPressMs[i] = 0;
      } else if (now - pendingSince[i] >= PRESS_CONFIRM_MS) {
        pending[i] = false;
        noInterrupts();
        swFlags |= bits[i];
        interrupts();
      }
    }
    if (digitalRead(pins[i]) == HIGH) {                 // 풀업이라 떼면 HIGH
      if (releasedSince[i] == 0) releasedSince[i] = now | 1;
      else if (!armed[i] && now - releasedSince[i] >= RELEASE_STABLE_MS) armed[i] = true;
    } else {
      releasedSince[i] = 0;
    }
  }
}

void hw_update() {
  uint32_t now = millis();
  rearmButtons(now);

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
    hw_silence();
  }
}

uint8_t hw_takeSwitches() {
  // ISR과 동시에 접근하지 않도록 잠깐 막음
  noInterrupts();
  uint8_t flags = swFlags;
  swFlags = 0;
  interrupts();
  return flags;
}

uint16_t hw_pot()      { return potVal; }
uint16_t hw_ldr()      { return ldrVal; }
uint16_t hw_ldrNow()   { return analogRead(PIN_LDR); }
uint16_t hw_distMm()   { return distVal; }
int16_t  hw_tempX10()  { return tempVal; }
int16_t  hw_humX10()   { return humVal; }
bool     hw_dhtValid() { return dhtOk; }

void hw_laser(bool on)     { digitalWrite(PIN_LASER_LED, on ? HIGH : LOW); }
void hw_relay(bool on)     { digitalWrite(PIN_RELAY, on ? RELAY_ON_LEVEL : RELAY_OFF_LEVEL); }
void hw_statusLed(bool on) { digitalWrite(PIN_STATUS_LED, on ? HIGH : LOW); }

void hw_servoDeg(uint8_t deg) {
  if (deg > 180) deg = 180;
  servo.write(deg);
}

// 턴테이블은 한 방향만 돌면 돼서 정방향/정지만 구현
void hw_motor(uint8_t pwm) {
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

// === 부저: Timer2를 CTC 모드로 직접 설정 ===

// Arduino tone()을 쓰지 않고 레지스터를 직접 설정했다. 소리가 나는 동안에도
// loop()는 멈추지 않고, 주파수 계산을 코드에서 그대로 확인할 수 있다.
//   OCR2A = F_CPU / (2 × 128 × f) − 1   (토글이라 ×2, 분주비 128)
//   예) 1000Hz → 61.
// 분주비 128: OCR2A(8비트)가 255를 넘지 않는 최저음이 244Hz라 멜로디의 247Hz까지 낼 수 있다.
// (Timer0·1에는 128이 없고, 64면 최저음이 488Hz로 올라감)
void hw_tone(uint16_t freqHz) {
  if (freqHz < 245) {
    hw_silence();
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

void hw_beep(uint16_t freqHz, uint16_t ms) {
  hw_tone(freqHz);
  beepEndMs = millis() + ms;
  beepTimed = true;
}

void hw_silence() {
  TIMSK2 &= ~_BV(OCIE2A);   // 인터럽트 끄기
  TCCR2B = 0;               // 타이머 멈춤
  PORTD &= ~_BV(PD4);       // 부저 핀은 LOW로
  beepTimed = false;
}

// === NeoPixel 링 ===

// show()가 약 0.6ms 인터럽트를 끄므로 UART 수신 보호를 위해 30ms에 한 번만 갱신
bool hw_ringDue() { return millis() - lastRingMs >= 30; }

void hw_ringClear() { ring.clear(); }

// RGB 링에는 흰색 LED가 없으므로 흰색 값을 R·G·B에 더해서 낸다
static uint8_t addSat(uint8_t a, uint8_t b) {
  uint16_t s = (uint16_t)a + b;
  return s > 255 ? 255 : (uint8_t)s;
}

static uint32_t ringColor(uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
#if NEOPIXEL_RGBW
  return ring.Color(r, g, b, w);
#else
  return ring.Color(addSat(r, w), addSat(g, w), addSat(b, w));
#endif
}

void hw_ringPixel(uint8_t i, uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  ring.setPixelColor(i % NEOPIXEL_COUNT, ringColor(r, g, b, w));   // 링 칸 수를 넘으면 한 바퀴 돌아서
}

void hw_ringFill(uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  ring.fill(ringColor(r, g, b, w));
}

void hw_ringShow() {
  lastRingMs = millis();
  ring.show();
}

