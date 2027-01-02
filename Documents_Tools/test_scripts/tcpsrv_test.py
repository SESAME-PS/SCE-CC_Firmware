#!/usr/bin/env python3
"""tcpsrv_test.py MODE [PORT] [N] : tests for the application TCP servers (spec tcp_servers.md).

Board DS_BOARD_IP (default 10.1.22.208). Ports: 22008 TCP CLI (welcome text), 22010 log dump (no welcome),
22020 debug log (welcome text). Default PORT 22008.

Modes:
  probe            [PORT]     one connect; print the result and the welcome text.
  reconnect        [PORT] [N] N cycles: connect, read the welcome, close, connect again at once.
                              Counts first attempts that fail (reset, refused, timeout).
  second           [PORT] [--src IP]  client A connects; client B (from source address IP, if given)
                              connects; how is B treated? Does A still work? With the new firmware, B
                              must come from another IP address, else it takes the session over.
  takeover         [PORT]     client A connects; client B from the same IP connects. B must get the
                              session at once; A must see a close; the first command of B must work.
  synabort         [PORT] [N] N times: non-blocking connect, then close at once (the host then answers
                              the SYN-ACK with a reset). Then a normal connect must work.
  bootstorm        [PORT] [N] N times: reset the board with the J-Link; during the boot, use synabort
                              connects every 20 ms until port 22009 accepts. Then check PORT.
  quit             [N]        TCP CLI: N sessions that end with "quit". Check the first command of the next one.
  drop             [N]        TCP CLI: N sessions that close in the middle of a line. Check the next one.
  emptyline                   TCP CLI: an empty line as the first input of a session (runs the last command?).
  longline                    TCP CLI: lines of 59, 60, 61 and 500 characters, then "help".
  heap                        free heap from the USB console without and with a TCP CLI session.
  cliout           [N]        TCP CLI: run help, task-stats and sys-stats N times; the output length must
                              not change (complete output with the smaller TX buffer).
  dbgqueue         [N]        debug log: with no client on 22020, send "debug-test N" over the TCP CLI (needs
                              a build with TCP_DEBUG_LOG_TEST 1), then connect to 22020 and list the messages.
  keepalive        --src IP   silent loss: open idle sessions from IP (a second host address) to 22008, 22010
                              and 22020. Pull the cable, wait 3-5 s, plug it in again. The script watches the
                              link (carrier) and then connects from the main address every 0.5 s: a port
                              is free when the board has closed the lost session (keep-alive).
  keepalivedump    --src IP   as keepalive, but on 22010 only, with dumps (`1`) sent one after the other
                              from IP, so the cable pull comes during a dump (data in flight).
  dump             [CMD] [N]  log dump (port 22010): send command CMD (1-4) N times; print the bytes, the
                              time, the rate and the MD5 of the data.
"""
import os, socket, subprocess, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
HERE = os.path.dirname(os.path.abspath(__file__))
WELCOME = {board_ports.CONSOLE: b"AGPS command server", board_ports.DEBUG_LOG: b"SCE2-CC firmware"}
BAD = b"Command not recognised"

args = sys.argv[1:]
SRC = None
if "--src" in args:
    i = args.index("--src"); SRC = args[i + 1]; del args[i:i + 2]
mode = args[0] if args else "probe"
nums = [int(a) for a in args[1:]]


def ts():
    return time.strftime("%H:%M:%S")


def log(*a):
    print(ts(), *a, flush=True)


