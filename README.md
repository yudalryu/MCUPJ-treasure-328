# TREASURE 328

### 훔치거나, 막거나

도둑은 금고를 털고, 경비원은 CCTV로 막는다: UART 양방향 대전 게임

![TREASURE 328 블록 다이어그램](docs/images/block_diagram.png)

## 세계관

박물관 지하 금고에 **TREASURE 328**이 잠들어 있다. 금고는 세 단계의 보안장치(광신호 잠금 → 금고 다이얼 → 동작감지 센서)로 지켜지고, 관제실의 경비원은 CCTV로 센서 신호를 지켜보고 있다.
도둑은 센서의 원리를 역이용해 세 단계를 차례로 풀어 나가고, 경비원은 순찰, 비밀번호 변경, **암흑**의 기술로 도둑을 방해한다.

- **도둑의 승리**: 세 단계를 모두 통과해 금고를 연다
- **경비원의 승리**: 경고가 한도에 차거나 제한 시간이 끝난다

금고 안에서 기다리는 TREASURE 328의 정체는… 금고를 연 사람만 알 수 있다.

## 왜 328인가요?

Arduino UNO 보드 가운데에 있는 검은 칩 **ATmega328P**에서 따왔다. 손톱만 한 컴퓨터(마이크로컨트롤러)로, 이 칩 하나가 아래 일을 모두 처리한다.

- **센서 읽기**: 빛, 다이얼 위치, 손 높이, 습도
- **게임 진행**: 비밀번호 판정, 경고 세기, 금고 열기
- **PC와 대화**: 경비원의 명령을 받고, 금고에서 일어난 일을 알려 줌

보물을 지키는 것도, 끝내 금고를 여는 것도 이 칩이다. 그래서 보물 번호를 칩 이름에서 따왔다.

> TREASURE 328은 가상의 보물이며 실제 문화재와는 관련이 없습니다.

## 게임 흐름

| 단계 | 도둑이 할 일 | 사용 부품 |
|---|---|---|
| 1. 광신호 해킹 | 링에 4초간 색깔별로 보이는 비밀번호(예: 빨2·초1·파3)를 기억 → LED와 조도센서 사이를 그 횟수만큼 가렸다 떼고 SW2로 한 자리씩 확정. 잘못 셌으면 2초 이상 가려서 그 자리 초기화. 틀린 채로 확정하면 경고 후 처음부터 | LED, 조도센서(ADC), 스위치(INT1), NeoPixel |
| 2. 금고 다이얼 | 가변저항을 돌려 정답 눈금 찾기. 정답에 가까울수록 틱 소리가 높아짐. 입김을 불면 정답 위치 힌트 1회 | 가변저항(ADC), 부저(Timer2 ISR), NeoPixel, DHT22 |
| 3. 동작감지 센서 | 링 노란 게이지가 가장 많이 차는 높이를 찾아 손을 3초 유지 (링이 로딩처럼 채워지는 카운트다운) | 초음파, NeoPixel |
| 성공 | 서보 걸쇠가 풀리고 턴테이블이 돌며 보물 공개 | 서보(Timer1 PWM), DC모터(Timer0 PWM) |
| 실패 | 경고 3회 또는 시간 초과 → 경광등 + 사이렌 (경고 효과음은 마지막 기회일 때 다르게 남) | 릴레이, 부저 |

경비원 스킬: **순찰**(0.7초 예고 후 3초간 움직이면 경고), **비밀번호 변경**(1단계 광신호 비밀번호 또는 2단계 다이얼 정답이 바뀜), **암흑**(6초간 링 표시와 힌트 소리 끔). 스킬마다 쿨타임이 있어 연타할 수 없다

## 핀 배치

그림: [회로도](docs/images/schematic.png) · [배선용 회로도](docs/images/circuit.png)

| 핀 | 연결 | 비고 |
|---|---|---|
| D0, D1 | USB UART | |
| D2 | SW1 시작/리셋 → GND | INT0, 내부 풀업 |
| D3 | SW2 자리 확정 버튼 → GND | INT1, 내부 풀업 |
| D4 | 수동 부저 (+) | Timer2 CTC ISR |
| D5 | TB6612 PWMA | Timer0 PWM |
| D6 | NeoPixel DIN | |
| D7, D8 | TB6612 AIN1, AIN2 | |
| D9 | SG90 신호 | Servo = Timer1 |
| D10, D11 | HC-SR04 Trig, Echo | |
| D12 | DHT22 DATA (10kΩ 풀업) | |
| D13 | 상태 LED (220Ω) | |
| A0 | 가변저항 가운데 핀 | ADC |
| A1 | LDR–10kΩ 분압 중간점 | ADC, 5V–LDR–A1–10kΩ–GND |
| A2 | 광신호 LED (220Ω) | 조도센서와 2~3cm 간격으로 마주 보게 |
| A3 | 릴레이 IN | 부하: 5V 어댑터 경광등 LED |

