# 코드 체계도

## 1. 파일 · 함수 구성

```
src/main.cpp        setup(), loop()                         진입점, 실행 순서만 담당
src/hw.cpp          hw_init/hw_update, 센서 읽기, 출력 함수   하드웨어 계층 (핀·레지스터는 여기서만 다룸)
                    ISR: onStartPressed(INT0), onConfirmPressed(INT1), TIMER2_COMPA_vect
src/game.cpp        game_init/update, game_start/reset,      게임 상태 머신
                    game_skillPatrol/skillRecode/skillDark,
                    game_setConfig, game_testOutput, game_fillStatus
                    (내부) changeState, giveStrike, runCalibrate, runLight, runDial, runHold,
                    runPatrol, drawRing, playSong/updateSong
src/protocol.cpp    proto_poll, runCommand, proto_sendPacket,  UART 패킷 수신·해석·응답·이벤트 큐
                    proto_queueEvent, proto_flushEvents, proto_streamTick
include/config.h    핀 번호, 통신 설정, 센서 주기, 게임 기본값 (배선·난이도는 이 파일만 고침)
include/hw.h        hw_ 접두사 함수: 센서 읽기·출력 함수 선언, 버튼 비트(SW_START, SW_CONFIRM)
include/protocol.h  proto_ 접두사 함수, 패킷 구조, CMD·응답·이벤트 코드, NAK 오류 코드
include/game.h      game_ 접두사 함수, 상태·원인·경고 사유 코드, 게임 진행·스킬 함수 선언
```

**이름 규칙**: 함수 이름 앞에 모듈 접두사(`hw_`, `proto_`, `game_`)를 붙여 어느 파일의 함수인지 바로 알 수 있게 했다. 파일 안에서만 쓰는 함수와 변수는 `static`으로 숨겼다.

**계층 구조**: `protocol` → `game` → `hw` 방향으로만 호출한다. 게임 로직은 핀 번호를 모르고 `hw_`로 시작하는 함수만 쓰므로, 배선이 바뀌어도 `config.h`만 고치면 된다.

## 2. ISR과 loop()의 관계

```
 [인터럽트 영역]                          [loop() 영역, 반복]
 INT0  (SW1 하강 에지) ─┐                 ① proto_poll()         수신 바이트 → 패킷 → 명령 실행 → ACK/NAK 즉시 송신
 INT1  (SW2 하강 에지) ─┼─▶ swFlags  ──▶  ② hw_update()          ADC 20ms, 초음파 60ms, DHT22 2s 주기 샘플링
       채터링 제거 후 플래그만 세움       ③ game_update()        hw_takeSwitches()로 플래그 회수 → 상태별 처리 → 링 그리기
                                          ④ proto_flushEvents() 게임이 쌓은 이벤트 송신 (항상 응답 뒤)
 TIMER2_COMPA_vect ──▶ 부저 핀(PD4) 토글  ⑤ proto_streamTick()   센서 스트림 주기 송신
       (game.cpp가 hw_tone()으로 주파수만 설정)
 USART RX (Arduino 코어) ──▶ 수신 버퍼 ──▶ ①에서 읽음
```

- ISR은 **짧게**: 플래그를 세우거나 핀을 토글하는 일만 하고, 판단은 loop에서 한다.
- `swFlags`는 ISR과 공유하므로 `volatile`이고, 읽고 지울 때 `noInterrupts()`로 보호한다.
- `delay()`를 쓰지 않는다. 모든 시간 판단은 `millis()` 비교로 하므로 게임 중에도 명령 수신이 멈추지 않는다.
- 버튼 ISR은 `millis()`로 직전 입력과 비교해 150ms 안의 입력을 무시하고 플래그만 세운다.
- 부저 주파수는 245Hz 미만이면 끄고(분주비 128에서 낼 수 있는 최저음 244Hz), OCR2A 계산값이 255를 넘으면 255로 제한한다.
- 초음파 `pulseIn`은 타임아웃 12ms로 제한해 물체가 없어도 loop가 오래 멈추지 않는다.

