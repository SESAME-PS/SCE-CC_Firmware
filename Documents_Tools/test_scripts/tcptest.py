#!/usr/bin/env python3
"""tcptest.py MODE [N] : datastream TCP tests (port 22009).
  reconnect N   : close, then connect again at once, N times; result of each first attempt
  second        : while one idle client is connected, try a second one
  secondbusy N  : while one client sends requests all the time, try N second clients
  pipe K [R]    : send K read requests in one write, time each reply; R repeats
  single N      : N single request/reply exchanges; print the rate"""
import os, socket, struct, sys, time, collections, threading
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402
IP, PORT = os.environ.get("DS_BOARD_IP", "10.1.22.208"), board_ports.DS_TCP
REQ = lambda a: struct.pack("<HHI", 1, a % 96, 0)

def conn(timeout=2.0):
    s = socket.create_connection((IP, PORT), timeout=timeout)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s

def recvn(s, n):
    b = b""
    while len(b) < n:
        d = s.recv(n - len(b))
        if not d: raise IOError("closed")
        b += d
    return b

def xchg(s, a=0):
    s.sendall(REQ(a)); return recvn(s, 8)

mode = sys.argv[1]
if mode == "reconnect":
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 20
    res = collections.Counter(); delays = []
    s = conn(); xchg(s)
    for i in range(n):
        s.close(); t0 = time.time()
        try:
            s = conn(); xchg(s); res["ok"] += 1
        except ConnectionRefusedError: res["refused (RST)"] += 1; s = None
        except socket.timeout: res["timeout"] += 1; s = None
        except (ConnectionResetError, IOError) as e: res["reset after connect: " + type(e).__name__] += 1; s = None
        if s is None:
            while True:
                try: s = conn(); xchg(s); break
                except Exception: time.sleep(0.01)
            delays.append(time.time() - t0)
    print(dict(res))
    if delays:
        d = sorted(delays)
        print(f"time to a working connection after a failure: min {d[0]*1e3:.0f} ms, median {d[len(d)//2]*1e3:.0f} ms, max {d[-1]*1e3:.0f} ms")
    s.close()
elif mode == "second":
    a = conn(); xchg(a); t0 = time.time()
    try:
        b = conn(timeout=3.0); print(f"second connect accepted after {1e3*(time.time()-t0):.0f} ms")
        try: b.settimeout(2.0); xchg(b); print("second client got a reply (WRONG)")
        except Exception as e: print(f"second client request: {type(e).__name__} after {1e3*(time.time()-t0):.0f} ms")
        b.close()
    except Exception as e: print(f"second connect: {type(e).__name__} after {1e3*(time.time()-t0):.0f} ms")
    xchg(a); print("first client still works"); a.close()
elif mode == "secondbusy":
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 20
    stop = [False]; stat = {"a": 0, "aerr": 0}
    def busy():
        a = conn()
        while not stop[0]:
            try: xchg(a); stat["a"] += 1
            except Exception: stat["aerr"] += 1; break
        a.close()
    t = threading.Thread(target=busy); t.start(); time.sleep(0.3)
    res = collections.Counter(); lat = []
    for i in range(n):
        t0 = time.time()
        try:
            b = conn(3.0); b.settimeout(3.0); b.sendall(REQ(0))
            try: d = b.recv(8); res["refused (closed)" if not d else "SERVED (wrong)"] += 1
            except ConnectionResetError: res["refused (reset)"] += 1
            except socket.timeout: res["TIMEOUT (wrong)"] += 1
            b.close()
        except ConnectionRefusedError: res["refused at connect"] += 1
        lat.append(time.time() - t0); time.sleep(0.1)
    stop[0] = True; t.join(); lat.sort()
    print(dict(res), f"refusal time: median {lat[len(lat)//2]*1e3:.0f} ms, max {lat[-1]*1e3:.0f} ms;",
          f"first client: {stat['a']} replies, {stat['aerr']} errors")
elif mode == "pipe":
    k = int(sys.argv[2]); r = int(sys.argv[3]) if len(sys.argv) > 3 else 3
    s = conn(5.0)
    for rep in range(r):
        t0 = time.time(); s.sendall(b"".join(REQ(a) for a in range(k)))
        times = []; got = 0; buf = b""
        while got < k:
            buf += s.recv(8 * k)
            while len(buf) >= 8: buf = buf[8:]; got += 1; times.append(time.time() - t0)
        tot = times[-1]
        gaps = [b - a for a, b in zip([0] + times[:-1], times)]
        big = [(i, round(g * 1e3, 1)) for i, g in enumerate(gaps) if g > 0.005]
        print(f"{k} requests: {tot*1e3:.1f} ms, {k/tot:.0f} reads/s; gaps > 5 ms (reply index, ms): {big[:20]}")
    s.close()
elif mode == "single":
    n = int(sys.argv[2]); s = conn(); t0 = time.time()
    for i in range(n): xchg(s, i)
    dt = time.time() - t0; print(f"{n} single requests: {n/dt:.0f} reads/s"); s.close()