def connect(port, timeout=1.0, src=None):
    """Connect and wait for the welcome text (if the port has one).
    Return (socket or None, result text, seconds)."""
    t0 = time.time()
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        if src:
            s.bind((src, 0))
        s.connect((IP, port))
    except ConnectionRefusedError:
        s.close(); return None, "refused", time.time() - t0
    except socket.timeout:
        s.close(); return None, "connect-timeout", time.time() - t0
    except OSError as e:
        s.close(); return None, f"error {e.errno}", time.time() - t0
    if port not in WELCOME:
        # No welcome text: wait a short time; a reset or FIN shows a refusal.
        s.settimeout(0.2)
        try:
            d = s.recv(100)
            if d == b"":
                s.close(); return None, "fin", time.time() - t0
        except socket.timeout:
            pass
        except ConnectionResetError:
            s.close(); return None, "reset", time.time() - t0
        s.settimeout(timeout)
        return s, "ok", time.time() - t0
    buf = b""
    try:
        while WELCOME[port] not in buf:
            d = s.recv(4096)
            if d == b"":
                s.close(); return None, "fin", time.time() - t0
            buf += d
    except socket.timeout:
        s.close(); return None, "no-welcome", time.time() - t0
    except ConnectionResetError:
        s.close(); return None, "reset", time.time() - t0
    return s, "ok", time.time() - t0


def drain(s, t=0.6):
    """Read all that comes within t seconds of quiet."""
    out = b""
    s.settimeout(t)
    try:
        while True:
            d = s.recv(8192)
            if not d:
                break
            out += d
    except (socket.timeout, ConnectionResetError):
        pass
    return out


def cmd(s, line, t=0.6):
    s.sendall(line.encode() + b"\r\n")
    return drain(s, t)


def first_reply(s):
    """Send "help" and say if the CLI understood it."""
    r = cmd(s, "help")
    if BAD in r:
        return "FAIL (not recognised)"
    if b"help" in r:
        return "ok"
    return f"FAIL (reply {r[:60]!r})"


def jlink_reset():
    j = subprocess.run("ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools."
                       "jlink.linux64_*/tools/bin | head -1", shell=True, capture_output=True,
                       text=True).stdout.strip()
    cf = os.path.join(os.environ.get("TMPDIR", "/tmp"), "reset.jlink")
    open(cf, "w").write("connect\nr\ng\nexit\n")
    subprocess.run([f"{j}/JLinkExe", "-NoGui", "1", "-device", "STM32H747XI_M4", "-if", "SWD",
                    "-speed", "4000", "-autoconnect", "1", "-CommandFile", cf],
                   capture_output=True, timeout=60)


