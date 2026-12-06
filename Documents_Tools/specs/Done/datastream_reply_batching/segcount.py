#!/usr/bin/env python3
"""segcount.py K [R] : test T1 without a capture, with a check for lost replies.
Sends K datastream read requests (port 2009) in one write, R times. For each write
(printed only when R <= 20, or when the write has an error):
 - counts the TCP data segments that the host received for the replies. The count
   comes from the Linux TCP_INFO counter tcpi_data_segs_in. Linux counts each
   original segment, also when GRO joins them, so no tcpdump (sudo) is needed;
 - checks each reply: status 1 (READ_REGISTER_OK) and the address of its request,
   in the request sequence. A missing, extra, wrong or out-of-sequence reply is an error.
The last line is "RESULT PASS" or "RESULT FAIL"."""
import os, socket, struct, sys, time
IP, PORT = os.environ.get("DS_BOARD_IP", "10.1.22.208"), 2009
NREG = 96                       # read addresses 0..95, then again from 0
REQ = lambda a: struct.pack("<HHI", 1, a % NREG, 0)
OFS_DATA_SEGS_IN = 152          # offset of tcpi_data_segs_in in struct tcp_info

def data_segs_in(s):
    ti = s.getsockopt(socket.IPPROTO_TCP, socket.TCP_INFO, 256)
    return struct.unpack_from("<I", ti, OFS_DATA_SEGS_IN)[0]

k = int(sys.argv[1]); r = int(sys.argv[2]) if len(sys.argv) > 2 else 5
s = socket.create_connection((IP, PORT), timeout=5.0)
s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
counts = []; rates = []; errors = 0
for rep in range(r):
    n0 = data_segs_in(s); t0 = time.time()
    s.sendall(b"".join(REQ(a) for a in range(k)))
    buf = b""
    try:
        while len(buf) < 8 * k:
            d = s.recv(8 * k - len(buf))
            if not d: raise IOError("closed")
            buf += d
    except (socket.timeout, IOError) as e:
        print(f"write {rep + 1}: {type(e).__name__} after {len(buf) // 8} of {k} replies (LOST REPLIES)")
        errors += k - len(buf) // 8
    dt = time.time() - t0
    # Check each reply against its request.
    bad = 0
    for i in range(len(buf) // 8):
        st, addr, _ = struct.unpack_from("<hHI", buf, 8 * i)
        if st != 1 or addr != i % NREG: bad += 1
    errors += bad
    # Extra bytes after the last reply also count as an error.
    s.settimeout(0.05)
    try:
        extra = s.recv(4096)
        if extra: errors += 1; print(f"write {rep + 1}: {len(extra)} extra bytes (ERROR)")
    except socket.timeout: pass
    s.settimeout(5.0)
    counts.append(data_segs_in(s) - n0); rates.append(k / dt)
    if r <= 20 or bad or len(buf) < 8 * k: print(f"write {rep + 1}: {k} requests, {len(buf) // 8} replies, {bad} wrong, "
          f"{counts[-1]} reply segments, {dt * 1e3:.1f} ms, {k / dt:.0f} reads/s")
print(f"summary K={k}: reply segments for each write min {min(counts)}, max {max(counts)}; "
      f"rate min {min(rates):.0f}, max {max(rates):.0f} reads/s; reply errors {errors}")
print("RESULT", "PASS" if errors == 0 else "FAIL")
s.close()
