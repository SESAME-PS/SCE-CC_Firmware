#!/usr/bin/env python3
"""check_interfaces.py [IP] : does each network interface of the board answer on its port?

The ports come from scripts/board_ports.py (the firmware headers). Each interface must give its own type of
reply, so that a different service on the port is a failure. It also checks that the TCP numbers of firmware 0.3
and older are refused (not with DS_OLD_PORTS=1). It takes about 5 s, once, with one client on each port.
No register, parameter or flash write, and no control. The firmware update gets a header of 64 zero bytes, which
the board refuses (BAD_MAGIC): do not run it during an update. A session of another client from this computer on
the console, the panel or the debug log ends. The record goes into logs/.
"""
import os, socket, struct, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
sys.path.insert(0, os.path.join(HERE, "..", "..", "CM4/Middlewares/Third_Party/datastream/tools"))
import board_ports as bp  # noqa: E402
import test_stream  # noqa: E402

IP = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("DS_BOARD_IP", "10.1.22.208")


def tcp(port, send=b"", until=None, size=0, wait=3.0):
    """Connect, send, and read until the text, the size or the time limit."""
    with socket.create_connection((IP, port), 3) as s:
        if send:
            s.sendall(send)
        d, end = b"", time.monotonic() + wait
        while time.monotonic() < end and not (until and until in d) and not (size and len(d) >= size):
            s.settimeout(max(0.05, end - time.monotonic()))
            try:
                part = s.recv(4096)
            except (TimeoutError, ConnectionResetError):
                break
            if not part:
                break
            d += part
        return d


def udp(port, send):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(1)
        for _ in range(3):
            s.sendto(send, (IP, port))
            try:
                d, a = s.recvfrom(2048)
                if a == (IP, port):
                    return d
            except TimeoutError:
                pass
    return b""


def text(port, send, want):
    d = tcp(port, send, until=want)
    return want in d, repr(d[:40])


def register(d):
    """The reply to a read of register 0: 8 bytes with a status above 0."""
    ok = len(d) == 8 and struct.unpack("<h", d[:2])[0] > 0
    return ok, "register 0 read" if ok else repr(d[:16])


def discovery(port):
    d = udp(port, struct.pack("<IB", 0xDEADBEEF, 1))
    if len(d) < 44:
        return False, repr(d[:16])
    f = struct.unpack("<IBBHIIHH6s2s16s", d[:44])
    ports = "it gives TCP %d, UDP %d, name %s" % (f[6], f[7], f[10].split(b"\0")[0].decode(errors="replace"))
    return (f[0], f[1], f[6], f[7]) == (0xDEADBEEF, 2, bp.DS_TCP, bp.DS_UDP), ports


def update(port):
    d = tcp(port, bytes(64), size=8)
    ok = len(d) >= 8 and struct.unpack("<HHI", d[:8])[:2] == (1, 1)     # header reply, BAD_MAGIC
    return ok, "a bad header is refused" if ok else repr(d[:16])


def stream(port):
    r = test_stream.StreamClient(IP, port).status()
    return r["status"] == "OK", "STATUS " + r["status"]


READ = struct.pack("<HHI", 1, 0, 0)
CHECKS = [
    ("CONSOLE", "Text console", lambda p: text(p, b"", b"command server")),
    ("DS_TCP", "Datastream TCP", lambda p: register(tcp(p, READ, size=8))),
    ("LOG_DUMP", "Log dump", lambda p: text(p, b"?\n", b"COMMAND ERROR")),
    ("DS_UDP", "Datastream UDP", lambda p: register(udp(p, READ))),
    ("DS_UDP", "Discovery", discovery),
    ("STREAM", "Data stream", stream),
    ("DEBUG_LOG", "Debug log", lambda p: text(p, b"", b"debug output")),
    ("FW_UPDATE", "Firmware update", update),
    ("PANEL", "Control panel", lambda p: text(p, b"", b"\xff\xfb\x01\xff\xfb\x03")),
]


def main():
    os.makedirs("logs", exist_ok=True)
    failed = 0
    with open(time.strftime("logs/check_interfaces_%Y%m%d_%H%M%S.txt"), "w") as f:
        def out(ok, what, detail):
            nonlocal failed
            failed += not ok
            line = "%s  %-34s %s" % ("PASS" if ok else "FAIL", what, detail)
            print(line, flush=True)
            f.write(line + "\n")
        f.write("# check_interfaces.py %s, %s\n" % (IP, time.strftime("%Y-%m-%d %H:%M:%S")))
        for key, name, test in CHECKS:
            try:
                ok, detail = test(bp.PORTS[key])
            except Exception as e:              # a refused or silent port is a failure, not a stop
                ok, detail = False, "%s: %s" % (type(e).__name__, e)
            out(ok, "%s %d %s" % (bp.SERVICES[key][0], bp.PORTS[key], name), detail)
        old = [] if bp.OLD else sorted(v[4] for v in bp.SERVICES.values() if v[0] == "TCP")
        for port in old:
            try:
                socket.create_connection((IP, port), 2).close()
                out(False, "TCP %d old number" % port, "open")
            except ConnectionRefusedError:
                out(True, "TCP %d old number" % port, "refused")
            except OSError as e:
                out(False, "TCP %d old number" % port, type(e).__name__)
        end = "%d checks failed" % failed
        print(end); f.write(end + "\n")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