def synabort_once(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setblocking(False)
    s.connect_ex((IP, port))      # sends the SYN
    s.close()                     # the host answers the SYN-ACK with a reset


def port_open(port, timeout=0.2):
    try:
        socket.create_connection((IP, port), timeout=timeout).close()
        return True
    except OSError:
        return False


port = nums[0] if (nums and mode in ("probe", "reconnect", "second", "takeover", "synabort", "bootstorm")) else board_ports.CONSOLE
n = nums[1] if len(nums) > 1 else (nums[0] if (nums and mode in ("quit", "drop")) else 20)

if mode == "probe":
    s, r, dt = connect(port, 3)
    log(f"port {port}: {r} in {dt*1000:.0f} ms")
    if s:
        s.close()

elif mode == "reconnect":
    fails = {}
    worst = 0.0
    for i in range(n):
        s, r, dt = connect(port)
        if s is None:
            fails[r] = fails.get(r, 0) + 1
            # Wait until the port works again, so that each cycle starts from a served client.
            for _ in range(200):
                time.sleep(0.05)
                s, r2, dt = connect(port)
                if s:
                    break
            if s is None:
                log(f"cycle {i}: port does not answer after 10 s, stop"); break
        worst = max(worst, dt)
        s.close()             # FIN; then connect again at once
    log(f"port {port}: {n} cycles, first-attempt failures {sum(fails.values())} {fails}, "
        f"slowest good connect {worst*1000:.0f} ms")

elif mode == "second":
    a, r, _ = connect(port, 3)
    log(f"client A: {r}")
    if a:
        t0 = time.time()
        b, rb, dt = connect(port, 5, SRC)
        log(f"client B{' from ' + SRC if SRC else ''}: {rb} after {dt*1000:.0f} ms")
        if b:
            b.close()
        if port == board_ports.CONSOLE:
            log(f"client A after B: {first_reply(a)}")
        a.close()

elif mode == "takeover":
    a, r, _ = connect(port, 3)
    log(f"client A: {r}" + (f", help {first_reply(a)}" if (a and port == board_ports.CONSOLE) else ""))
    if a:
        b, rb, dt = connect(port, 5)
        log(f"client B (same IP): {rb} after {dt*1000:.0f} ms")
        a.settimeout(1.0)
        try:
            d = a.recv(4096)
            ra = "closed (FIN)" if d == b"" else f"still open, got {d[:40]!r}"
        except socket.timeout:
            ra = "still open (no FIN in 1 s)"
        except ConnectionResetError:
            ra = "reset"
        log(f"client A after B: {ra}")
        if b:
            if port == board_ports.CONSOLE:
                log(f"client B first command: {first_reply(b)}")
            b.close()
        a.close()

elif mode == "synabort":
    for i in range(n):
        synabort_once(port)
        time.sleep(0.02)
    time.sleep(0.5)
    s, r, dt = connect(port, 5)
    log(f"port {port}: after {n} synabort connects, a normal connect gives: {r} ({dt*1000:.0f} ms)")
    if s:
        s.close()

elif mode == "bootstorm":
    bad = 0
    for i in range(n):
        jlink_reset()
        t0 = time.time(); tries = 0
        while time.time() - t0 < 30 and not port_open(board_ports.DS_TCP, 0.05):
            synabort_once(port); tries += 1
            time.sleep(0.02)
        time.sleep(1.0)
        s, r, dt = connect(port, 5)
        res = r
        if s and port == board_ports.CONSOLE:
            res = f"{r}, help {first_reply(s)}"
        if s:
            s.close()
        if r != "ok":
            bad += 1
        log(f"boot {i}: {tries} synabort connects during boot ({time.time()-t0:.1f} s); port {port}: {res}")
    log(f"port {port}: {bad} of {n} boots left the port locked")

elif mode == "quit":
    bad = 0
    for i in range(n):
        s, r, _ = connect(board_ports.CONSOLE, 3)
        if not s:
            log(f"session {i}: {r}"); bad += 1; time.sleep(1); continue
        res = first_reply(s)
        if res != "ok":
            bad += 1
        if i < 3 or res != "ok":
            log(f"session {i}: first command {res}")
        s.sendall(b"quit\r\n"); drain(s, 0.3); s.close()
        time.sleep(0.3)
    log(f"quit: {bad} of {n} sessions had a failed first command (session 0 follows no quit)")

elif mode == "drop":
    bad = 0
    for i in range(n):
        s, r, _ = connect(board_ports.CONSOLE, 3)
        if not s:
            log(f"session {i}: {r}"); bad += 1; time.sleep(1); continue
        res = first_reply(s)
        if res != "ok":
            bad += 1
        if i < 3 or res != "ok":
            log(f"session {i}: first command {res}")
        s.sendall(b"hel"); time.sleep(0.1); s.close()     # drop in the middle of a line
        time.sleep(0.3)
    log(f"drop: {bad} of {n} sessions had a failed first command (session 0 follows no drop)")

elif mode == "emptyline":
    # Variant 1: the last session ran task-stats and then closed with no quit.
    s, r, _ = connect(board_ports.CONSOLE, 3)
    cmd(s, "help", 1.0)           # clears any old text in the input buffer
    cmd(s, "task-stats", 1.0); s.close(); time.sleep(0.5)
    s, r, _ = connect(board_ports.CONSOLE, 3)
    out = cmd(s, "", 1.0)
    log(f"after a session that ran task-stats and closed: empty first line gives {len(out)} bytes: "
        f"{out[:60]!r}")
    # Variant 2: the last session ended with quit.
    s.sendall(b"quit\r\n"); drain(s, 0.3); s.close(); time.sleep(0.5)
    s, r, _ = connect(board_ports.CONSOLE, 3)
    out = cmd(s, "", 1.0)
    try:
        s.sendall(b"help\r\n"); after = drain(s, 0.6)
        alive = len(after) > 0
    except OSError:
        alive = False
    log(f"after a session that ended with quit: empty first line gives {len(out)} bytes; "
        f"session still open: {alive}")
    s.close()

elif mode == "longline":
    for length in (59, 60, 61, 500):
        s, r, _ = connect(board_ports.CONSOLE, 3)
        if not s:
            log(f"length {length}: connect {r}"); time.sleep(2); continue
        out = cmd(s, "x" * length, 1.0)
        nxt = first_reply(s)
        log(f"length {length}: reply {out[:70]!r}; next command {nxt}")
        s.sendall(b"quit\r\n"); drain(s, 0.3); s.close(); time.sleep(0.5)
    time.sleep(1)
    log(f"after the tests, ping/TCP CLI answers: {port_open(board_ports.CONSOLE, 2)}")

elif mode == "heap":
    import re

    def usb_heap():
        # The USB info page is off after a boot (usb_console.c), so ask for sys-stats.
        out = subprocess.run([sys.executable, os.path.join(HERE, "..", "scripts", "con.py"), "-t", "2.5", "sys-stats"],
                             capture_output=True, text=True).stdout
        v = dict((k.strip(), x.strip()) for k, x in re.findall(r"--- ([^:]+):\s+(\S+)", out))
        return v.get("Free Heap", "?")
    log(f"free heap, no session: {usb_heap()}")
    s, r, _ = connect(board_ports.CONSOLE, 3)
    log(f"free heap, session open (no command yet): {usb_heap()}")
    cmd(s, "task-stats", 1.0)
    log(f"free heap, session open after task-stats: {usb_heap()}")
    s.sendall(b"quit\r\n"); drain(s, 0.3); s.close(); time.sleep(2)
    log(f"free heap, session closed: {usb_heap()}")

elif mode == "cliout":
    k = nums[0] if nums else 10
    s, r, _ = connect(board_ports.CONSOLE, 3)
    for c in ("help", "task-stats", "sys-stats"):
        lens = []
        for i in range(k):
            out = cmd(s, c, 1.0)
            lens.append(len(out))
        log(f"{c}: {k} runs, output lengths {sorted(set(lens))}, last line {out.rstrip().splitlines()[-1][:60]!r}")
    s.close()

elif mode == "dbgqueue":
    import re
    k = nums[0] if nums else 20
    c, r, _ = connect(board_ports.CONSOLE, 3)
    log(f"CLI: {cmd(c, f'debug-test {k}', 1.0).strip()!r}")
    c.close(); time.sleep(0.5)
    # Read the raw socket: the queued messages can arrive in the same packet
    # as the welcome text, and connect() drops the bytes after the welcome.
    d = socket.create_connection((IP, board_ports.DEBUG_LOG), timeout=3)
    out = drain(d, 1.0).decode(errors="replace")
    got = [int(x) for x in re.findall(r"debug-test (\d+)", out)]
    log(f"debug log after {k} messages with no client: got {len(got)} messages: {got}")
    d.close()

elif mode == "keepalive":
    CAR = "/sys/class/net/enp0s31f6/carrier"
    def carrier():
        try:
            return open(CAR).read().strip() == "1"
        except OSError:
            return False
    if not SRC:
        sys.exit("use --src with a second host address")
    lost = {}
    for p in (board_ports.CONSOLE, board_ports.LOG_DUMP, board_ports.DEBUG_LOG):
        so, r, _ = connect(p, 3, SRC)
        log(f"session from {SRC} to {p}: {r}")
        lost[p] = so
    log("PULL THE CABLE NOW, wait 3-5 s, then plug it in again")
    t_wait = time.time()
    while carrier():
        if time.time() - t_wait > 300:
            sys.exit("no cable pull within 300 s, stop")
        time.sleep(0.05)
    t_pull = time.time(); log("link down")
    while not carrier():
        time.sleep(0.05)
    t_plug = time.time(); log(f"link up after {t_plug - t_pull:.1f} s")
    addrs = subprocess.run(["ip", "-4", "-o", "addr", "show", "enp0s31f6"], capture_output=True, text=True).stdout
    log(f"{SRC} still on the host after the link change: {SRC in addrs}")
    free = {}
    while len(free) < 3 and time.time() - t_pull < 90:
        for p in (board_ports.CONSOLE, board_ports.LOG_DUMP, board_ports.DEBUG_LOG):
            if p in free:
                continue
            so, r, _ = connect(p, 0.5)
            if so:
                free[p] = time.time() - t_pull
                log(f"port {p}: free {free[p]:.1f} s after the cable pull")
                so.close()
        time.sleep(0.5)
    for p in (board_ports.CONSOLE, board_ports.LOG_DUMP, board_ports.DEBUG_LOG):
        if p not in free:
            log(f"port {p}: not free 90 s after the cable pull")

elif mode == "keepalivedump":
    import threading
    CAR = "/sys/class/net/enp0s31f6/carrier"
    def carrier():
        try:
            return open(CAR).read().strip() == "1"
        except OSError:
            return False
    if not SRC:
        sys.exit("use --src with a second host address")
    so, r, _ = connect(board_ports.LOG_DUMP, 3, SRC)
    log(f"session from {SRC} to {board_ports.LOG_DUMP}: {r}")
    if not so:
        sys.exit(1)
    state = {"dumps": 0, "bytes": 0, "stop": False, "t_last": time.time()}
    def dumper():
        # Send dump 1 again each time the last one is complete (294 920 B).
        so.settimeout(1.0)
        while not state["stop"]:
            try:
                so.sendall(b"1\n"); n = 0
                while n < 294920 and not state["stop"]:
                    try:
                        d = so.recv(65536)
                    except socket.timeout:
                        continue
                    if not d:
                        state["stop"] = True; break
                    n += len(d); state["bytes"] += len(d); state["t_last"] = time.time()
                state["dumps"] += 1
            except OSError:
                break
    th = threading.Thread(target=dumper, daemon=True); th.start()
    log("dumps run one after the other. PULL THE CABLE NOW, wait 3-5 s, then plug it in again")
    t_wait = time.time()
    while carrier():
        if time.time() - t_wait > 300:
            state["stop"] = True; sys.exit("no cable pull within 300 s, stop")
        time.sleep(0.05)
    t_pull = time.time()
    log(f"link down; {state['dumps']} dumps complete, last data {1000*(t_pull-state['t_last']):.0f} ms before the pull")
    while not carrier():
        time.sleep(0.05)
    log(f"link up after {time.time() - t_pull:.1f} s")
    addrs = subprocess.run(["ip", "-4", "-o", "addr", "show", "enp0s31f6"], capture_output=True, text=True).stdout
    log(f"{SRC} still on the host after the link change: {SRC in addrs}")
    free = None
    while time.time() - t_pull < 180:
        s2, r2, _ = connect(board_ports.LOG_DUMP, 0.5)
        if s2:
            free = time.time() - t_pull; s2.close(); break
        time.sleep(0.5)
    state["stop"] = True
    log(f"port {board_ports.LOG_DUMP}: " + (f"free {free:.1f} s after the cable pull" if free else "not free 180 s after the cable pull"))

elif mode == "dump":
    import hashlib
    c = str(nums[0]) if nums else "3"
    k = nums[1] if len(nums) > 1 else 3
    for i in range(k):
        s, r, _ = connect(board_ports.LOG_DUMP, 3)
        if not s:
            log(f"dump {c}: connect {r}"); time.sleep(1); continue
        t0 = time.time()
        s.sendall(c.encode() + b"\n")
        data = b""; s.settimeout(2.0)
        try:
            while True:
                d = s.recv(65536)
                if not d:
                    break
                data += d
                t1 = time.time()
        except socket.timeout:
            pass
        except ConnectionResetError:
            pass
        dt = (t1 - t0) if data else 0.0
        log(f"dump {c}: {len(data)} bytes in {dt*1000:.0f} ms ({len(data)/max(dt,1e-6)/1024:.0f} KB/s), "
            f"md5 {hashlib.md5(data).hexdigest()}, starts {data[:24]!r}")
        s.close(); time.sleep(0.5)

else:
    print(__doc__)