전원: 서보·모터(VM)·릴레이 부하·NeoPixel은 **5V 어댑터**, 센서는 UNO 5V. **두 GND는 반드시 연결.** TB6612 STBY → 5V, VCC → UNO 5V. 서보와 VM 전원에 470µF 커패시터.

## 빌드 / 업로드

1. VS Code + PlatformIO에서 이 폴더 열기
2. 하단 체크(Build) → 화살표(Upload). 라이브러리는 `platformio.ini`의 `lib_deps`로 자동 설치

## 배선 점검 (대시보드 없이)

```
pip install pyserial
python tools/heist_cli.py COM5
> ping              ← ACK가 오면 통신 정상
> stream 1 20       ← 센서값 0.2초마다 표시 (다이얼 돌리기, 손 올리기, LDR 가리기)
> test 0 0          ← 서보 0도 / test 0 90
> test 1 180        ← 모터 회전 / test 1 0 정지
> test 2 1          ← 릴레이 딸깍
> test 3 100        ← 부저 1000Hz / test 3 0 끔
> test 4 2          ← 링 초록
> test 5 1          ← 광신호 LED 켜기
> start             ← 게임 시작
```

## 문서

제출 안내의 항목 순서대로 정리했습니다.

### 1) 소스코드

| 항목 | 위치 |
|---|---|
| PlatformIO 프로젝트 | [`platformio.ini`](platformio.ini), [`src/`](src), [`include/`](include) |
| PC 프로그램 | [`tools/dashboard.html`](tools/dashboard.html) (경비원 대시보드, Chrome·Edge), [`tools/heist_cli.py`](tools/heist_cli.py) (점검용 명령줄 도구), [`tools/protocol_test.py`](tools/protocol_test.py) (통신 신뢰성 자동 검증) |
| 개발 과정 | 기능 단위로 나눈 커밋 기록, [AI 활용·검증 기록](docs/AI_LOG.md) |

### 2) 결과보고서 항목

| 보고서 항목 | 문서 | 포함 내용 |
|---|---|---|
| 기능 요약 | [프로젝트 개요](docs/REPORT_SUMMARY.md) | 프로젝트 목적(문제·목표), 주요 기능 목록, 요구사항 대응 |
| 블록 다이어그램 | [블록 다이어그램](docs/images/block_diagram.png) | 입력 → UNO → 출력·구동장치, PC 연결 구조 |
| 회로도 | [회로도](docs/images/schematic.png) · [배선용 회로도](docs/images/circuit.png) · [핀 배치](#핀-배치) | 전체 배선도, 사용 핀 번호표, 전원(USB·어댑터)과 GND 연결 |
| UART 프로토콜 명세서 | [UART 프로토콜 명세서](docs/PROTOCOL.md) | 통신 설정(19200bps, 8비트, 짝수 패리티, 스톱비트 1), 패킷 구조, 명령·응답 목록, 오류 처리 |
| 코드 체계도 | [코드 체계도](docs/ARCHITECTURE.md) | 파일·함수 구성, ISR과 loop()의 관계, 상태 전이(FSM), 강의 기법 사용 위치 |
| 사용 설명서 | [사용 설명서](docs/USER_GUIDE.md) | 준비물, 업로드 방법, PC 프로그램 실행, 조작 순서, 문제 해결 |

**제출한 결과보고서 PDF**: [결과보고서_202201665_TREASURE328.pdf](docs/결과보고서_202201665_TREASURE328.pdf) (31쪽, 작품 사진과 PC 프로그램 실행 화면 포함)

## 폴더 구성

```
include/config.h     핀, 통신, 게임 기본값
include/protocol.h   패킷 코드표
src/main.cpp         setup / loop
src/hw.cpp           센서·액추에이터·ISR (하드웨어 계층)
src/game.cpp         게임 상태 머신 (FSM)
src/protocol.cpp     패킷 수신 상태 머신, 응답·이벤트 송신
docs/                문서와 그림 (위 '문서' 참고)
tools/dashboard.html 경비원 대시보드 (Web Serial)
tools/heist_cli.py   점검용 명령줄 도구
tools/protocol_test.py 통신 신뢰성 자동 검증 (결과: docs/test_result.md)
```

## 참고 자료

- 마이크로컨트롤러응용 실습 강의자료 0~12차시
- Adafruit NeoPixel, Adafruit DHT sensor library, Arduino Servo 라이브러리
- ATmega328P 데이터시트 (Timer2 CTC 모드)
