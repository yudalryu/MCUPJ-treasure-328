// protocol.cpp
// PC에서 온 바이트를 패킷으로 모으고, 명령을 실행한 뒤 응답을 보낸다.
//
// 응답 규칙
//   1. 명령 하나에 응답 하나 (보통 ACK, GET_STATUS만 STATUS로 답함)
//   2. 실행할 수 없는 명령은 실행하지 않고 NAK + 오류 코드로 이유를 알려 줌
//   3. 명령 때문에 생긴 이벤트(상태 변경 등)는 응답보다 나중에 보냄
//      → 이벤트는 바로 보내지 않고 큐에 모았다가 loop()의 flushEvents()에서 보냄
//   4. 시리얼에는 패킷만 보낸다 (디버그용 Serial.print 금지)
#include "protocol.h"
#include "game.h"
#include "hw.h"
#include "config.h"

// ---------------------------------------------------------------
// 수신 상태
// ---------------------------------------------------------------
// 바이트가 하나씩 들어오므로 "지금 패킷의 어느 부분을 기다리는 중인지"를 기억한다.
enum RxStep { WAIT_STX, WAIT_CMD, WAIT_LEN, WAIT_DATA, WAIT_CHK, WAIT_ETX };

static RxStep   rxStep = WAIT_STX;
static uint8_t  rxCmd = 0;
static uint8_t  rxLen = 0;
static uint8_t  rxCount = 0;          // DATA를 몇 바이트 받았는지
static uint8_t  rxChk = 0;            // 받으면서 계산한 XOR
static bool     rxChkOk = true;
static uint8_t  rxData[Proto::MAX_LEN];
static uint32_t rxLastByteMs = 0;

// ---------------------------------------------------------------
// 이벤트 큐 (원형 버퍼, 최대 7개)
// ---------------------------------------------------------------
struct Event {
  uint8_t cmd;
  uint8_t len;
  uint8_t data[12];
};
const uint8_t QUEUE_SIZE = 8;
static Event   queue[QUEUE_SIZE];
static uint8_t qHead = 0;   // 다음에 넣을 자리
static uint8_t qTail = 0;   // 다음에 꺼낼 자리

// 센서 스트림 설정
static bool     streamOn = false;
static uint16_t streamIntervalMs = 200;
static uint32_t streamLastMs = 0;

static void sendAck(uint8_t cmd) {
  Proto::sendPacket(Proto::RSP_ACK, &cmd, 1);
}

static void sendNak(uint8_t cmd, uint8_t err) {
  uint8_t d[2] = { cmd, err };
  Proto::sendPacket(Proto::RSP_NAK, d, 2);
}

// ---------------------------------------------------------------
// 명령 실행
// ---------------------------------------------------------------
// 명령마다 필요한 DATA 길이를 먼저 확인하고, 맞으면 게임 쪽 함수를 부른다.
// 게임 함수는 성공하면 ERR_OK, 실패하면 오류 코드를 돌려준다.
static void runCommand(uint8_t cmd, const uint8_t* d, uint8_t len) {
  uint8_t needLen;
  switch (cmd) {
    case Proto::CMD_SET_CONFIG:  needLen = 3; break;
    case Proto::CMD_SET_STREAM:  needLen = 2; break;
    case Proto::CMD_TEST_OUTPUT: needLen = 2; break;
    case Proto::CMD_PING:
    case Proto::CMD_GET_STATUS:
    case Proto::CMD_GAME_START:
    case Proto::CMD_GAME_RESET:
    case Proto::CMD_SKILL_PATROL:
    case Proto::CMD_SKILL_RECODE:
    case Proto::CMD_SKILL_DARK:  needLen = 0; break;
    default:
      sendNak(cmd, Proto::ERR_UNKNOWN_CMD);
      return;
  }
  if (len != needLen) {
    sendNak(cmd, Proto::ERR_LEN_MISMATCH);
    return;
  }

  uint8_t result = Proto::ERR_OK;
  switch (cmd) {
    case Proto::CMD_PING:
      break;
    case Proto::CMD_GET_STATUS:
      Proto::sendStatus();          // 이 명령만 ACK 대신 STATUS로 답한다
      return;
    case Proto::CMD_GAME_START:   result = Game::start(Game::CAUSE_PC); break;
    case Proto::CMD_GAME_RESET:   result = Game::reset(Game::CAUSE_PC); break;
    case Proto::CMD_SKILL_PATROL: result = Game::skillPatrol(); break;
    case Proto::CMD_SKILL_RECODE: result = Game::skillRecode(); break;
    case Proto::CMD_SKILL_DARK:   result = Game::skillDark(); break;
    case Proto::CMD_SET_CONFIG:
      result = Game::setConfig(d[0], (d[1] << 8) | d[2]);
      break;
    case Proto::CMD_TEST_OUTPUT:
      result = Game::testOutput(d[0], d[1]);
      break;
    case Proto::CMD_SET_STREAM:
      // d[0]: 0 끄기 / 1 켜기,  d[1]: 간격 ×10ms (10~100 → 100~1000ms)
      if (d[0] > 1 || d[1] < 10 || d[1] > 100) {
        result = Proto::ERR_OUT_OF_RANGE;
      } else {
        streamOn = d[0];
        streamIntervalMs = d[1] * 10;
      }
      break;
  }

  if (result == Proto::ERR_OK) sendAck(cmd);
  else                         sendNak(cmd, result);
}

