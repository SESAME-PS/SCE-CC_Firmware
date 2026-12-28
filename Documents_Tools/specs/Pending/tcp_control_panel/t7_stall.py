#!/usr/bin/env python3
"""t7_stall.py [SECONDS] : test T7 on the board (spec tcp_control_panel).

Clients that do not read hold the panel (port 2030) for SECONDS (default 600), one after the other:
the panel ends each one. At the same time, register reads on the datastream (TCP 2009) and the
TCP CLI (2008) must answer as before. It takes no control and writes nothing."""
import os, socket, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../scripts"))
from fw_update import Datastream, register_index
IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
SEC = int(sys.argv[1]) if len(sys.argv) > 1 else 600
SIZE = b"\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0"      # each window size asks for a full picture
stop, ended = threading.Event(), []


def stalled():
    while not stop.is_set():
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2048)
        s.settimeout(3)
        t = time.time()
        try:
            s.connect((IP, 2030))
            while not stop.is_set() and time.time() - t < 60:
                s.sendall(SIZE)
                time.sleep(0.5)
        except OSError:
            pass
        ended.append(time.time() - t)
        s.close()


def measure(sec):
    ds = Datastream(IP)
    idx = [register_index(n) for n in ("MACHINE_STATE", "INTERLOCKS", "CRASH_COUNT")]
    lat, err, cli, end = [], 0, [], time.time() + sec
    first = [ds.tx(1, i)[2] for i in idx]
    while time.time() < end:
        t = time.time()
        try:
            v = [ds.tx(1, i)[2] for i in idx]
            lat.append((time.time() - t) * 1000 / 3)
            err += v != first
            if len(lat) % 40 == 0:
                t = time.time()
                with socket.create_connection((IP, 2008), timeout=3) as c:
                    c.recv(200)
                    c.sendall(b"STATE:GENERAL\r\n")
                    c.recv(200)
                    cli.append((time.time() - t) * 1000)
                    c.sendall(b"quit\r\n")
        except OSError as e:
            err += 1
            print("error", e)
        time.sleep(0.25)
    ds.close()
    lat.sort()
    print(f"  {len(lat)} reads: median {lat[len(lat)//2]:.2f} ms, 99 % {lat[int(len(lat)*.99)]:.2f} ms, "
          f"max {lat[-1]:.2f} ms; CLI {len(cli)} commands, max {max(cli or [0]):.0f} ms; errors or changes {err}")
    return err


print(time.strftime("%Y-%m-%d %H:%M:%S"), "T7", SEC, "s")
print("no panel client:")
e = measure(20)
th = threading.Thread(target=stalled)
th.start()
print("clients that do not read:")
e += measure(SEC)
stop.set()
th.join()
print(f"  the panel ended {len(ended) - 1} clients, after {min(ended[:-1]):.1f} to {max(ended[:-1]):.1f} s")
ok = e == 0 and len(ended) > 1 and max(ended[:-1]) < 30
print("RESULT:", "PASS" if ok else "FAIL")
sys.exit(not ok)
