#!/usr/bin/env python3
"""losscheck.py LABEL -- COMMAND [ARGS...] : run one test with loss checks around it.

 1. Reads the board counters with `sys-stats` (USB console, con.py).
 2. Starts `ping -i 0.2 10.1.22.208` and runs COMMAND (for example segcount.py 96 5).
 3. Stops the ping and reads `sys-stats` again.
 4. Prints the change of each loss or error counter, the ping loss and the result of
    COMMAND. Any counter above 0, any ping loss or a failed COMMAND gives "LOSSCHECK FAIL".
LABEL names the run in the output (for example "master" or "B1")."""
import os, re, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
label = sys.argv[1]; cmd = sys.argv[sys.argv.index("--") + 1:]

# Counters that must not change during a test (name -> regular expression).
COUNTERS = {
    "net buffer failures": r"Network Buffer Failures:\s+(\d+)",
    "RX lost":       r"Network RX: frames \d+, lost (\d+)",
    "RX no buffer":  r"no buffer (\d+)",
    "RX queue":      r"queue (\d+)",
    "RX missed":     r"missed (\d+)",
    "RX RBU":        r"RBU (\d+)",
    "TX time-outs":  r"time-outs (\d+)",
    "TX failures":   r"failures (\d+), longest",
    "DMA errors":    r"errors: DMA (\d+)",
    "MAC errors":    r"MAC (\d+)",
    "restarts":      r"restarts (\d+)",
    "link down":     r"link down (\d+)",
}

def stats():
    out = subprocess.run([sys.executable, os.path.join(HERE, "con.py"), "-t", "3", "sys-stats"],
                         capture_output=True, text=True).stdout
    vals = {}
    for name, rx in COUNTERS.items():
        m = re.search(rx, out)
        vals[name] = int(m.group(1)) if m else None
    m = re.search(r"Minimum Free Heap:\s+(\d+)", out); vals["min free heap"] = int(m.group(1)) if m else None
    return vals

def ts(): return time.strftime("%H:%M:%S")

before = stats()
ping = subprocess.Popen(["ping", "-i", "0.2", "-q", os.environ.get("DS_BOARD_IP", "10.1.22.208")], stdout=subprocess.PIPE, text=True)
print(f"{ts()} [{label}] run: {' '.join(cmd)}", flush=True)
res = subprocess.run(cmd, cwd=HERE, capture_output=True, text=True)
print(res.stdout + res.stderr, end="", flush=True)
ping.send_signal(2); pout = ping.communicate()[0]
after = stats()

fail = res.returncode != 0 or ("RESULT FAIL" in res.stdout)
m = re.search(r"(\d+) packets transmitted, (\d+) received", pout)
tx, rx = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
if tx == 0 or rx < tx: fail = True
deltas = []
for name in COUNTERS:
    if before[name] is None or after[name] is None:
        deltas.append(f"{name} ?"); fail = True; continue
    d = after[name] - before[name]
    if d != 0: fail = True
    deltas.append(f"{name} {d:+d}")
print(f"{ts()} [{label}] counter changes: " + ", ".join(deltas))
print(f"{ts()} [{label}] ping: {rx} of {tx} replies; min free heap {before['min free heap']} -> {after['min free heap']} B")
print(f"{ts()} [{label}] LOSSCHECK", "FAIL" if fail else "PASS")
sys.exit(1 if fail else 0)
