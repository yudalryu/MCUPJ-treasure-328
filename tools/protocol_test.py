"""
TREASURE 328 통신 신뢰성 검증 (실제 보드용)

설치:  pip install pyserial
실행:  python tools/protocol_test.py COM4

명세서(docs/PROTOCOL.md)에 적은 동작과 숫자를 실제 보드에 패킷을 보내 확인한다.
  1. 부팅 직후 STATUS를 스스로 보내는지
  2. 응답 시간 (명세: 100ms 이내)
  3. 명령을 쉬지 않고 연달아 보내도 빠짐없이 응답하는지
  4. 잘못된 패킷 9종에 명세서의 NAK 코드로 답하는지
  5. 오류 패킷을 받은 뒤에도 정상 명령을 처리하는지
  6. DATA 안에 STX(0x02), ETX(0x03)와 같은 값이 있어도 정상 처리하는지 (LEN 기반 수신)
  7. STX 앞의 잡음을 무시하는지
  8. 명령으로 생긴 이벤트가 응답(ACK) 뒤에 오는지
  9. 센서 스트림 주기 (명세: 200ms)

결과는 화면에 표로 나오고 docs/test_result.md에도 저장된다.
대시보드, 점검 도구, 시리얼 모니터는 닫고 실행한다 (포트를 같이 쓸 수 없음).
게임을 한 번 시작했다가 리셋하므로 부저와 링이 잠깐 동작한다.
"""
import datetime
import os
import queue
import statistics
import sys
import threading
import time

import serial

STX, ETX = 0x02, 0x03
RX_TIMEOUT_S = 0.05                       # 바이트 사이가 50ms 넘게 끊기면 버림 (펌웨어와 같음)

PING, GET_STATUS, GAME_START, GAME_RESET = 0x01, 0x02, 0x10, 0x11
SKILL_PATROL, SKILL_DARK = 0x20, 0x22
SET_CONFIG, SET_STREAM = 0x30, 0x31
ACK, NAK, EVT_STATE, SENSOR, STATUS = 0x80, 0x81, 0x91, 0xA0, 0xB0

ST_IDLE, ST_LIGHT = 0, 2


def make_packet(cmd, data=b""):
    chk = cmd ^ len(data)
    for b in data:
        chk ^= b
    return bytes([STX, cmd, len(data)]) + bytes(data) + bytes([chk, ETX])


# === 시리얼 연결과 패킷 수신 ===

class Link:
    """받은 패킷을 (받은 시각, CMD, DATA)로 큐에 쌓는다."""

    def __init__(self, port):
        self.ser = serial.Serial(port, 19200, bytesize=serial.EIGHTBITS,
                                 parity=serial.PARITY_EVEN, stopbits=serial.STOPBITS_ONE,
                                 timeout=0.01)
        self.q = queue.Queue()
        self.bad = 0                       # 체크섬·ETX가 틀린 채로 받은 패킷 수 (PC 쪽 수신 오류)
        self.running = True
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        step, cmd, length, data, chk, last = "STX", 0, 0, [], 0, 0.0
        while self.running:
            chunk = self.ser.read(64)
            for b in chunk:
                now = time.perf_counter()
                if step != "STX" and now - last > RX_TIMEOUT_S:
                    step = "STX"
                last = now
                if step == "STX":
                    if b == STX:
                        step = "CMD"
                elif step == "CMD":
                    cmd, chk, step = b, b, "LEN"
                elif step == "LEN":
                    length, data = b, []
                    chk ^= b
                    step = "CHK" if b == 0 else ("DATA" if b <= 16 else "STX")
                elif step == "DATA":
                    data.append(b)
                    chk ^= b
                    if len(data) == length:
                        step = "CHK"
                elif step == "CHK":
                    ok, step = (b == chk), "ETX"
                elif step == "ETX":
                    step = "STX"
                    if b == ETX and ok:
                        self.q.put((now, cmd, bytes(data)))
                    else:
                        self.bad += 1

    def send(self, raw):
        self.ser.write(bytes(raw))
        self.ser.flush()

    def cmd(self, c, data=b""):
        self.send(make_packet(c, data))

    def clear(self):
        while not self.q.empty():
            self.q.get_nowait()

    def wait(self, match, timeout=0.5):
        """match(cmd, data)가 참인 패킷을 기다린다. 그 전에 온 다른 패킷은 버린다."""
        end = time.perf_counter() + timeout
        while True:
            left = end - time.perf_counter()
            if left <= 0:
                return None
            try:
                t, c, d = self.q.get(timeout=left)
            except queue.Empty:
                return None
            if match(c, d):
                return t, c, d

    def collect(self, seconds):
        """정해진 시간 동안 받은 패킷을 순서대로 모두 돌려준다."""
        out, end = [], time.perf_counter() + seconds
        while True:
            left = end - time.perf_counter()
            if left <= 0:
                return out
            try:
                out.append(self.q.get(timeout=left))
            except queue.Empty:
                return out

    def close(self):
        self.running = False
        time.sleep(0.05)
        self.ser.close()


