// config.h
// 핀 번호, 통신 속도, 게임 규칙 숫자를 전부 모아 둔 파일.
// 배선을 바꾸거나 난이도를 조절할 때는 이 파일만 고치면 된다.
#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------
// 핀 배치
// ---------------------------------------------------------------
// D0, D1은 USB(PC 통신)가 쓰므로 비워 둔다.
const uint8_t PIN_SW_START   = 2;   // SW1 시작/리셋 버튼 (INT0 인터럽트 핀)
const uint8_t PIN_SW_DISARM  = 3;   // SW2 광신호 자리 확정 버튼 (INT1 인터럽트 핀)
const uint8_t PIN_BUZZER     = 4;   // 수동 부저 (Timer2 인터럽트로 직접 소리 생성)
const uint8_t PIN_MOTOR_PWM  = 5;   // 모터 드라이버 PWMA (속도)
const uint8_t PIN_NEOPIXEL   = 6;   // NeoPixel 링 DIN
const uint8_t PIN_MOTOR_IN1  = 7;   // 모터 드라이버 AIN1 (방향)
const uint8_t PIN_MOTOR_IN2  = 8;   // 모터 드라이버 AIN2 (방향)
const uint8_t PIN_SERVO      = 9;   // 서보 (금고 걸쇠)
const uint8_t PIN_US_TRIG    = 10;  // 초음파 Trig
const uint8_t PIN_US_ECHO    = 11;  // 초음파 Echo
const uint8_t PIN_DHT        = 12;  // 온습도 센서 DATA
const uint8_t PIN_STATUS_LED = 13;  // 게임 중 켜지는 LED
const uint8_t PIN_POT        = A0;  // 가변저항 (금고 다이얼)
const uint8_t PIN_LDR        = A1;  // 조도센서 (광신호를 받는 쪽)
const uint8_t PIN_LASER_LED  = A2;  // 광신호 LED (빛을 쏘는 쪽)
const uint8_t PIN_RELAY      = A3;  // 릴레이 (경광등 켜기)

// 릴레이 모듈마다 HIGH에서 붙는 것도 있고 LOW에서 붙는 것도 있다.
// 우리 모듈이 반대로 동작하면 아래 두 줄의 HIGH, LOW만 바꾸면 된다.
const uint8_t RELAY_ON_LEVEL  = HIGH;
const uint8_t RELAY_OFF_LEVEL = LOW;

// ---------------------------------------------------------------
// UART 통신
// ---------------------------------------------------------------
// 19200bps를 고른 이유: NeoPixel이 색을 보내는 동안(약 0.6ms) 인터럽트가 꺼지는데,
// 이 속도면 그동안 들어온 바이트가 수신 버퍼에서 넘치지 않는다.
const uint32_t UART_BAUD = 19200;
#define UART_CONFIG SERIAL_8E1      // 8비트, 짝수(Even) 패리티, 스톱비트 1

// ---------------------------------------------------------------
// 장치 설정
// ---------------------------------------------------------------
const uint8_t  NEOPIXEL_COUNT      = 16;   // 링 LED 개수
const uint8_t  NEOPIXEL_BRIGHTNESS = 40;   // 밝기 0~255 (너무 밝으면 전류가 많이 흐름)
const uint8_t  SERVO_LOCK_DEG      = 90;   // 걸쇠 잠김 각도
const uint8_t  SERVO_OPEN_DEG      = 0;    // 걸쇠 열림 각도
const uint8_t  MOTOR_SPIN_PWM      = 180;  // 보물 턴테이블 속도 (0~255)
const uint16_t DEBOUNCE_MS         = 150;  // 버튼 떨림(채터링)을 무시하는 시간

