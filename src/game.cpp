// game.cpp
// 게임 진행을 담당하는 상태 머신.
//
// update()가 현재 상태에 맞는 함수 하나만 실행한다. 시간 판단은 전부 millis() 비교.
//
//   1단계 광신호 해킹 : 링에 색으로 보인 비밀번호(예: 빨2 초1 파3)를 기억해서
//                       LED와 조도센서 사이를 그 횟수만큼 가리고 SW2로 한 자리씩 확정
//   2단계 금고 다이얼  : 가변저항을 돌려 정답 칸 찾기 (정답에 가까울수록 틱 소리가 높아짐)
//   3단계 동작감지     : 초음파 센서 위 목표 높이에 손을 3초 동안 유지
#include "game.h"
#include "hw.h"
#include "protocol.h"
#include "config.h"

// === 설정 (PC에서 SET_CONFIG로 바꿀 수 있는 값) ===

static uint16_t cfgTimeLimitS  = DEFAULT_TIME_LIMIT_S;
static uint8_t  cfgMaxStrikes  = DEFAULT_MAX_STRIKES;
static uint8_t  cfgLightMargin = DEFAULT_LASER_MARGIN;
static uint8_t  cfgHoldTolMm   = DEFAULT_HOLD_TOL_MM;
static uint8_t  cfgDialTol     = DEFAULT_DIAL_TOL;

// === 게임 전체 ===

static GameState    state = ST_IDLE;
static uint32_t stateStartMs = 0;    // 지금 상태에 들어온 시각
static uint32_t gameStartMs = 0;     // 제한 시간을 재기 시작한 시각
static uint8_t  strikes = 0;         // 받은 경고 수
static uint32_t flashEndMs = 0;      // 경고를 받으면 이 시각까지 링이 빨갛게 깜빡임
static bool     testRingOn = false;  // 점검 명령으로 링 색을 정해 두었으면 대기 애니메이션을 멈춤

// === 1단계: 광신호 해킹 ===

static uint16_t ldrAmbient = 0;      // LED를 껐을 때 밝기 (주변광)
static uint16_t ldrLit = 0;          // LED를 켰을 때 밝기
static uint16_t ldrThreshold = 0;    // 이 값보다 어두우면 "가렸다"고 판단

static uint8_t  code[LIGHT_DIGITS];  // 비밀번호. 각 자리 1~LIGHT_MAX_DIGIT
static uint8_t  codePos = 0;         // 지금 입력하는 자리 (0, 1, 2)
static uint8_t  coverCount = 0;      // 지금 자리에서 빛을 가린 횟수
static uint32_t codeShowEndMs = 0;   // 비밀번호를 이 시각까지 보여 줌

static bool     wasCovered = false;  // 바로 전 loop에서 가려져 있었는지
static uint32_t coverStartMs = 0;    // 이번에 가리기 시작한 시각
static bool     coverCounted = false;   // 이번 가림을 이미 1번으로 셌는지
static bool     coverResetDone = false; // 이번 가림으로 이미 되돌리기를 했는지

// === 2단계: 금고 다이얼 ===

static uint8_t  dialAnswer = 0;      // 정답 칸 (0~31)
static uint8_t  lastNotch = 255;     // 바로 전에 있던 칸 (255 = 아직 없음)
static bool     dialHolding = false; // 정답 칸에 멈춰 있는 중인지
static uint32_t dialHoldStartMs = 0;

static int16_t  humStart = 0;        // 2단계 시작할 때 습도 (입김 판정 기준)
static bool     humStartSet = false;
static bool     hintUsed = false;    // 입김 힌트는 한 판에 한 번
static bool     replayUsed = false;  // 1단계 비밀번호 다시 보기도 한 판에 한 번
static uint32_t hintEndMs = 0;

// === 3단계: 손 높이 ===

static uint16_t holdTarget = 0;      // 목표 높이 (mm)
static bool     holding = false;     // 목표 높이 안에 있는 중인지
static uint32_t holdStartMs = 0;
static uint32_t lastHoldBeepMs = 0;

// === 경비원 스킬 ===

// 순찰은 "예고(0.7초) → 감시(3초)" 두 구간으로 나뉜다.
static bool     patrolOn = false;        // 순찰 스킬이 진행 중인지 (예고 + 감시)
static bool     patrolWatching = false;  // 예고가 끝나고 감시 중인지
static uint32_t patrolWatchStartMs = 0;
static uint32_t patrolEndMs = 0;
static uint16_t patrolPotStart = 0;      // 감시 시작 순간의 다이얼 값
static uint16_t patrolDistStart = 0;     // 감시 시작 순간의 손 높이

static uint32_t darkEndMs = 0;           // 암흑이 끝나는 시각

// 스킬을 다시 쓸 수 있게 되는 시각 (쿨타임)
static uint32_t patrolReadyMs = 0;
static uint32_t recodeReadyMs = 0;
static uint32_t darkReadyMs = 0;