namespace Proto {

void init() {
  Serial.begin(UART_BAUD, UART_CONFIG);
}

// 들어온 바이트를 하나씩 보면서 패킷을 완성한다.
void poll() {
  // 패킷을 받는 도중 50ms 넘게 다음 바이트가 안 오면 그 패킷은 버린다
  if (rxStep != WAIT_STX && millis() - rxLastByteMs > RX_TIMEOUT_MS) {
    sendNak(rxCmd, ERR_TIMEOUT);
    rxStep = WAIT_STX;
  }

  while (Serial.available() > 0) {
    uint8_t b = Serial.read();
    rxLastByteMs = millis();

    switch (rxStep) {
      case WAIT_STX:
        // STX가 오기 전까지 들어오는 바이트는 잡음으로 보고 무시
        if (b == STX) rxStep = WAIT_CMD;
        break;

      case WAIT_CMD:
        rxCmd = b;
        rxChk = b;
        rxStep = WAIT_LEN;
        break;

      case WAIT_LEN:
        rxLen = b;
        rxChk ^= b;
        if (rxLen > MAX_LEN) {
          sendNak(rxCmd, ERR_LEN_OVER);
          rxStep = WAIT_STX;
        } else if (rxLen == 0) {
          rxStep = WAIT_CHK;
        } else {
          rxCount = 0;
          rxStep = WAIT_DATA;
        }
        break;

      case WAIT_DATA:
        rxData[rxCount] = b;
        rxCount++;
        rxChk ^= b;
        if (rxCount == rxLen) rxStep = WAIT_CHK;   // LEN만큼 다 받았으면 다음은 체크섬
        break;

      case WAIT_CHK:
        rxChkOk = (b == rxChk);
        rxStep = WAIT_ETX;
        break;

      case WAIT_ETX:
        rxStep = WAIT_STX;
        if (b != ETX)  sendNak(rxCmd, ERR_ETX);
        else if (!rxChkOk) sendNak(rxCmd, ERR_CHECKSUM);
        else           runCommand(rxCmd, rxData, rxLen);
        break;
    }
  }
}

void sendPacket(uint8_t cmd, const uint8_t* data, uint8_t len) {
  uint8_t chk = cmd ^ len;
  Serial.write(STX);
  Serial.write(cmd);
  Serial.write(len);
  for (uint8_t i = 0; i < len; i++) {
    Serial.write(data[i]);
    chk ^= data[i];
  }
  Serial.write(chk);
  Serial.write(ETX);
}

void sendStatus() {
  uint8_t d[8];
  Game::fillStatus(d);
  sendPacket(RSP_STATUS, d, 8);
}

// 이벤트를 큐에 넣는다. 큐가 꽉 차면 새 이벤트는 버린다.
void queueEvent(uint8_t cmd, const uint8_t* data, uint8_t len) {
  uint8_t next = (qHead + 1) % QUEUE_SIZE;
  if (next == qTail) return;
  if (len > sizeof(queue[0].data)) len = sizeof(queue[0].data);

  queue[qHead].cmd = cmd;
  queue[qHead].len = len;
  memcpy(queue[qHead].data, data, len);
  qHead = next;
}

void flushEvents() {
  while (qTail != qHead) {
    sendPacket(queue[qTail].cmd, queue[qTail].data, queue[qTail].len);
    qTail = (qTail + 1) % QUEUE_SIZE;
  }
}

// 센서 스트림: [가변저항(2), 조도(2), 거리mm(2), 온도×10(2), 습도×10(2), 빛 가려짐(1)]
void streamTick() {
  if (!streamOn) return;
  if (millis() - streamLastMs < streamIntervalMs) return;
  streamLastMs = millis();

  uint16_t pot  = Hw::pot();
  uint16_t ldr  = Hw::ldr();
  uint16_t dist = Hw::distMm();
  int16_t  temp = Hw::tempX10();
  int16_t  hum  = Hw::humX10();

  uint8_t d[11];
  d[0] = pot >> 8;   d[1] = pot;
  d[2] = ldr >> 8;   d[3] = ldr;
  d[4] = dist >> 8;  d[5] = dist;
  d[6] = temp >> 8;  d[7] = temp;
  d[8] = hum >> 8;   d[9] = hum;
  d[10] = Game::laserBlockedNow() ? 1 : 0;   // 대시보드 CCTV에 "빛 가려짐" 표시용
  sendPacket(RSP_SENSOR, d, 11);
}

}
