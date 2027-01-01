#!/usr/bin/env python3
"""netstress.py SECONDS [FLOOD_AT] [--usb] : network load on the board, with stats.
Stats come from the TCP CLI (22008), or with --usb from the USB console info page
(con.py in this folder). A TCP CLI session takes about 37 KB of heap, so use
--usb to measure the heap margin as the M3/M4 tests did.
Threads: TCP register-read stream on 22009 (one request, then its reply; a new
connection every 10 s), UDP read bursts on 22011 (96 packets every 2 s; no pause
after FLOOD_AT seconds; at least UDP_GAP_S = 100 us between two packets, the
client rule of the datastream guide), ping with 1400 B packets every 5 ms.
The UDP counters: bursts, full (bursts with all 96 replies), udp_min (fewest
replies in one burst).
Main loop: sys-stats every 20 s.
After a cable pull, the UDP and ping threads start again (spec task_stack_sizing)."""
import socket, struct, threading, time, subprocess, sys, re, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402
USB = "--usb" in sys.argv
args = [a for a in sys.argv[1:] if a != "--usb"]
IP, DUR = os.environ.get("DS_BOARD_IP", "10.1.22.208"), float(args[0])
t0 = time.time(); end = t0 + DUR
FLOOD_AT = t0 + (float(args[1]) if len(args) > 1 else DUR)
CON = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts", "con.py")
UDP_GAP_S = 100e-6  # time.sleep() waits at least this long (about 150 us on Linux)
cnt = {"tcp": 0, "udp_tx": 0, "udp_rx": 0, "bursts": 0, "full": 0, "udp_min": 96, "conn": 0, "err": 0}
lock = threading.Lock()
def bump(k, n=1):
    with lock: cnt[k] += n
REQ = b"".join(struct.pack("<HHI", 1, a, 0) for a in range(96))

def tcp_stream():
    while time.time() < end:
        try:
            s = socket.create_connection((IP, board_ports.DS_TCP), timeout=3); bump("conn")
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            t_end = min(end, time.time() + 10)
            while time.time() < t_end:
                for a in range(96):
                    s.sendall(REQ[8 * a: 8 * a + 8]); got = 0
                    while got < 8:
                        d = s.recv(8 - got)
                        if not d: raise IOError("closed")
                        got += len(d)
                bump("tcp", 96)
            s.close()
        except Exception: bump("err"); time.sleep(0.5)

def udp_burst():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.05)
    while time.time() < end:
        # One burst: 96 read requests, one in each packet, with a gap between them.
        try:
            for a in range(96):
                s.sendto(struct.pack("<HHI", 1, a, 0), (IP, board_ports.DS_UDP)); bump("udp_tx")
                time.sleep(UDP_GAP_S)
        except OSError:
            # The link is down (cable pull): try again later, do not stop the thread.
            bump("err"); time.sleep(0.5); continue
        # Read the replies until 50 ms pass with no data, then count the burst.
        got = 0
        try:
            while True: s.recv(64); got += 1
        except socket.timeout: pass
        except Exception: bump("err")
        bump("udp_rx", got); bump("bursts"); bump("full", int(got >= 96))
        with lock: cnt["udp_min"] = min(cnt["udp_min"], got)
        if time.time() < FLOOD_AT: time.sleep(2.0)

def pinger():
    # ping exits at a send error (the link is down after a cable pull): start it again until the end.
    while time.time() < end - 1:
        p = subprocess.Popen(["ping", "-q", "-i", "0.005", "-s", "1400", "-w", str(int(end - time.time())), IP],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        out = p.communicate()[0]
        print("PING:", " | ".join(l for l in out.splitlines() if "packets" in l or "rtt" in l), flush=True)
        time.sleep(1)

def stats():
    if USB:
        # The USB info page is off after a boot (usb_console.c), so ask for sys-stats.
        out = subprocess.run([sys.executable, CON, "-t", "2.5", "sys-stats"], capture_output=True, text=True).stdout
        return dict((k.strip(), v.strip()) for k, v in re.findall(r"--- ([^:]+):\s+(\S+)", out))
    try:
        s = socket.create_connection((IP, board_ports.CONSOLE), timeout=3); time.sleep(0.3); s.recv(4096)
        s.sendall(b"sys-stats\r\n"); time.sleep(0.8); out = s.recv(4096).decode(errors="replace")
        s.sendall(b"quit\r\n"); s.close()
        return dict((k.strip(), v.strip()) for k, v in re.findall(r"--- ([^:]+):\s+(\S+)", out))
    except Exception as e: return {"error": str(e)}

ts = [threading.Thread(target=f, daemon=True) for f in (tcp_stream, udp_burst, pinger)]
for t in ts: t.start()
while time.time() < end:
    time.sleep(20); v = stats()
    print(f"{time.time()-t0:6.0f}s heap {v.get('Free Heap','?')} min {v.get('Minimum Free Heap','?')} "
          f"netbuf {v.get('Free Network Buffers','?')} min {v.get('Minimum Free Network Buffers','?')} "
          f"fail {v.get('Network Buffer Failures','?')} | {dict(cnt)}", flush=True)
ts[2].join(timeout=30)
print("DONE", cnt, flush=True)