// === 효과음 ===

// {주파수 Hz, 길이 ms}, 주파수 0 = 쉼표. 비차단으로 한 음씩 재생.
struct Note {
  uint16_t freq;
  uint16_t ms;
};

static const Note* song = nullptr;   // 지금 재생 중인 음표 배열 (없으면 nullptr)
static uint8_t  songLength = 0;
static uint8_t  songIndex = 0;
static uint32_t nextNoteMs = 0;

#define LEN(arr) (sizeof(arr) / sizeof(arr[0]))   // 배열 원소 개수

// 경고: "부웅"
static const Note SND_STRIKE[] = { {300, 400} };
// 마지막 기회 경고: 두 음을 35ms씩 빠르게 오가며 "덜덜덜" 떨다가 낮게 "부우웅"
static const Note SND_LAST_CHANCE[] = {
  {330, 35}, {294, 35}, {330, 35}, {294, 35}, {330, 35}, {294, 35}, {330, 35}, {294, 35},
  {330, 35}, {294, 35}, {330, 35}, {294, 35}, {330, 35}, {294, 35}, {330, 35}, {294, 35},
  {0, 60}, {247, 450},
};
// 광신호 한 자리 맞춤: "띠링"
static const Note SND_DIGIT_OK[] = { {1400, 60}, {0, 30}, {1900, 80} };
// 단계 통과: 올라가는 세 음
static const Note SND_STAGE_CLEAR[] = { {1200, 80}, {0, 20}, {1600, 80}, {0, 20}, {2000, 150} };
// 금고 열림: 도 미 솔 도
static const Note SND_VAULT[] = { {523, 160}, {0, 20}, {659, 160}, {0, 20}, {784, 160}, {0, 20}, {1047, 450} };

// 오프닝 (직접 만든 곡, 약 2초) : 도둑이 몰래 들어가는 느낌
//   살금살금 → 짧게 끊어 치며 반음씩 내려감 (미 솔 파# 파 미 시)
//   눈치     → 두 음을 빠르게 번갈아 (시도시도시도)
//   작전 개시 → 낮은 미에서 높은 미로
// 시작 직후 비밀번호를 보여 주는 4초 동안은 입력을 받지 않으니 힌트 소리와 겹치지 않는다.
static const Note SND_OPENING[] = {
  {330, 70}, {0, 110}, {392, 70}, {0, 110}, {370, 70}, {0, 110},
  {349, 70}, {0, 110}, {330, 70}, {0, 60},  {247, 70}, {0, 200},
  {494, 60}, {523, 60}, {494, 60}, {523, 60}, {494, 60}, {523, 60}, {0, 80},
  {330, 90}, {0, 40}, {659, 350},
};

static void playSong(const Note* notes, uint8_t length) {
  song = notes;
  songLength = length;
  songIndex = 0;
  nextNoteMs = millis();
}

static void updateSong() {
  if (song == nullptr) return;
  if (millis() < nextNoteMs) return;

  if (songIndex >= songLength) {      // 끝까지 다 재생했으면 멈춤
    song = nullptr;
    hw_silence();
    return;
  }

  Note n = song[songIndex];
  songIndex++;
  if (n.freq == 0) hw_silence();
  else             hw_tone(n.freq);
  nextNoteMs = millis() + n.ms;
}

// === 작은 도우미 함수 ===

// 지금이 아직 t 시각 전인지. (예: isBefore(darkEndMs)면 암흑이 진행 중)
static bool isBefore(uint32_t t) {
  return millis() < t;
}

static uint16_t distance(uint16_t a, uint16_t b) {
  if (a > b) return a - b;
  return b - a;
}

static bool inStage() {
  return state == ST_STAGE_LIGHT || state == ST_STAGE_DIAL || state == ST_STAGE_HOLD;
}

static bool isCovered() {
  return hw_ldr() < ldrThreshold;
}

// 가변저항 0~1023을 0~31칸으로 바꿈
static uint8_t currentNotch() {
  return (uint32_t)hw_pot() * DIAL_NOTCHES / 1024;
}

static bool patrolWarning() {   // 순찰 예고 중 (주황 깜빡임)
  return patrolOn && !patrolWatching;
}

static void stopPatrol() {
  patrolOn = false;
  patrolWatching = false;
}

static void clearSkills() {
  stopPatrol();
  darkEndMs = 0;
}

// === 상태 바꾸기 ===

