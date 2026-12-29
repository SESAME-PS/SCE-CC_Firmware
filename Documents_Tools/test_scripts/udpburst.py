#!/usr/bin/env python3
"""udpburst.py : UDP burst test on the datastream port 22011 (RX loss study).
For each burst size, send BURSTS bursts of read requests (one 8-byte record in
each packet, no gap), read the replies, and read the sys-stats loss counters
before and after. Then:
  - the same 96 requests with a gap between packets (option 2);
  - one packet with 96 records (option 1: does the protocol accept it?)."""
import os, re, socket, struct, subprocess, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

IP, PORT, BURSTS = os.environ.get("DS_BOARD_IP", "10.1.22.208"), board_ports.DS_UDP, 20
CON = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts", "con.py")
RX_RE = re.compile(r"Network RX: frames (\d+), lost (\d+) \(no buffer (\d+), queue (\d+), missed (\d+)\), RBU (\d+)")
FAIL_RE = re.compile(r"Network Buffer Failures:\s+(\d+)")
MIN_RE = re.compile(r"Minimum Free Network Buffers:\s+(\d+)")

def stats():
    """Read the RX counters from sys-stats (USB console)."""
    out = subprocess.run([sys.executable, CON, "sys-stats"], capture_output=True, text=True).stdout
    m = RX_RE.search(out)
    if not m:
        raise RuntimeError("no sys-stats answer:\n" + out)
    v = dict(zip(("frames", "lost", "nobuf", "queue", "missed", "rbu"), map(int, m.groups())))
    v["minbuf"] = int(MIN_RE.search(out).group(1))
    return v

def rec(a):
    """One read request record: command 1, register a."""
    return struct.pack("<HHI", 1, a, 0)

def read_replies(s):
    """Read replies until 200 ms pass with no data. Return (packets, bytes)."""
    n = b = 0
    while True:
        try:
            d = s.recv(2048); n += 1; b += len(d)
        except socket.timeout:
            return n, b

def run(label, send):
    """Run BURSTS bursts with the send function, and print one result line."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.2)
    before = stats(); sent = rep = byt = 0
    for _ in range(BURSTS):
        sent += send(s)
        n, b = read_replies(s); rep += n; byt += b
        time.sleep(0.3)
    after = stats(); s.close()
    d = {k: after[k] - before[k] for k in ("frames", "nobuf", "queue", "missed", "rbu")}
    print(f"{label:28s} sent/burst {sent / BURSTS:5.1f}  replies/burst {rep / BURSTS:5.1f}  "
          f"bytes/reply {byt / max(rep, 1):6.1f}  lost nobuf/burst {d['nobuf'] / BURSTS:5.1f}  "
          f"missed {d['missed']:4d}  rbu {d['rbu']:4d}  queue {d['queue']:3d}", flush=True)

def burst(n, gap_us=0):
    def send(s):
        for a in range(n):
            s.sendto(rec(a), (IP, PORT))
            if gap_us:
                t = time.perf_counter() + gap_us / 1e6
                while time.perf_counter() < t:
                    pass
        return n
    return send

def one_packet(n):
    def send(s):
        s.sendto(b"".join(rec(a) for a in range(n)), (IP, PORT)); return 1
    return send

if __name__ == "__main__":
    print(time.strftime("%Y-%m-%d %H:%M:%S"), f"udpburst: {BURSTS} bursts each, 0.3 s between bursts")
    for n in (8, 16, 24, 32, 48, 64, 96):
        run(f"burst {n}, no gap", burst(n))
    for g in (50, 100, 200, 500):
        run(f"burst 96, gap {g} us", burst(96, g))
    run("one packet, 96 records", one_packet(96))
    run("one packet, 8 records", one_packet(8))