// 센서를 몇 ms마다 읽을지
const uint16_t ADC_PERIOD_MS = 20;     // 가변저항, 조도센서
const uint16_t US_PERIOD_MS  = 60;     // 초음파 (메아리가 사라질 시간을 줌)
const uint16_t DHT_PERIOD_MS = 2000;   // DHT22는 2초보다 자주 읽으면 안 됨 (데이터시트)
const uint32_t US_TIMEOUT_US = 12000;  // 초음파 응답을 최대 12ms만 기다림 (약 2m)

// ---------------------------------------------------------------
// 게임 기본값 (PC에서 SET_CONFIG 명령으로 바꿀 수 있음)
// ---------------------------------------------------------------
const uint16_t DEFAULT_TIME_LIMIT_S = 120;  // 제한 시간
const uint8_t  DEFAULT_MAX_STRIKES  = 3;    // 경고 몇 번에 검거되는지
const uint8_t  DEFAULT_LASER_MARGIN = 50;   // 빛 판정 기준(%) : 주변광과 LED광의 중간
const uint8_t  DEFAULT_HOLD_TOL_MM  = 15;   // 3단계 손 높이 허용 오차 (mm)
const uint8_t  DEFAULT_DIAL_TOL     = 1;    // 2단계 다이얼 허용 오차 (칸)

// 보정 단계
const uint16_t CALIB_PHASE_MS = 400;   // LED 끈 채로 0.4초, 켠 채로 0.4초 측정

// 1단계 광신호 해킹
const uint8_t  LIGHT_DIGITS       = 3;     // 비밀번호 자릿수
const uint8_t  LIGHT_MAX_DIGIT    = 4;     // 각 자리는 1~4 (링 16칸에 3자리가 다 들어가도록)
const uint8_t  LIGHT_MAX_COUNT    = 9;     // 한 자리에서 셀 수 있는 최대 횟수
const uint16_t LIGHT_SHOW_MS      = 4000;  // 비밀번호를 보여 주는 시간
const uint16_t LIGHT_MIN_BLOCK_MS = 60;    // 이 시간 이상 가려야 1번으로 셈 (손 떨림 무시)
const uint16_t LIGHT_RESET_MS     = 2000;  // 이 시간 이상 계속 가리면 그 자리를 0으로 되돌림

// 2단계 금고 다이얼
const uint8_t  DIAL_NOTCHES     = 32;    // 다이얼 눈금 수 (가변저항 0~1023을 32칸으로 나눔)
const uint16_t DIAL_HOLD_MS     = 1500;  // 정답에서 이만큼 멈춰 있어야 통과
const int16_t  BREATH_DELTA_X10 = 40;    // 습도가 4.0%p 오르면 입김으로 판정
const uint16_t HINT_SHOW_MS     = 3000;  // 입김 힌트를 보여 주는 시간

// 3단계 동작감지
const uint16_t HOLD_MIN_MM = 80;    // 목표 높이 범위 8~15cm (매 판 무작위)
const uint16_t HOLD_MAX_MM = 150;
const uint16_t HOLD_MS     = 3000;  // 목표 높이에서 이만큼 버텨야 통과

// 경비원 스킬
const uint16_t PATROL_WARN_MS  = 700;    // 순찰 예고 (도둑이 멈출 시간)
const uint16_t PATROL_MS       = 3000;   // 순찰 시간 (움직이면 경고)
const uint16_t PATROL_POT_TOL  = 40;     // 순찰 중 이만큼 다이얼이 움직이면 적발
const uint16_t PATROL_DIST_TOL = 30;     // 순찰 중 손 높이가 3cm 넘게 바뀌면 적발
const uint16_t DARK_MS         = 6000;   // 암흑: 링과 힌트 소리를 끄는 시간
const uint32_t CD_PATROL_MS    = 12000;  // 쿨타임 (연타 방지)
const uint32_t CD_RECODE_MS    = 20000;
const uint32_t CD_DARK_MS      = 15000;

// 결과 연출
const uint16_t VAULT_SPIN_MS = 4000;  // 턴테이블이 도는 시간
const uint16_t SIREN_MS      = 5000;  // 사이렌 시간