// 새 상태에 들어갈 때 해야 하는 준비(출력 초기화, 문제 만들기 등)를 하고 PC에 알린다.
static void changeState(GameState next, uint8_t cause) {
  state = next;
  stateStartMs = millis();
  testRingOn = false;

  switch (next) {
    case ST_IDLE:
      hw_laser(false);
      hw_relay(false);
      hw_motor(0);
      hw_servoDeg(SERVO_LOCK_DEG);
      hw_statusLed(false);
      song = nullptr;
      hw_silence();
      clearSkills();
      break;

    case ST_CALIBRATE:
      strikes = 0;
      hintUsed = false;
      replayUsed = false;
      clearSkills();
      hw_laser(false);                     // 먼저 LED를 끈 상태의 밝기를 잰다
      hw_statusLed(true);
      playSong(SND_OPENING, LEN(SND_OPENING));
      break;

    case ST_STAGE_LIGHT:
      hw_laser(true);
      for (uint8_t i = 0; i < LIGHT_DIGITS; i++) {
        code[i] = random(1, LIGHT_MAX_DIGIT + 1);   // 1~LIGHT_MAX_DIGIT
      }
      codePos = 0;
      coverCount = 0;
      codeShowEndMs = millis() + LIGHT_SHOW_MS;
      wasCovered = false;
      break;

    case ST_STAGE_DIAL: {
      hw_laser(false);
      // 정답이 시작 위치와 너무 가까우면 재미없으니 6칸 이상 떨어진 곳으로 고른다
      uint8_t now = currentNotch();
      do {
        dialAnswer = random(DIAL_NOTCHES);
      } while (distance(dialAnswer, now) < 6);
      lastNotch = 255;
      dialHolding = false;
      humStart = hw_humX10();
      humStartSet = hw_dhtValid();
      break;
    }

    case ST_STAGE_HOLD:
      holdTarget = random(HOLD_MIN_MM, HOLD_MAX_MM + 1);
      holding = false;
      break;

    case ST_VAULT_OPEN:
      clearSkills();
      hw_servoDeg(SERVO_OPEN_DEG);         // 걸쇠 풀기
      hw_motor(MOTOR_SPIN_PWM);            // 보물 턴테이블 돌리기
      hw_statusLed(false);
      playSong(SND_VAULT, LEN(SND_VAULT));
      break;

    case ST_CAUGHT:
      clearSkills();
      song = nullptr;                       // 사이렌을 울려야 하니 재생 중인 소리는 끊음
      hw_laser(false);
      hw_relay(true);                      // 경광등 켜기
      hw_statusLed(false);
      break;
  }

  uint8_t d[2] = { (uint8_t)state, cause };
  proto_queueEvent(EVT_STATE, d, 2);
}

// 경고 1번. 한도에 닿으면 검거, 한 번 남았으면 다른 효과음.
static void giveStrike(uint8_t reason) {
  strikes++;
  uint8_t d[2] = { reason, strikes };
  proto_queueEvent(EVT_STRIKE, d, 2);

  if (strikes >= cfgMaxStrikes) {
    changeState(ST_CAUGHT, CAUSE_AUTO);
    return;
  }

  bool lastChance = (strikes == cfgMaxStrikes - 1);
  if (lastChance) {
    flashEndMs = millis() + 900;
    playSong(SND_LAST_CHANCE, LEN(SND_LAST_CHANCE));
  } else {
    flashEndMs = millis() + 400;
    playSong(SND_STRIKE, LEN(SND_STRIKE));
  }
}

static void clearStage(uint8_t stageNo, GameState next) {
  proto_queueEvent(EVT_STAGE, &stageNo, 1);
  playSong(SND_STAGE_CLEAR, LEN(SND_STAGE_CLEAR));
  changeState(next, CAUSE_AUTO);
}

// 광신호 비밀번호를 다시 보여 주고 처음 자리부터 입력하게 함
static void restartCodeInput() {
  codePos = 0;
  coverCount = 0;
  codeShowEndMs = millis() + LIGHT_SHOW_MS;
}

// === 보정: 시연 장소의 밝기에 맞춰 "가렸다"의 기준을 정한다 ===

//   0~0.4초 LED 끔 → 주변광,  0.4~0.8초 LED 켬 → LED광,  기준 = 둘 사이 50%
// GL5528 응답이 수십 ms라 바로 재지 않고 0.4초씩 기다림.
static void runCalibrate() {
  static bool ambientMeasured = false;
  uint32_t t = millis() - stateStartMs;

  if (t < CALIB_PHASE_MS) {
    ambientMeasured = false;
    return;
  }
  if (!ambientMeasured) {
    ldrAmbient = hw_ldrNow();
    hw_laser(true);
    ambientMeasured = true;
    return;
  }
  if (t < CALIB_PHASE_MS * 2) return;

  ldrLit = hw_ldrNow();
  if (ldrLit > ldrAmbient) {
    ldrThreshold = ldrAmbient + (uint32_t)(ldrLit - ldrAmbient) * cfgLightMargin / 100;
  } else {
    ldrThreshold = ldrAmbient;      // LED가 안 비치는 경우 (배선 확인 필요)
  }

  // 측정값을 PC에 알려 줌 → 대시보드에서 "조명이 너무 밝음" 같은 경고에 사용
  uint8_t d[4] = { (uint8_t)(ldrAmbient >> 8), (uint8_t)ldrAmbient,
                   (uint8_t)(ldrLit >> 8),     (uint8_t)ldrLit };
  proto_queueEvent(EVT_CALIB, d, 4);

  gameStartMs = millis();
  changeState(ST_STAGE_LIGHT, CAUSE_AUTO);
}

