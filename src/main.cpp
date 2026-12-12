// main.cpp
// 프로그램 시작점. 각 모듈을 초기화하고, loop()에서 순서대로 한 번씩 불러 준다.
//
//   protocol.cpp : PC와 패킷 주고받기
//   hw.cpp       : 센서 읽기, 출력 장치 제어, 인터럽트
//   game.cpp     : 게임 진행 (상태 머신)
//
// 인터럽트(버튼, 부저 타이머)는 표시만 남기고 바로 끝나고,
// 실제 판단은 전부 loop() 안에서 한다.
#include <Arduino.h>
#include "protocol.h"
#include "hw.h"
#include "game.h"

void setup() {
  proto_init();        // UART 19200bps, 8E1
  hw_init();           // 핀, 인터럽트, 서보, 링, 온습도 센서
  game_init();         // 대기 상태에서 시작
  proto_sendStatus();  // 켜지자마자 현재 상태를 PC에 한 번 알림
}

void loop() {
  proto_poll();        // 1. PC 명령을 받아 실행하고 바로 응답
  hw_update();         // 2. 센서를 정해진 주기마다 읽음
  game_update();       // 3. 버튼 처리 + 게임 진행
  proto_flushEvents(); // 4. 게임에서 생긴 이벤트를 PC로 (항상 응답보다 뒤)
  proto_streamTick();  // 5. 센서 스트림
}
