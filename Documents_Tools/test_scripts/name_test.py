#!/usr/bin/env python3
"""name_test.py [COUNT] [NAME] [--no-reply | --answers] : name questions (LLMNR, UDP 5355) to the board (misc_issues M35).

Sends COUNT questions (default 100) for NAME (default SCE2-CC) to the board address, and one more to
the multicast address 224.0.0.252, as a computer does for `ping SCE2-CC`. With --answers it sends
answers of other computers (a different NAME and address each time), which the board puts into its DNS cache: this is
the deepest path in the code. Then it reads the crash log and the free stack of the IP-task on the console (TCP port in board_ports.py).
PASS: each question has a correct answer (or none, for another NAME: --no-reply, and for --answers), no restart, no new crash record,
and at least 25 % of the stack free.
CAUTION: with a firmware before 0.3 the first answer can restart CM4. Keep the output OFF.
Environment: DS_BOARD_IP (10.1.22.208)."""
import os, re, socket, struct, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402
IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
args = [a for a in sys.argv[1:] if not a.startswith("--")]
COUNT, NAME = int(args[0]) if args else 100, (args[1] if len(args) > 1 else "SCE2-CC").encode()
ANSWERS = "--answers" in sys.argv
WANT = "--no-reply" not in sys.argv and not ANSWERS
STACK = int(re.search(r"define ipconfigIP_TASK_STACK_SIZE_WORDS\s*\(\s*(\d+)", open(os.path.join(os.path.dirname(
    os.path.abspath(__file__)), "../../CM4/application/header/FreeRTOSIPConfig.h")).read())[1])


def console(cmd, wait=1.5):
    for _ in range(20):                                 # the board needs some seconds after a restart
        try:
            with socket.create_connection((IP, board_ports.CONSOLE), 2) as s:
                s.settimeout(wait); time.sleep(0.2); s.sendall(cmd + b"\r\n"); d = b""
                try:
                    while True:
                        p = s.recv(4096)
                        if not p: break
                        d += p
                except socket.timeout: pass
                if d: return d.decode(errors="replace")
        except OSError: time.sleep(1)
    raise SystemExit(f"FAIL  no console on port {board_ports.CONSOLE}")


def state():
    stats, crash = console(b"task-stats"), console(b"FW:CRASH")
    n = re.search(r"crash log: (\d+) records", crash)
    ids = re.findall(r"^#(\d+) (.*)", crash, re.M)
    up = re.search(r"startup \[s\]:\s*([\d.]+)", stats) or re.search(r"startup \[s\]:\s*([\d.]+)", console(b"sys-stats"))
    return (int(n[1]) if n else 0, ids[-1:] and ids[-1], int(re.search(r"IP-task\s+\S+\s+\d+\s+(\d+)", stats)[1]),
            float(up[1]) if up else None, time.time())


def answer(k):
    name = b"PC%05d" % (k % 100000)
    q = bytes([len(name)]) + name + b"\0" + struct.pack(">2H", 1, 1)
    return struct.pack(">6H", k, 0x8000, 1, 1, 0, 0) + q + struct.pack(">3HIH4B", 0xC00C, 1, 1, 30, 4, 10, 99, k >> 8 & 255, k & 255)


def question(k):
    return struct.pack(">6H", k, 0, 1, 0, 0, 0) + bytes([len(NAME)]) + NAME + b"\0" + struct.pack(">2H", 1, 1)


def main():
    a = state(); print(f"before: {a[0]} crash records, IP-task {a[2]} words free, up {a[3]} s")
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.connect((IP, 9)); local = s.getsockname()[0]; s.close()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(local))   # the network of the board
    good = none = bad = 0
    for k in range(1, COUNT + 2):
        s.settimeout(0.5 if WANT else 0.02)
        s.sendto(answer(k) if ANSWERS else question(k), (IP if k <= COUNT else "224.0.0.252", board_ports.LLMNR))
        try:
            d, who = s.recvfrom(512)
            ok = d[:2] == struct.pack(">H", k) and d[2] & 0x80 and socket.inet_ntoa(d[-4:]) == IP and who[0] == IP
            good, bad = good + bool(ok), bad + (not ok)
        except socket.timeout:
            none += 1
            if WANT and none == 3: print(f"no answer to 3 questions, the last one is {k}: stop"); break
    time.sleep(3)
    b = state(); print(f"after:  {b[0]} crash records, IP-task {b[2]} words free, up {b[3]} s")
    if b[1] != a[1]: print("new record: #%s %s" % b[1])
    fails = []
    def check(ok, text): print(("PASS  " if ok else "FAIL  ") + text); fails.append(not ok)
    check(good == (COUNT + 1 if WANT else 0) and not bad, f"{k} {'answers of other computers' if ANSWERS else 'questions for ' + NAME.decode()}: {good} answers, {bad} bad, {none} with no answer")
    if a[3] and b[3]: check(b[3] > a[3], "no restart")
    check(b[1] == a[1], "no new crash record")
    check(b[2] * 4 >= STACK, f"IP-task: {b[2]} of {STACK} words free ({100 * b[2] // STACK} %)")
    print(f"{sum(fails)} failure(s)"); return 1 if any(fails) else 0


sys.exit(main())
