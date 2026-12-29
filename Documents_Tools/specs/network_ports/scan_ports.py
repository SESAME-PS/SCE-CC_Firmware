#!/usr/bin/env python3
"""scan_ports.py [IP] [RATE] : T1 of the spec network_ports. Find the open TCP and UDP ports of ONE test board.

TCP: a connect to each port 1-65535, RATE connects each second (default 1500); a closed connection sends no data.
UDP: one datastream read request (type 1, register 0: it changes nothing) to each port 1-65535, and an
LLMNR question to 5355. Replies and ICMP "port unreachable" messages are recorded.
Read-only: no write, no control. The record goes into logs/. Only the test board is permitted.
The LLMNR question is sent only with LLMNR=1 in the environment.
CAUTION: on v0.2 it possibly restarts CM4 (finding F9). Do not use it until F9 is repaired.
"""
import asyncio, os, socket, struct, sys, time

BOARD = "10.1.22.208"
IP = sys.argv[1] if len(sys.argv) > 1 else BOARD
RATE = int(sys.argv[2]) if len(sys.argv) > 2 else 1500
if IP != os.environ.get("DS_BOARD_IP", BOARD):
    sys.exit("scan only the test board (DS_BOARD_IP)")
os.makedirs("logs", exist_ok=True)
F = open(time.strftime("logs/T1_scan_%Y%m%d_%H%M%S.txt"), "w")
def out(t):
    print(t, flush=True); F.write(t + "\n"); F.flush()

async def tcp_one(port, wait, res):
    try:
        _, w = await asyncio.wait_for(asyncio.open_connection(IP, port), wait)
        res[port] = "open"; w.close()
    except ConnectionRefusedError: res[port] = "refused"
    except (asyncio.TimeoutError, OSError) as e: res[port] = "no answer" if isinstance(e, asyncio.TimeoutError) else "host unreachable"

async def tcp_scan(ports, wait, rate):
    res, tasks, t0 = {}, [], time.monotonic()
    for k, p in enumerate(ports):
        tasks.append(asyncio.create_task(tcp_one(p, wait, res)))
        d = t0 + k / rate - time.monotonic()
        if d > 0: await asyncio.sleep(d)
    await asyncio.gather(*tasks)
    return res

def count(res):
    c = {}
    for v in res.values(): c[v] = c.get(v, 0) + 1
    return c

def tcp():
    t = time.monotonic()
    res = asyncio.run(tcp_scan(range(1, 65536), 1.5, RATE))
    out(f"TCP pass 1 ({time.monotonic()-t:.0f} s): {count(res)}")
    for n in (2, 3):
        again = [p for p, v in res.items() if v not in ("open", "refused")]
        if not again: break
        res.update(asyncio.run(tcp_scan(again, 3, 300)))
        out(f"TCP pass {n}, {len(again)} ports again: {count(res)}")
    out(f"TCP open: {sorted(p for p, v in res.items() if v == 'open')}")
    left = sorted(p for p, v in res.items() if v not in ("open", "refused"))
    out(f"TCP no clear answer: {len(left)} {left[:20]}")

def udp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("", 0)); s.setblocking(False)
    s.setsockopt(socket.IPPROTO_IP, 11, 1)                 # IP_RECVERR: ICMP errors into the error queue
    req, replies, icmp = struct.pack("<HHI", 1, 0, 0), {}, set()
    def poll():
        while True:
            try:
                d, a = s.recvfrom(2048); replies.setdefault(a, d[:16].hex())
            except BlockingIOError: break
            except OSError: continue
        while True:
            try: _, _, _, a = s.recvmsg(64, 512, socket.MSG_ERRQUEUE); icmp.add(a)
            except OSError: break
    t0 = time.monotonic()
    for k, p in enumerate(range(1, 65536)):
        while time.monotonic() < t0 + k / RATE: poll(); time.sleep(0.0003)
        for _ in range(3):
            try: s.sendto(req, (IP, p)); break
            except OSError: poll()
    e = time.monotonic() + 1.5
    while time.monotonic() < e: poll(); time.sleep(0.01)
    out(f"UDP ({time.monotonic()-t0:.0f} s): replies {replies}")
    out(f"UDP ICMP errors: {len(icmp)} (0 = the board gives no answer for a closed port)")
    if os.environ.get("LLMNR") != "1": out("LLMNR question: not sent"); return
    name = b"SCE2-CC"
    q = struct.pack(">6H", 0x1234, 0, 1, 0, 0, 0) + bytes([len(name)]) + name + b"\0" + struct.pack(">2H", 1, 1)
    s2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s2.settimeout(1); s2.bind(("10.1.22.101", 0))
    for dst in ((IP, 5355), ("224.0.0.252", 5355)):
        s2.sendto(q, dst)
        try:
            while True:
                d, a = s2.recvfrom(512)
                if a[0] == IP: out(f"LLMNR question to {dst[0]}: reply from the board, {len(d)} bytes, address {'.'.join(map(str, d[-4:]))}"); break
        except TimeoutError: out(f"LLMNR question to {dst[0]}: no reply")

out(f"# scan_ports.py {IP}, {RATE} ports/s, {time.strftime('%Y-%m-%d %H:%M:%S')}")
udp(); tcp()
