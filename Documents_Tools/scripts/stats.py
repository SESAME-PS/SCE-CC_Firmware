#!/usr/bin/env python3
"""stats.py [cmd ...] : run CLI commands over the TCP CLI (port 22008) and print the replies.
With no command: sys-stats and task-stats. The board IP is DS_BOARD_IP (default 10.1.22.208)."""
import os, socket, sys, time
import board_ports  # noqa: E402
IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
s = socket.create_connection((IP, board_ports.CONSOLE), timeout=3); time.sleep(0.3); s.recv(4096)
for c in (sys.argv[1:] or ["sys-stats", "task-stats"]):
    s.sendall(c.encode() + b"\r\n"); time.sleep(0.8); out = b""
    s.settimeout(0.5)
    try:
        while True:
            d = s.recv(8192)
            if not d: break
            out += d
    except socket.timeout: pass
    print(out.decode(errors="replace"))
s.sendall(b"quit\r\n"); s.close()
