#!/usr/bin/env python3
"""stallwatch.py SECONDS : watch the board during a cable-pull test.
About once a second: read "eth-stats" on the USB console (con.py in this folder),
probe the TCP CLI welcome text (2008) and one datastream read (2009).
Each line has the time and the host link state (carrier)."""
import os, socket, struct, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
IP = "10.1.22.208"
CAR = "/sys/class/net/enp0s31f6/carrier"
def carrier():
    try: return open(CAR).read().strip()
    except OSError: return "?"
def eth():
    r = subprocess.run([sys.executable, os.path.join(HERE, "con.py"), "-t", "1.5", "", "eth-stats", "task-stats"],
                       capture_output=True, text=True, env=dict(os.environ, TMPDIR=os.environ.get("TMPDIR", "/tmp")))
    lines = r.stdout.replace("\r", "").split("\n")
    out = [l.strip() for l in lines if l.startswith(("ring", "DMACSR", "gState"))][-3:]
    # State and CPU time [ms] of the network tasks, from task-stats.
    tasks = {}
    for l in lines:
        f = l.split("\t")
        if len(f) >= 6 and f[0].strip() in ("[A] TCP CLI", "[A] Log Dump", "IP-task", "[DS] TCP", "EMAC-task"):
            tasks[f[0].strip()] = f"{f[1]}/{f[5].strip()}"
    out.append(" ".join(f"{k}={v}" for k, v in tasks.items()))
    return " | ".join(out) if out else "no eth-stats reply"
def p2008():
    try:
        s = socket.create_connection((IP, 2008), 0.5); s.settimeout(0.7); t = time.time()
        d = s.recv(200); s.close()
        return "ok" if d else "fin"
    except socket.timeout: return "no-data"
    except OSError as e: return f"err{e.errno}"
def p2009():
    try:
        s = socket.create_connection((IP, 2009), 0.5); s.settimeout(0.7)
        s.sendall(struct.pack("<HHI", 1, 0, 0)); d = s.recv(8); s.close()
        return "ok" if len(d) == 8 else "short"
    except socket.timeout: return "no-data"
    except OSError as e: return f"err{e.errno}"
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 120)
while time.time() < end:
    t = time.strftime("%H:%M:%S")
    print(f"{t} car {carrier()} 2008 {p2008()} 2009 {p2009()} | {eth()}", flush=True)
