// hw.h
// 센서와 출력 장치를 다루는 함수 목록.
// 게임 코드(game.cpp)는 핀 번호를 몰라도 되도록 여기 있는 함수만 부른다.
#pragma once
#include <Arduino.h>

namespace Hw {

// takeSwitches()가 돌려주는 값의 비트
const uint8_t SW_START   = 0x01;   // SW1이 눌렸음
const uint8_t SW_CONFIRM = 0x02;   // SW2가 눌렸음

void init();
void update();            // loop()에서 계속 불러 준다. 센서를 정해진 주기로 읽음

// 입력
uint8_t  takeSwitches();  // 눌린 버튼을 알려 주고 기록을 지운다
uint16_t pot();           // 가변저항 0~1023
uint16_t ldr();           // 조도센서 0~1023 (밝을수록 큼)
uint16_t ldrNow();        // 조도센서를 지금 바로 한 번 읽기 (보정할 때 사용)
uint16_t distMm();        // 초음파 거리 mm (못 재면 0)
int16_t  tempX10();       // 온도 × 10  (예: 23.5℃ → 235)
int16_t  humX10();        // 습도 × 10
bool     dhtValid();      // 온습도 값을 한 번이라도 제대로 읽었는지

// 출력
void laser(bool on);      // 광신호 LED
void relay(bool on);      // 경광등
void statusLed(bool on);
void servoDeg(uint8_t deg);
void motor(uint8_t pwm);  // 0이면 정지, 1~255는 그 속도로 회전

// 부저
void tone(uint16_t freqHz);               // 계속 울림
void beep(uint16_t freqHz, uint16_t ms);  // ms 뒤에 저절로 꺼짐
void silence();

// NeoPixel 링
bool ringDue();           // 다시 그릴 시간(30ms)이 됐는지
void ringClear();
void ringPixel(uint8_t i, uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0);
void ringFill(uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0);
void ringShow();

}