def is_ack(c_expected):
    return lambda c, d: c == ACK and d[0] == c_expected


def is_reply_to(c_expected):
    return lambda c, d: c in (ACK, NAK) and d[0] == c_expected


def is_nak():
    return lambda c, d: c == NAK


def is_state(st):
    return lambda c, d: c == EVT_STATE and d[0] == st


# === 시험 항목 ===

results = []        # (항목, 명세, 측정, 통과 여부)


def record(item, spec, measured, ok):
    results.append((item, spec, measured, ok))
    print(f"  {'통과' if ok else '실패'}  {item}: {measured}")


def test_boot(link):
    got = link.wait(lambda c, d: c == STATUS, timeout=4.0)
    if got:
        record("부팅 STATUS", "켜지면 STATUS 1회 자동 전송", f"수신 (상태 {got[2][0]})", True)
    else:
        record("부팅 STATUS", "켜지면 STATUS 1회 자동 전송", "4초 안에 받지 못함", False)
    time.sleep(0.3)
    link.clear()


def test_latency(link, n=50):
    rtts, lost = [], 0
    for _ in range(n):
        t0 = time.perf_counter()
        link.cmd(PING)
        got = link.wait(is_ack(PING), timeout=0.5)
        if got:
            rtts.append((got[0] - t0) * 1000)
        else:
            lost += 1
        time.sleep(0.02)
    if rtts:
        avg, worst = statistics.mean(rtts), max(rtts)
        record("응답 시간", "100ms 이내",
               f"평균 {avg:.1f}ms, 최대 {worst:.1f}ms ({n}회, 응답 없음 {lost})",
               worst < 100 and lost == 0)
    else:
        record("응답 시간", "100ms 이내", "응답 없음", False)


def test_burst(link, n=30):
    link.clear()
    link.send(make_packet(PING) * n)        # 쉬지 않고 한 번에
    pkts = link.collect(1.5)
    acks = sum(1 for _, c, d in pkts if c == ACK and d[0] == PING)
    record("연속 명령", f"PING {n}개를 쉬지 않고 보내면 ACK {n}개",
           f"ACK {acks}개", acks == n)


def test_errors(link):
    """잘못된 패킷 9종. 08은 게임 중이어야 하므로 test_game에서 확인한다."""
    cases = [
        ("체크섬 틀림", 0x06, bytes(make_packet(PING)[:3]) + bytes([0xFE, ETX])),
        ("ETX 틀림", 0x01, bytes(make_packet(PING)[:4]) + bytes([0x00])),
        ("LEN 17", 0x02, bytes([STX, PING, 17])),
        ("패킷 중간 끊김", 0x09, bytes([STX, SET_CONFIG, 3, 0x00])),
        ("없는 명령 0x7F", 0x03, make_packet(0x7F)),
        ("LEN 불일치 (PING + 1바이트)", 0x04, make_packet(PING, b"\x00")),
        ("범위 밖 (제한 시간 999초)", 0x05, make_packet(SET_CONFIG, bytes([0, 999 >> 8, 999 & 0xFF]))),
        ("상태 오류 (대기 중 순찰)", 0x07, make_packet(SKILL_PATROL)),
    ]
    passed = 0
    detail = []
    for name, expect, raw in cases:
        link.clear()
        link.send(raw)
        got = link.wait(is_nak(), timeout=0.6)
        err = got[2][1] if got else None
        ok = err == expect
        passed += ok
        detail.append(f"{name} → {'NAK %02X' % err if got else '응답 없음'}{'' if ok else ' (예상 %02X)' % expect}")
        time.sleep(0.08)
    for line in detail:
        print("        " + line)
    record("오류 패킷", "명세서의 NAK 코드로 응답 (01~07, 09)",
           f"{passed}/{len(cases)} 일치", passed == len(cases))

    # 오류를 받은 뒤에도 정상 명령을 처리하는지
    link.clear()
    link.cmd(PING)
    ok = link.wait(is_ack(PING)) is not None
    record("오류 뒤 복구", "오류 패킷 다음 PING에 ACK", "ACK 수신" if ok else "응답 없음", ok)


def test_len_based(link):
    # 258 = 0x0102 (STX와 같은 바이트), 259 = 0x0103 (ETX와 같은 바이트)
    oks = []
    for v in (258, 259):
        link.clear()
        link.cmd(SET_CONFIG, bytes([0, v >> 8, v & 0xFF]))
        got = link.wait(is_reply_to(SET_CONFIG))
        oks.append(bool(got) and got[1] == ACK)
    link.cmd(SET_CONFIG, bytes([0, 0, 120]))          # 제한 시간 120초로 되돌림
    link.wait(is_reply_to(SET_CONFIG))
    record("DATA에 02·03 포함", "제한 시간 258초(01 02), 259초(01 03) 설정에 ACK",
           f"258초 {'ACK' if oks[0] else '실패'}, 259초 {'ACK' if oks[1] else '실패'}", all(oks))