// === 1단계: 광신호 해킹 ===

static void runLight(uint8_t buttons) {
  bool covered = isCovered();
  bool showing = isBefore(codeShowEndMs);   // 비밀번호를 보여 주는 중에는 입력을 받지 않음

  // 방금 가리기 시작했으면 시각을 기록
  if (covered && !wasCovered) {
    coverStartMs = millis();
    coverCounted = false;
    coverResetDone = false;
  }

  if (covered && !showing) {
    uint32_t coveredFor = millis() - coverStartMs;

    // 잠깐 스친 건 무시하고, 0.06초 이상 가렸을 때 1번으로 센다
    if (!coverCounted && coveredFor >= LIGHT_MIN_BLOCK_MS) {
      coverCounted = true;
      if (coverCount < LIGHT_MAX_COUNT) {
        coverCount++;
        if (!isBefore(darkEndMs)) hw_beep(1000, 25);   // 암흑 중에는 소리 없이 세야 함
      }
    }

    // 2초 넘게 계속 가리고 있으면 "잘못 셌다"는 뜻으로 보고 지금 자리를 0으로
    if (!coverResetDone && coveredFor >= LIGHT_RESET_MS) {
      coverResetDone = true;
      coverCount = 0;
      hw_beep(400, 200);
    }
  }
  wasCovered = covered;

  // SW2를 누르면 지금 자리를 확정
  bool confirm = (buttons & SW_CONFIRM) && !showing && coverCount > 0;
  if (!confirm) return;

  if (coverCount == code[codePos]) {
    codePos++;
    coverCount = 0;
    if (codePos == LIGHT_DIGITS) {
      clearStage(1, ST_STAGE_DIAL);
      return;
    }
    playSong(SND_DIGIT_OK, LEN(SND_DIGIT_OK));
  } else {
    giveStrike(REASON_LIGHT);           // 틀리면 경고 받고 처음부터 다시
    if (state == ST_STAGE_LIGHT) restartCodeInput();
  }
}

// === 2단계: 금고 다이얼 ===

static void runDial() {
  uint8_t notch = currentNotch();
  uint8_t gap = distance(notch, dialAnswer);   // 정답과 몇 칸 떨어졌는지

  // 칸이 바뀔 때마다 "틱". 정답에 가까울수록 높은 소리.
  if (notch != lastNotch) {
    if (lastNotch != 255 && !isBefore(darkEndMs)) {
      uint16_t freq;
      if (gap == 0)      freq = 2000;
      else if (gap <= 2) freq = 1400;
      else if (gap <= 5) freq = 900;
      else               freq = 500;
      hw_beep(freq, 15);
    }
    lastNotch = notch;
    dialHolding = false;              // 움직였으니 유지 시간은 처음부터
  }

  // 정답 범위 안에서 1.5초 버티면 통과
  if (gap <= cfgDialTol) {
    if (!dialHolding) {
      dialHolding = true;
      dialHoldStartMs = millis();
    } else if (millis() - dialHoldStartMs >= DIAL_HOLD_MS) {
      clearStage(2, ST_STAGE_HOLD);
      return;
    }
  } else {
    dialHolding = false;
  }

  // 입김 힌트: 습도가 시작할 때보다 4%p 넘게 오르면 정답 위치를 3초 보여 줌 (한 판에 한 번)
  if (!hw_dhtValid()) return;
  if (!humStartSet) {                 // 2단계 시작할 때 아직 값이 없었으면 지금 기준을 잡음
    humStart = hw_humX10();
    humStartSet = true;
  }
  int16_t rise = hw_humX10() - humStart;
  if (!hintUsed && rise >= BREATH_DELTA_X10) {
    hintUsed = true;
    hintEndMs = millis() + HINT_SHOW_MS;
    uint8_t d[2] = { (uint8_t)(rise >> 8), (uint8_t)rise };
    proto_queueEvent(EVT_HINT, d, 2);
    hw_beep(2400, 80);
  }
}

// === 3단계: 손 높이 유지 ===

static void runHold() {
  uint16_t d = hw_distMm();
  bool inRange = (d != 0) && distance(d, holdTarget) <= cfgHoldTolMm;

  if (!inRange) {
    holding = false;                  // 벗어나면 3초를 처음부터 다시
    return;
  }

  if (!holding) {
    holding = true;
    holdStartMs = millis();
    lastHoldBeepMs = 0;
  }

  // 0.5초마다 "삑", 버틸수록 음이 높아짐 (800 → 1000 → 1200 ...)
  uint32_t held = millis() - holdStartMs;
  if (millis() - lastHoldBeepMs >= 500) {
    lastHoldBeepMs = millis();
    hw_beep(800 + (held / 500) * 200, 40);
  }

  if (held >= HOLD_MS) clearStage(3, ST_VAULT_OPEN);
}

