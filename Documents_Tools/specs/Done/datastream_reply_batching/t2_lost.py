#!/usr/bin/env python3
"""t2_lost.py [K] [SECONDS] : test T2, a datastream client that is lost during a pipelined write.

Needs this host rule first (the user adds it with sudo, see the spec, T2):
  iptables -I INPUT -p tcp -s 10.1.22.208 --sport 2009 --dport 45009 --tcp-flags PSH PSH -j DROP
The rule drops only the data segments to local port 45009. The connect works, but
the host never receives (and never acknowledges) a reply. For the board, that client
is lost, the same as after a cable pull at the client side.

Sequence:
 1. Open a TCP CLI session (port 2008). Time one command ("help") as a reference.
 2. Connect a datastream client from local port 45009. Send K requests in one write.
 3. For SECONDS, send "help" on the TCP CLI each second. Print the time to the first
    byte of the reply and the reply length. A stall shows as "NO REPLY".
 4. Print a summary: the longest time with no CLI reply."""
import os, socket, struct, sys, time
IP = os.environ.get("DS_BOARD_IP", "10.1.22.208"); LPORT = 45009
REQ = lambda a: struct.pack("<HHI", 1, a % 96, 0)
k = int(sys.argv[1]) if len(sys.argv) > 1 else 200
dur = float(sys.argv[2]) if len(sys.argv) > 2 else 90.0

def ts(): return time.strftime("%H:%M:%S")

def drain(s, t):
    """Read until no byte comes for t seconds. Return (first byte delay, bytes)."""
    t0 = time.time(); first = None; n = 0; s.settimeout(t)
    while True:
        try: d = s.recv(4096)
        except socket.timeout: break
        if not d: raise IOError("CLI closed")
        if first is None: first = time.time() - t0
        n += len(d)
    return first, n

cli = socket.create_connection((IP, 2008), timeout=3.0)
drain(cli, 0.5)
cli.sendall(b"help\r\n"); f, n = drain(cli, 0.5)
print(f"{ts()} reference: CLI help, first byte after {f * 1e3:.1f} ms, {n} bytes", flush=True)

ds = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
ds.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
ds.bind(("", LPORT)); ds.settimeout(3.0); ds.connect((IP, 2009))
ds.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
ds.sendall(b"".join(REQ(a) for a in range(k)))
t_lost = time.time()
print(f"{ts()} datastream client from port {LPORT}: {k} requests sent in one write; its replies are dropped", flush=True)

last_ok = t_lost; worst = 0.0; nfail = 0
while time.time() - t_lost < dur:
    t = time.time() - t_lost
    cli.sendall(b"help\r\n")
    f, n = drain(cli, 1.0)
    if f is None:
        nfail += 1; print(f"{ts()} t={t:5.1f} s  CLI: NO REPLY", flush=True)
    else:
        worst = max(worst, time.time() - last_ok - 1.0)
        last_ok = time.time()
        print(f"{ts()} t={t:5.1f} s  CLI: first byte after {f * 1e3:.1f} ms, {n} bytes", flush=True)
worst = max(worst, time.time() - last_ok - 1.0)
print(f"summary: K={k}, {nfail} CLI commands with no reply in 1 s, longest time with no CLI reply about {max(worst, 0):.1f} s")
ds.close(); cli.close()
