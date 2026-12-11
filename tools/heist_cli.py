"""
TREASURE 328 점검용 명령줄 도구 (대시보드 완성 전 배선·프로토콜 확인용)

설치:  pip install pyserial
실행:  python tools/heist_cli.py COM4        (macOS: /dev/cu.usbmodem…)

입력 예)
  ping                 PING
  status               GET_STATUS
  start / reset        게임 시작 / 초기화
  patrol / recode      경비원 스킬: 순찰 / 비밀번호 변경
  dark (또는 jam)      경비원 스킬: 암흑
  cfg 0 60             SET_CONFIG id=0(제한시간) 값=60
  stream 1 20          센서 스트림 켜기, 200ms 간격
  test 0 45            TEST_OUTPUT 서보 45도
  raw 02 01 00 01 03   바이트를 그대로 전송 (오류 패킷 실험용)
  q                    종료
"""
import sys
import threading
import serial

STX, ETX = 0x02, 0x03

CMDS = {"ping": 0x01, "status": 0x02, "start": 0x10, "reset": 0x11,
        "patrol": 0x20, "recode": 0x21, "dark": 0x22, "jam": 0x22}  # jam: 예전 이름 (암흑)
NAMES = {0x80: "ACK", 0x81: "NAK", 0x90: "EVT_SWITCH", 0x91: "EVT_STATE", 0x92: "EVT_STRIKE",
         0x93: "EVT_STAGE", 0x94: "EVT_HINT", 0x95: "EVT_CALIB", 0xA0: "SENSOR", 0xB0: "STATUS"}
STATES = ["대기", "보정", "1단계 광신호", "2단계 다이얼", "3단계 손높이", "금고 열림", "검거"]
CAUSES = {0: "경비원 조작", 1: "도둑 조작", 2: "자동 진행"}
STRIKE_REASONS = {1: "광신호 오입력", 2: "순찰 적발", 3: "시간 초과"}
SWITCHES = {1: "SW1 시작/리셋", 2: "SW2 자리 확정"}
COOLDOWN_BITS = ["순찰", "비번변경", "암흑"]                 # bit0~2, 1 = 대기중
ACTIVE_BITS = ["순찰 중", "암흑 중", "입김 힌트 사용함"]     # bit0~2
ERRS = {1: "ETX 오류", 2: "LEN 초과", 3: "미정의 CMD", 4: "LEN 불일치", 5: "범위 밖",
        6: "체크섬 오류", 7: "상태 오류", 8: "쿨타임", 9: "타임아웃"}

max_strikes = 3  # 경고 한도: 마지막으로 받은 STATUS 값을 기억 (받기 전엔 기본값 3)


def make_packet(cmd, data=b""):
    chk = cmd ^ len(data)
    for b in data:
        chk ^= b
    return bytes([STX, cmd, len(data)]) + bytes(data) + bytes([chk, ETX])


def u16(d, i):
    return (d[i] << 8) | d[i + 1]


def s16(d, i):
    v = u16(d, i)
    return v - 0x10000 if v & 0x8000 else v


def state_name(s):
    return STATES[s] if s < len(STATES) else f"알 수 없음({s})"


def describe(cmd, d):
    global max_strikes
    name = NAMES.get(cmd, f"0x{cmd:02X}")
    if cmd == 0x81:
        return f"{name} cmd=0x{d[0]:02X} {ERRS.get(d[1], d[1])}"
    if cmd == 0x90:
        return SWITCHES.get(d[0], f"스위치 {d[0]}")
    if cmd == 0x91:
        return f"상태 변경 → {state_name(d[0])} ({CAUSES.get(d[1], f'원인 {d[1]}')})"
    if cmd == 0x92:
        return f"경고 {d[1]}/{max_strikes} ({STRIKE_REASONS.get(d[0], f'사유 {d[0]}')})"
    if cmd == 0x93:
        return f"{d[0]}단계 통과!"
    if cmd == 0x94:
        return f"입김 힌트 사용 (습도 {s16(d, 0) / 10:+.1f}%)"
    if cmd == 0x95:
        return f"광센서 보정: 주변광 {u16(d, 0)} / LED광 {u16(d, 2)}"
    if cmd == 0xB0:
        max_strikes = d[3]
        cds = ", ".join(f"{n} {'대기중' if d[6] >> i & 1 else '가능'}"
                        for i, n in enumerate(COOLDOWN_BITS))
        active = ", ".join(n for i, n in enumerate(ACTIVE_BITS) if d[7] >> i & 1) or "없음"
        return (f"상태={state_name(d[0])} · 경고 {d[2]}/{d[3]} · 남은 시간 {u16(d, 4)}초 · "
                f"경비원 쿨타임: {cds} · 진행중: {active}")
    if cmd == 0xA0:
        return (f"{name} 다이얼={u16(d,0)} 조도={u16(d,2)} 거리={u16(d,4)}mm "
                f"온도={s16(d,6)/10}℃ 습도={s16(d,8)/10}% 레이저차단={d[10]}")
    return f"{name} {' '.join(f'{b:02X}' for b in d)}"


def reader(ser):
    """LEN 기반 수신: STX → CMD → LEN → DATA×LEN → CHK → ETX"""
    while True:
        b = ser.read(1)
        if not b or b[0] != STX:
            continue
        head = ser.read(2)
        if len(head) < 2:
            continue
        cmd, ln = head
        rest = ser.read(ln + 2)
        if len(rest) < ln + 2:
            continue
        data, chk, etx = rest[:ln], rest[ln], rest[ln + 1]
        calc = cmd ^ ln
        for x in data:
            calc ^= x
        ok = "" if (etx == ETX and chk == calc) else "  [수신 오류]"
        try:
            text = describe(cmd, data)
        except IndexError:  # DATA가 예상보다 짧아도 수신 스레드가 죽지 않게
            text = f"{NAMES.get(cmd, f'0x{cmd:02X}')} {' '.join(f'{b:02X}' for b in data)} [길이 이상]"
        print(f"\n  ← {text}{ok}\n> ", end="", flush=True)


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else input("포트 (예: COM5): ")
    ser = serial.Serial(port, 19200, bytesize=8, parity=serial.PARITY_EVEN, stopbits=1, timeout=0.2)
    threading.Thread(target=reader, args=(ser,), daemon=True).start()
    print(__doc__)
    while True:
        line = input("> ").strip().split()
        if not line:
            continue
        op = line[0].lower()
        if op == "q":
            break
        try:
            if op == "raw":
                pkt = bytes(int(x, 16) for x in line[1:])
            else:
                args = [int(a) for a in line[1:]]
                if op in CMDS:
                    pkt = make_packet(CMDS[op])
                elif op == "cfg":
                    pkt = make_packet(0x30, bytes([args[0], args[1] >> 8, args[1] & 0xFF]))
                elif op == "stream":
                    pkt = make_packet(0x31, bytes([args[0], args[1]]))
                elif op == "test":
                    pkt = make_packet(0x32, bytes([args[0], args[1]]))
                else:
                    print("알 수 없는 명령")
                    continue
        except (IndexError, ValueError):
            # 인자가 빠졌거나 숫자가 아니면 도구를 끄지 않고 안내만 한다
            print("  인자가 부족하거나 잘못됐어요. 예) cfg 0 60 / test 0 90 / stream 1 20")
            continue
        print("  → " + " ".join(f"{b:02X}" for b in pkt))
        ser.write(pkt)


if __name__ == "__main__":
    main()