def test_noise(link):
    link.clear()
    link.send(bytes([0xFF, 0x55, 0x03, 0x00, 0xAA, 0x10]))   # STX(0x02)가 없는 잡음
    time.sleep(0.1)
    link.cmd(PING)
    pkts = link.collect(0.4)
    naks = [p for p in pkts if p[1] == NAK]
    acks = [p for p in pkts if p[1] == ACK and p[2][0] == PING]
    record("STX 앞 잡음", "잡음에는 응답 없음, 다음 PING에 ACK",
           f"잡음 응답 {len(naks)}개, PING ACK {len(acks)}개", not naks and len(acks) == 1)


def test_game(link):
    """GAME_START → ACK 다음 EVT_STATE 순서, 게임 중 쿨타임 NAK 08, 리셋."""
    link.clear()
    link.cmd(GAME_START)
    pkts = link.collect(0.4)
    kinds = [c for _, c, _ in pkts if c in (ACK, EVT_STATE)]
    ok_order = len(kinds) >= 2 and kinds[0] == ACK and kinds[1] == EVT_STATE
    record("응답 → 이벤트 순서", "GAME_START에 ACK가 EVT_STATE보다 먼저",
           " → ".join("ACK" if k == ACK else "EVT_STATE" for k in kinds[:2]) or "받지 못함", ok_order)

    if not link.wait(is_state(ST_LIGHT), timeout=4.0):
        record("쿨타임 (NAK 08)", "게임 중 암흑을 두 번 연속 보내면 두 번째에 NAK 08",
               "1단계가 시작되지 않아 확인 못 함", False)
    else:
        link.clear()
        link.cmd(SKILL_DARK)
        first = link.wait(is_reply_to(SKILL_DARK))
        link.cmd(SKILL_DARK)
        second = link.wait(is_reply_to(SKILL_DARK))
        ok = bool(first) and first[1] == ACK and bool(second) and second[1] == NAK and second[2][1] == 0x08
        desc = lambda p: "응답 없음" if not p else ("ACK" if p[1] == ACK else "NAK %02X" % p[2][1])
        record("쿨타임 (NAK 08)", "게임 중 암흑을 두 번 연속 보내면 두 번째에 NAK 08",
               f"첫 번째 {desc(first)}, 두 번째 {desc(second)}", ok)

    link.cmd(GAME_RESET)
    link.wait(is_state(ST_IDLE), timeout=1.0)
    time.sleep(0.3)


def test_stream(link, seconds=5.0):
    link.clear()
    link.cmd(SET_STREAM, bytes([1, 20]))        # 200ms
    link.wait(is_ack(SET_STREAM))
    pkts = [p for p in link.collect(seconds) if p[1] == SENSOR]
    link.cmd(SET_STREAM, bytes([0, 20]))
    link.wait(is_ack(SET_STREAM))
    if len(pkts) < 3:
        record("센서 스트림 주기", "200ms", f"SENSOR {len(pkts)}개만 받음", False)
        return
    gaps = [(b[0] - a[0]) * 1000 for a, b in zip(pkts, pkts[1:])]
    avg, sd = statistics.mean(gaps), statistics.pstdev(gaps)
    record("센서 스트림 주기", "200ms",
           f"평균 {avg:.1f}ms, 표준편차 {sd:.1f}ms ({len(pkts)}개)", abs(avg - 200) <= 10)


# === 실행 ===

def save_markdown(port):
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "test_result.md")
    now = datetime.datetime.now().strftime("%Y-%m-%d %H:%M")
    lines = [
        "# 통신 신뢰성 검증 결과",
        "",
        f"`tools/protocol_test.py`로 실제 보드({port}, 19200 8E1)에서 측정 · {now}",
        "",
        "| 항목 | 명세 | 측정 | 결과 |",
        "|---|---|---|---|",
    ]
    for item, spec, measured, ok in results:
        lines.append(f"| {item} | {spec} | {measured} | {'통과' if ok else '실패'} |")
    passed = sum(1 for r in results if r[3])
    lines += ["", f"**{passed}/{len(results)} 항목 통과**", ""]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    return os.path.normpath(path)


def main():
    if len(sys.argv) < 2:
        print("사용법: python tools/protocol_test.py COM4")
        sys.exit(1)
    port = sys.argv[1]
    print(f"{port}에 연결합니다. (UNO가 재부팅되는 데 2초 정도 걸려요)")
    link = Link(port)
    try:
        print("\n[1] 부팅");                   test_boot(link)
        print("[2] 응답 시간");                test_latency(link)
        print("[3] 연속 명령");                test_burst(link)
        print("[4] 오류 패킷");                test_errors(link)
        print("[5] LEN 기반 수신");            test_len_based(link)
        print("[6] 잡음");                     test_noise(link)
        print("[7] 게임 중 동작");             test_game(link)
        print("[8] 센서 스트림");              test_stream(link)
    finally:
        link.close()
    if link.bad:
        print(f"\n참고: PC가 깨진 패킷 {link.bad}개를 받았습니다.")
    path = save_markdown(port)
    passed = sum(1 for r in results if r[3])
    print(f"\n{passed}/{len(results)} 항목 통과. 결과를 저장했습니다: {path}")


if __name__ == "__main__":
    main()