// === 순찰: 예고 0.7초 → 3초 감시. 감시 중에 움직이면 경고. ===

static void runPatrol(uint8_t buttons) {
  if (!patrolOn) return;

  // 예고가 끝나는 순간의 센서값을 기준으로 저장
  if (!patrolWatching) {
    if (isBefore(patrolWatchStartMs)) return;
    patrolWatching = true;
    patrolPotStart = hw_pot();
    patrolDistStart = hw_distMm();
  }

  if (!isBefore(patrolEndMs)) {       // 순찰 끝
    stopPatrol();
    return;
  }

  // 다이얼을 돌렸거나, 손 높이가 바뀌었거나, 빛을 가렸거나, SW2를 눌렀으면 적발
  uint16_t d = hw_distMm();
  bool movedDial  = distance(hw_pot(), patrolPotStart) > PATROL_POT_TOL;
  bool movedHand  = d != 0 && patrolDistStart != 0 && distance(d, patrolDistStart) > PATROL_DIST_TOL;
  bool coverLight = (state == ST_STAGE_LIGHT) && isCovered();
  bool pressedSW2 = buttons & SW_CONFIRM;

  if (movedDial || movedHand || coverLight || pressedSW2) {
    stopPatrol();
    giveStrike(REASON_PATROL);
  }
}

// === 결과 연출 ===

static void runVault() {
  if (millis() - stateStartMs >= VAULT_SPIN_MS) hw_motor(0);   // 턴테이블은 4초만
}

static uint16_t sirenHz = 0;   // 지금 내고 있는 사이렌 주파수 (0이면 꺼짐)

static void runCaught() {
  uint32_t t = millis() - stateStartMs;
  if (t >= SIREN_MS) {
    if (sirenHz != 0) { hw_silence(); sirenHz = 0; }
    return;
  }
  // 경찰차 사이렌: 1.2초 동안 650Hz → 1535Hz로 올라갔다 다시 내려옴.
  // 10ms마다 15Hz씩 바꾸고, 값이 바뀔 때만 레지스터를 건드린다.
  uint16_t step = (t / 10) % 120;                  // 0~119
  uint16_t up   = (step < 60) ? step : 119 - step;  // 0~59~0
  uint16_t hz   = 650 + up * 15;
  if (hz != sirenHz) { hw_tone(hz); sirenHz = hz; }
}

// === NeoPixel 링 그리기 (30ms마다) ===

// 유지 시간 카운트다운: 시간이 지날수록 링이 시계 방향으로 채워지고 맨 앞 칸이 밝게 빛남
static void drawCountdown(uint32_t elapsed, uint32_t total) {
  uint8_t filled = elapsed * NEOPIXEL_COUNT / total;
  if (filled >= NEOPIXEL_COUNT) filled = NEOPIXEL_COUNT - 1;
  for (uint8_t i = 0; i < filled; i++) hw_ringPixel(i, 0, 120, 0);
  hw_ringPixel(filled, 120, 255, 120);
}

// 1단계 화면
//   비밀번호 공개 중 : 자리마다 색을 달리해서 칸 수로 표시 (빨강, 초록, 파랑), 자리 사이는 한 칸 띄움
//   입력 중         : 끝낸 자리는 어둡게, 지금 자리는 가린 횟수만큼 흰색
static void drawLightStage() {
  const uint8_t COLORS[LIGHT_DIGITS][3] = { {255, 0, 0}, {0, 255, 0}, {0, 0, 255} };
  bool showing = isBefore(codeShowEndMs);
  uint8_t pos = 0;

  for (uint8_t i = 0; i < LIGHT_DIGITS; i++) {
    uint8_t r = COLORS[i][0], g = COLORS[i][1], b = COLORS[i][2];

    if (showing) {
      for (uint8_t k = 0; k < code[i]; k++) hw_ringPixel(pos + k, r, g, b);
    } else if (i < codePos) {
      for (uint8_t k = 0; k < code[i]; k++) hw_ringPixel(pos + k, r / 8, g / 8, b / 8);
    } else if (i == codePos) {
      for (uint8_t k = 0; k < coverCount; k++) hw_ringPixel(pos + k, 0, 0, 0, 180);
    }
    pos += code[i] + 1;
  }
}

