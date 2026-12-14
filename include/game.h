// game.h
// 게임 진행(상태 머신)과 경비원 스킬.
//
// 상태 흐름:
//   대기 → 보정 → 1단계 광신호 → 2단계 다이얼 → 3단계 손 높이 → 금고 열림
//   1~3단계 도중 경고가 한도에 차거나 시간이 다 되면 → 검거
//   금고 열림 / 검거에서 SW1 또는 GAME_RESET → 대기
#pragma once
#include <Arduino.h>

// 상태 번호 (EVT_STATE, STATUS로 PC에 그대로 전달됨)
enum GameState {
  ST_IDLE        = 0,  // 대기
  ST_CALIBRATE   = 1,  // 광센서 보정
  ST_STAGE_LIGHT = 2,  // 1단계 광신호 해킹
  ST_STAGE_DIAL  = 3,  // 2단계 금고 다이얼
  ST_STAGE_HOLD  = 4,  // 3단계 동작감지 (손 높이)
  ST_VAULT_OPEN  = 5,  // 도둑 승리
  ST_CAUGHT      = 6,  // 경비원 승리
};

// 상태가 바뀐 원인
const uint8_t CAUSE_PC     = 0;  // 경비원 조작 (PC 명령)
const uint8_t CAUSE_SWITCH = 1;  // 도둑 조작 (버튼)
const uint8_t CAUSE_AUTO   = 2;  // 자동 진행 (게임 규칙)

// 경고 사유
const uint8_t REASON_LIGHT   = 1;  // 광신호를 틀리게 입력
const uint8_t REASON_PATROL  = 2;  // 순찰 중에 움직임
const uint8_t REASON_TIMEOUT = 3;  // 시간 초과

void game_init();
void game_update();   // loop()에서 계속 호출

// PC 명령이 부르는 함수들. 성공하면 ERR_OK, 아니면 오류 코드를 돌려준다.
uint8_t game_start(uint8_t cause);
uint8_t game_reset(uint8_t cause);
uint8_t game_skillPatrol();
uint8_t game_skillRecode();
uint8_t game_skillDark();
uint8_t game_setConfig(uint8_t id, uint16_t value);
uint8_t game_testOutput(uint8_t device, uint8_t value);

void game_fillStatus(uint8_t out[8]);   // STATUS 패킷 내용 채우기
bool game_laserBlockedNow();            // 1단계에서 지금 빛이 가려져 있는지
void game_lightProgress(uint8_t* digit, uint8_t* count);   // 1단계 입력 중인 자리(0~2)와 가린 횟수