## 3. 상태 전이 (FSM)

| 현재 상태 | 조건 | 다음 상태 | 원인 코드 |
|---|---|---|---|
| 0 대기 | SW1 / GAME_START | 1 보정 | 도둑 조작 / 경비원 조작 |
| 1 보정 | 0.8초 경과 (주변광·LED광 측정 완료) | 2 광신호 | 자동 진행 |
| 2 광신호 | 비밀번호 3자리 모두 맞춤 | 3 다이얼 | 자동 진행 |
| 3 다이얼 | 정답 눈금에서 1.5초 유지 | 4 손 높이 | 자동 진행 |
| 4 손 높이 | 목표 높이에서 3초 유지 | 5 금고 열림 | 자동 진행 |
| 2·3·4 | 경고가 한도에 도달 / 제한 시간 초과 | 6 검거 | 자동 진행 |
| 5 · 6 | SW1 / GAME_RESET | 0 대기 | 도둑 조작 / 경비원 조작 |
| 아무 상태 | GAME_RESET | 0 대기 | 경비원 조작 |

SW1은 대기 상태에서는 시작, 결과 상태(5·6)에서는 초기화로만 동작하고, 보정·1~3단계 중에는 무시한다.

상태가 바뀔 때마다 `changeState()`가 진입 동작(출력 초기화, 비밀번호 생성 등)을 하고 `EVT_STATE`를 PC로 보낸다.

## 4. 강의 기법 사용 위치

| 기법 | 사용 위치 | 하는 일 |
|---|---|---|
| 외부 인터럽트 | `hw.cpp` `onStartPressed`, `onConfirmPressed` (INT0/INT1) | 스위치 입력, ISR 안에서 채터링 제거 |
| 타이머 (레지스터 직접) | `hw.cpp` `hw_tone`, `ISR(TIMER2_COMPA_vect)` | Timer2 CTC 모드, 분주비 128, `OCR2A = F_CPU/(2·128·f) − 1`로 부저 주파수 생성 |
| 타이머 (라이브러리) | Servo (Timer1), `millis()` (Timer0) | 서보 50Hz PWM, 비차단 시간 판단 |
| PWM | `hw_motor` (`analogWrite` D5, Timer0) | TB6612 모터 속도 |
| ADC | `hw_update` A0, A1 | 다이얼(가변저항), 광신호(조도센서 전압 분배) |
| UART | `protocol.cpp` | 19200 8E1, LEN 기반 수신 상태 머신, XOR 체크섬 |

**타이머 충돌 정리**: Timer0 = millis·모터 PWM(D5), Timer1 = 서보(D9, D10 PWM 사용 불가), Timer2 = 부저(D3, D11 PWM 사용 불가). 그래서 모터는 D5, 부저는 D4에 연결했다.

## 5. 설계상 고려한 점

- **보율 19200**: NeoPixel `show()`가 약 0.6ms 인터럽트를 끄는 동안에도 UART 수신 버퍼(2바이트 + 시프트 레지스터)가 넘치지 않는 속도.
- **이벤트 큐**: 명령 처리 중 생긴 이벤트를 바로 보내지 않고 큐에 넣었다가 응답 뒤에 보내, "응답 먼저, 이벤트 나중" 순서를 보장.
- **광센서 자동 보정**: 고정 임계값 대신 매 판 주변광과 LED광의 중간값을 기준으로 사용.
- **광신호 입력 방식**: 타이밍이 아니라 횟수 + 확정 버튼 방식이라 사람마다 속도가 달라도 오판정이 없음. 2초 이상 가리면 그 자리 초기화(되돌리기).
- **쿨타임**: 경비원이 스킬을 연타하면 도둑이 진행할 수 없으므로 밸런스 장치로 둠.
- **LEN 기반 수신과 NAK 오류 응답**: DATA 안에 0x03이 있어도 패킷 끝을 잘못 판단하지 않고, 잘못된 패킷은 실행하지 않고 오류 코드로 이유를 알려 준다. (중간고사 형식 오류·범위 밖 항목에서 부족했던 부분을 보완)