static void drawRing() {
  uint32_t now = millis();
  uint32_t t = now - stateStartMs;
  hw_ringClear();

  // 게임 중에 우선해서 보여 줄 것: 경고 깜빡임 > 순찰 예고 > 순찰 중 > 암흑
  if (inStage()) {
    if (isBefore(flashEndMs)) {                    // 경고: 빨간 깜빡임
      if ((now / 150) % 2) hw_ringFill(150, 0, 0);
      hw_ringShow();
      return;
    }
    if (patrolWarning()) {                         // 순찰 예고: 주황 깜빡임
      if ((now / 100) % 2) hw_ringFill(120, 60, 0);
      hw_ringShow();
      return;
    }
    if (patrolWatching) {                          // 순찰 중: 빨간 점이 돎 → 움직이지 말 것
      uint8_t p = (now / 60) % NEOPIXEL_COUNT;
      hw_ringPixel(p, 255, 0, 0);
      hw_ringPixel(p + NEOPIXEL_COUNT - 1, 80, 0, 0);   // 바로 뒤 칸 (한 바퀴 돌아서)
      hw_ringPixel(p + NEOPIXEL_COUNT - 2, 20, 0, 0);
      hw_ringShow();
      return;
    }
    if (isBefore(darkEndMs)) {                     // 암흑: 링 꺼짐
      hw_ringShow();
      return;
    }
  }

  switch (state) {
    case ST_IDLE: {
      if (testRingOn) return;                      // 점검 중이면 정해 둔 색 그대로
      // 흰색이 2초 주기로 밝아졌다 어두워졌다 (숨쉬기)
      uint16_t phase = now % 2000;
      uint8_t level = (phase < 1000) ? phase / 16 : (2000 - phase) / 16;
      hw_ringFill(0, 0, 0, level);
      break;
    }

    case ST_CALIBRATE:                       // 흰 점 하나가 돎
      hw_ringPixel((t / 50) % NEOPIXEL_COUNT, 0, 0, 0, 120);
      break;

    case ST_STAGE_LIGHT:
      drawLightStage();
      break;

    case ST_STAGE_DIAL:
      if (dialHolding) {
        drawCountdown(now - dialHoldStartMs, DIAL_HOLD_MS);
      } else {
        // 다이얼 32칸을 링 칸 수에 맞춰 줄여서 표시
        if (isBefore(hintEndMs)) hw_ringPixel(dialAnswer * NEOPIXEL_COUNT / DIAL_NOTCHES, 0, 150, 0);   // 입김 힌트: 정답 위치 초록
        hw_ringPixel(currentNotch() * NEOPIXEL_COUNT / DIAL_NOTCHES, 120, 120, 0, 60);                  // 지금 다이얼 위치
      }
      break;

    case ST_STAGE_HOLD:
      if (holding) {
        drawCountdown(now - holdStartMs, HOLD_MS);
      } else {
        // 목표 높이에 가까울수록 노란 칸이 많아짐 (1cm 차이마다 한 칸씩 줄어듦)
        uint16_t d = hw_distMm();
        if (d == 0) break;
        uint16_t err = distance(d, holdTarget);
        uint8_t lit = (err >= NEOPIXEL_COUNT * 10U) ? 0 : NEOPIXEL_COUNT - err / 10;
        for (uint8_t i = 0; i < lit; i++) hw_ringPixel(i, 150, 80, 0);
      }
      break;

    case ST_VAULT_OPEN: {
      // 승리 연출 3막: ① 0.9초 흰 섬광 → ② 4초 무지개 회전 → ③ 금빛 별 세 개가 꼬리를 달고 회전
      if (t < 900) {
        if ((t / 150) % 2 == 0) hw_ringFill(255, 255, 255);
      } else if (t < 4900) {
        const uint8_t RAINBOW[6][3] = { {255, 0, 0}, {255, 120, 0}, {255, 255, 0},
                                        {0, 255, 0}, {0, 0, 255},  {150, 0, 255} };
        for (uint8_t i = 0; i < NEOPIXEL_COUNT; i++) {
          uint8_t c = (i + now / 100) % 6;
          hw_ringPixel(i, RAINBOW[c][0], RAINBOW[c][1], RAINBOW[c][2]);
        }
      } else {
        uint8_t head = (now / 90) % NEOPIXEL_COUNT;
        for (uint8_t k = 0; k < 3; k++) {
          uint8_t p = head + k * NEOPIXEL_COUNT / 3;
          hw_ringPixel(p, 255, 170, 0);                       // 별
          hw_ringPixel(p + NEOPIXEL_COUNT - 1, 70, 40, 0);    // 꼬리
        }
      }
      break;
    }

    case ST_CAUGHT:                          // 빨간 점멸
      if ((t / 250) % 2) hw_ringFill(255, 0, 0);
      break;
  }
  hw_ringShow();
}

// === 밖에서 부르는 함수들 ===

void game_init() {
  randomSeed(analogRead(A5) ^ micros());   // 아무것도 안 꽂은 A5의 잡음으로 매번 다른 난수
  changeState(ST_IDLE, CAUSE_AUTO);
}

