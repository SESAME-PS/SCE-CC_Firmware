#!/usr/bin/env python3
"""edgecases.py [N] : test T6, the edge cases of the reply batching (port 2009).
 split N : N times, send 96 read requests as one byte stream in pieces of random
           length (1-23 bytes) with short pauses, so the requests are cut at random
           positions across reads. Each reply must be correct and in sequence.
 syscmd  : one write of 50 reads, one system command (number 0xFFFF, not defined:
           the reply is an error, the device does nothing), then 45 reads. All 96
           replies must come in sequence. With batching, the replies before the
           system command go out first, so the write gives 2 reply segments.
The last line is "RESULT PASS" or "RESULT FAIL"."""
import os, random, socket, struct, sys, time
IP, PORT = os.environ.get("DS_BOARD_IP", "10.1.22.208"), 2009
REQ = lambda a: struct.pack("<HHI", 1, a % 96, 0)
SYS = struct.pack("<HHI", 0, 0xFFFF, 0)
OFS_DATA_SEGS_IN = 152

def segs(s):
    return struct.unpack_from("<I", s.getsockopt(socket.IPPROTO_TCP, socket.TCP_INFO, 256), OFS_DATA_SEGS_IN)[0]

def recvn(s, n):
    b = b""
    while len(b) < n:
        d = s.recv(n - len(b))
        if not d: raise IOError("closed")
        b += d
    return b

def conn():
    s = socket.create_connection((IP, PORT), timeout=5.0)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s

errors = 0
n = int(sys.argv[1]) if len(sys.argv) > 1 else 50
random.seed(1)

# split: requests cut at random byte positions.
s = conn(); bad_total = 0
for rep in range(n):
    data = b"".join(REQ(a) for a in range(96)); i = 0
    while i < len(data):
        j = min(len(data), i + random.randint(1, 23))
        s.sendall(data[i:j]); i = j
        time.sleep(random.choice([0, 0, 0.0005, 0.002]))
    buf = recvn(s, 8 * 96)
    bad = sum(1 for k in range(96) if struct.unpack_from("<hH", buf, 8 * k) != (1, k % 96))
    bad_total += bad
s.close(); errors += bad_total
print(f"split: {n} streams of 96 requests in random pieces, {bad_total} wrong replies")

# syscmd: a system command in the middle of a batch.
s = conn()
reqs = [REQ(a) for a in range(50)] + [SYS] + [REQ(a) for a in range(50, 95)]
n0 = segs(s); s.sendall(b"".join(reqs)); buf = recvn(s, 8 * 96); time.sleep(0.05)
nseg = segs(s) - n0; bad = 0
for k in range(96):
    st, addr = struct.unpack_from("<hH", buf, 8 * k)
    if k == 50:
        sys_status = st
        if st > 0: bad += 1          # the undefined command must give an error status
    elif (st, addr) != (1, k if k < 50 else k - 1): bad += 1
s.close(); errors += bad
print(f"syscmd: 96 replies, {bad} wrong, system command status {sys_status}, {nseg} reply segments")
print("RESULT", "PASS" if errors == 0 else "FAIL")
