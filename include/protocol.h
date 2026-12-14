// protocol.h
// PC와 주고받는 패킷의 규칙과 코드표.
//
// 패킷 모양:  STX(0x02) | CMD | LEN | DATA(LEN바이트) | CHK | ETX(0x03)
//   - LEN  : DATA 길이 0~16
//   - CHK  : CMD, LEN, DATA를 전부 XOR한 값 (전송 중 깨졌는지 확인용)
//   - 2바이트 숫자는 상위 바이트를 먼저 보낸다
//
// 받을 때는 LEN을 먼저 읽고 DATA를 정확히 그만큼 읽는다.
// 그래서 DATA 안에 0x03이 섞여 있어도 패킷 끝으로 착각하지 않는다.
// 자세한 표는 docs/PROTOCOL.md
#pragma once
#include <Arduino.h>

const uint8_t  STX = 0x02;
const uint8_t  ETX = 0x03;
const uint8_t  MAX_LEN = 16;
const uint16_t RX_TIMEOUT_MS = 50;   // 패킷 중간에 50ms 넘게 끊기면 버림

// PC → UNO 명령
const uint8_t CMD_PING         = 0x01;  // 연결 확인            → ACK
const uint8_t CMD_GET_STATUS   = 0x02;  // 현재 상태 요청       → STATUS
const uint8_t CMD_GAME_START   = 0x10;  // 게임 시작            → ACK
const uint8_t CMD_GAME_RESET   = 0x11;  // 대기 상태로          → ACK
const uint8_t CMD_SKILL_PATROL = 0x20;  // 경비원 스킬: 순찰    → ACK
const uint8_t CMD_SKILL_RECODE = 0x21;  // 경비원 스킬: 비번 변경
const uint8_t CMD_SKILL_DARK   = 0x22;  // 경비원 스킬: 암흑
const uint8_t CMD_SET_CONFIG   = 0x30;  // 설정 변경 [번호, 값(2)]
const uint8_t CMD_SET_STREAM   = 0x31;  // 센서 스트림 [켜기, 간격×10ms]
const uint8_t CMD_TEST_OUTPUT  = 0x32;  // 출력 장치 점검 [장치, 값]

// UNO → PC 응답과 이벤트
const uint8_t RSP_ACK    = 0x80;  // 성공 [처리한 명령]
const uint8_t RSP_NAK    = 0x81;  // 실패 [받은 명령, 오류 코드]
const uint8_t EVT_SWITCH = 0x90;  // 버튼 눌림 [1 또는 2]
const uint8_t EVT_STATE  = 0x91;  // 상태 바뀜 [새 상태, 원인]
const uint8_t EVT_STRIKE = 0x92;  // 경고 [사유, 누적 횟수]
const uint8_t EVT_STAGE  = 0x93;  // 단계 통과 [단계 번호]
const uint8_t EVT_HINT   = 0x94;  // 입김 힌트 사용 [습도 상승×10 (2)]
const uint8_t EVT_CALIB  = 0x95;  // 광센서 보정 결과 [주변광(2), LED광(2)]
const uint8_t RSP_SENSOR = 0xA0;  // 센서 스트림 (13바이트)
const uint8_t RSP_STATUS = 0xB0;  // 상태 (8바이트). 켜질 때 한 번 자동으로 보냄

// NAK 오류 코드
const uint8_t ERR_OK           = 0x00;
const uint8_t ERR_ETX          = 0x01;  // 끝 바이트가 0x03이 아님
const uint8_t ERR_LEN_OVER     = 0x02;  // LEN이 16보다 큼
const uint8_t ERR_UNKNOWN_CMD  = 0x03;  // 없는 명령
const uint8_t ERR_LEN_MISMATCH = 0x04;  // 명령에 맞지 않는 LEN
const uint8_t ERR_OUT_OF_RANGE = 0x05;  // 값이 허용 범위 밖
const uint8_t ERR_CHECKSUM     = 0x06;  // 체크섬이 다름
const uint8_t ERR_BAD_STATE    = 0x07;  // 지금은 할 수 없는 명령 (예: 게임 전에 순찰)
const uint8_t ERR_COOLDOWN     = 0x08;  // 스킬 쿨타임 중
const uint8_t ERR_TIMEOUT      = 0x09;  // 패킷이 중간에 끊김

void proto_init();
void proto_poll();          // 들어온 바이트 처리 (loop에서 계속 호출)
void proto_flushEvents();   // 모아 둔 이벤트 보내기
void proto_streamTick();    // 센서 스트림 보내기
void proto_sendPacket(uint8_t cmd, const uint8_t* data, uint8_t len);
void proto_sendStatus();
void proto_queueEvent(uint8_t cmd, const uint8_t* data, uint8_t len);