void game_update() {
  uint8_t buttons = hw_takeSwitches();

  // 버튼이 눌렸으면 PC에도 알림
  if (buttons & SW_START) {
    uint8_t n = 1;
    proto_queueEvent(EVT_SWITCH, &n, 1);
  }
  if (buttons & SW_CONFIRM) {
    uint8_t n = 2;
    proto_queueEvent(EVT_SWITCH, &n, 1);
  }

  // SW1: 대기 중이면 시작, 결과 화면이면 대기로
  if (buttons & SW_START) {
    if (state == ST_IDLE) game_start(CAUSE_SWITCH);
    else if (state == ST_VAULT_OPEN || state == ST_CAUGHT) game_reset(CAUSE_SWITCH);
    // 1단계 중이면 도둑의 힌트: 비밀번호를 한 번 더 보여 줌 (한 판에 한 번, 이미 보여 주는 중이면 무시)
    else if (state == ST_STAGE_LIGHT && !replayUsed && !isBefore(codeShowEndMs)) {
      replayUsed = true;
      codeShowEndMs = millis() + REPLAY_SHOW_MS;
      hw_beep(1800, 60);
    }
  }

  if (inStage()) {
    // 제한 시간이 지나면 검거
    if (millis() - gameStartMs >= (uint32_t)cfgTimeLimitS * 1000) {
      uint8_t d[2] = { REASON_TIMEOUT, strikes };
      proto_queueEvent(EVT_STRIKE, d, 2);
      changeState(ST_CAUGHT, CAUSE_AUTO);
    } else {
      runPatrol(buttons);
      // 순찰 예고·순찰 중에는 단계 진행을 멈춘다 (도둑은 얼어 있어야 함)
      if (inStage() && !patrolOn) {
        if (state == ST_STAGE_LIGHT)     runLight(buttons);
        else if (state == ST_STAGE_DIAL) runDial();
        else if (state == ST_STAGE_HOLD) runHold();
      }
    }
  } else if (state == ST_CALIBRATE) {
    runCalibrate();
  } else if (state == ST_VAULT_OPEN) {
    runVault();
  } else if (state == ST_CAUGHT) {
    runCaught();
  }

  updateSong();
  if (hw_ringDue()) drawRing();
}

uint8_t game_start(uint8_t cause) {
  if (state != ST_IDLE) return ERR_BAD_STATE;
  // 점검 명령으로 켜 둔 출력이 있을 수 있으니 정리하고 시작
  hw_relay(false);
  hw_motor(0);
  hw_servoDeg(SERVO_LOCK_DEG);
  hw_silence();
  changeState(ST_CALIBRATE, cause);
  return ERR_OK;
}

uint8_t game_reset(uint8_t cause) {
  changeState(ST_IDLE, cause);
  return ERR_OK;
}

// 순찰: 0.7초 예고 후 3초 감시
uint8_t game_skillPatrol() {
  if (!inStage()) return ERR_BAD_STATE;
  if (isBefore(patrolReadyMs)) return ERR_COOLDOWN;

  uint32_t now = millis();
  patrolOn = true;
  patrolWatching = false;
  patrolWatchStartMs = now + PATROL_WARN_MS;
  patrolEndMs = patrolWatchStartMs + PATROL_MS;
  patrolReadyMs = now + CD_PATROL_MS;
  hw_beep(1800, 120);
  return ERR_OK;
}

// 비번 변경: 1단계면 광신호 비밀번호를, 2단계면 다이얼 정답을 바꾼다
uint8_t game_skillRecode() {
  if (state != ST_STAGE_LIGHT && state != ST_STAGE_DIAL) return ERR_BAD_STATE;
  if (isBefore(recodeReadyMs)) return ERR_COOLDOWN;

  if (state == ST_STAGE_LIGHT) {
    for (uint8_t i = 0; i < LIGHT_DIGITS; i++) code[i] = random(1, LIGHT_MAX_DIGIT + 1);
    restartCodeInput();                // 새 비밀번호를 다시 보여 주고 처음부터
  } else {
    uint8_t now = currentNotch();
    do {
      dialAnswer = random(DIAL_NOTCHES);
    } while (distance(dialAnswer, now) < 6);
    dialHolding = false;
  }
  recodeReadyMs = millis() + CD_RECODE_MS;
  return ERR_OK;
}

// 암흑: 6초 동안 링 표시와 힌트 소리를 끔
uint8_t game_skillDark() {
  if (!inStage()) return ERR_BAD_STATE;
  if (isBefore(darkReadyMs)) return ERR_COOLDOWN;

  darkEndMs = millis() + DARK_MS;
  darkReadyMs = millis() + CD_DARK_MS;
  return ERR_OK;
}

// 설정 번호
//   0 제한 시간(30~300초)  1 경고 한도(1~9)  2 빛 판정 기준(10~90%)
//   3 손 높이 오차(5~50mm)  4 다이얼 오차(0~3칸)
uint8_t game_setConfig(uint8_t id, uint16_t v) {
  switch (id) {
    case 0:
      if (v < 30 || v > 300) return ERR_OUT_OF_RANGE;
      cfgTimeLimitS = v;
      break;
    case 1:
      if (v < 1 || v > 9) return ERR_OUT_OF_RANGE;
      cfgMaxStrikes = v;
      break;
    case 2:
      if (v < 10 || v > 90) return ERR_OUT_OF_RANGE;
      cfgLightMargin = v;
      break;
    case 3:
      if (v < 5 || v > 50) return ERR_OUT_OF_RANGE;
      cfgHoldTolMm = v;
      break;
    case 4:
      if (v > 3) return ERR_OUT_OF_RANGE;
      cfgDialTol = v;
      break;
    default:
      return ERR_OUT_OF_RANGE;
  }
  return ERR_OK;
}

// 출력 장치 하나씩 움직여 보기 (배선 확인용, 대기 상태에서만)
//   0 서보 각도(0~180)  1 모터 속도(0~255)  2 릴레이(0/1)
//   3 부저(0=끔, 25~250 → ×10Hz)  4 링 색(0~7)  5 광신호 LED(0/1)
uint8_t game_testOutput(uint8_t device, uint8_t v) {
  if (state != ST_IDLE) return ERR_BAD_STATE;

  switch (device) {
    case 0:
      if (v > 180) return ERR_OUT_OF_RANGE;
      hw_servoDeg(v);
      break;
    case 1:
      hw_motor(v);
      break;
    case 2:
      if (v > 1) return ERR_OUT_OF_RANGE;
      hw_relay(v == 1);
      break;
    case 3:
      if (v == 0) hw_silence();
      else if (v >= 25 && v <= 250) hw_tone(v * 10);
      else return ERR_OUT_OF_RANGE;
      break;
    case 4: {
      // 0 끔, 1 빨강, 2 초록, 3 파랑, 4 노랑, 5 청록, 6 자홍, 7 흰색
      const uint8_t C[8][4] = { {0, 0, 0, 0},   {255, 0, 0, 0},   {0, 255, 0, 0}, {0, 0, 255, 0},
                                {255, 255, 0, 0}, {0, 255, 255, 0}, {255, 0, 255, 0}, {0, 0, 0, 255} };
      if (v > 7) return ERR_OUT_OF_RANGE;
      hw_ringFill(C[v][0], C[v][1], C[v][2], C[v][3]);
      hw_ringShow();
      testRingOn = (v != 0);
      break;
    }
    case 5:
      if (v > 1) return ERR_OUT_OF_RANGE;
      hw_laser(v == 1);
      break;
    default:
      return ERR_OUT_OF_RANGE;
  }
  return ERR_OK;
}

// 대시보드가 "몇 번째 자리, 몇 번 가렸는지"를 보여 줄 수 있게 내보냄 (1단계가 아니면 0, 0)
void game_lightProgress(uint8_t* digit, uint8_t* count) {
  bool on = (state == ST_STAGE_LIGHT);
  *digit = on ? codePos : 0;
  *count = on ? coverCount : 0;
}

bool game_laserBlockedNow() {
  return state == ST_STAGE_LIGHT && isCovered();
}

// STATUS 패킷 8바이트
//   [0] 상태  [1] 단계(1~3, 게임 중이 아니면 0)  [2] 경고 수  [3] 경고 한도
//   [4][5] 남은 시간(초)  [6] 쿨타임 비트  [7] 진행 중 비트
void game_fillStatus(uint8_t out[8]) {
  uint8_t stage = 0;
  if (state == ST_STAGE_LIGHT) stage = 1;
  if (state == ST_STAGE_DIAL)  stage = 2;
  if (state == ST_STAGE_HOLD)  stage = 3;

  uint16_t left = 0;
  if (inStage()) {
    uint32_t passed = (millis() - gameStartMs) / 1000;
    if (passed < cfgTimeLimitS) left = cfgTimeLimitS - passed;
  }

  uint8_t cooldown = 0;                              // 1이면 아직 못 씀
  if (isBefore(patrolReadyMs)) cooldown |= 0x01;
  if (isBefore(recodeReadyMs)) cooldown |= 0x02;
  if (isBefore(darkReadyMs))   cooldown |= 0x04;

  uint8_t active = 0;
  if (patrolOn)              active |= 0x01;          // 순찰 중
  if (isBefore(darkEndMs))   active |= 0x02;          // 암흑 중
  if (hintUsed)              active |= 0x04;          // 입김 힌트 썼음
  if (replayUsed)            active |= 0x08;          // 비밀번호 다시 보기 썼음

  out[0] = state;
  out[1] = stage;
  out[2] = strikes;
  out[3] = cfgMaxStrikes;
  out[4] = left >> 8;
  out[5] = left & 0xFF;
  out[6] = cooldown;
  out[7] = active;
}

