#!/usr/bin/env python3
"""t1_keys.py state | keys : test T1 of the spec tcp_control_panel, on the TCP CLI (port 2008).

Read-only: it never sends CONTROL, a write, a system command or an empty line.
  state  the build, the machine state and the crash count; exit code 1 if not OFF or not 4 crashes
  keys   an arrow key, Tab and telnet options before "help"; what does the CLI do?
The board IP is DS_BOARD_IP (default 10.1.22.208). Run it from the spec folder and add the output to logs/."""
import os, socket, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../scripts"))
from fw_update import register_index

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
s = socket.create_connection((IP, 2008), timeout=3)


def read(quiet=0.6):
    """All data until nothing comes for `quiet` seconds."""
    s.settimeout(quiet)
    out = b""
    try:
        while True:
            d = s.recv(8192)
            if not d:
                break
            out += d
    except socket.timeout:
        pass
    return out


def cmd(data):
    s.sendall(data + b"\r\n")
    return read()


def show(raw):
    print(raw.decode(errors="replace").strip())


print(time.strftime("%Y-%m-%d %H:%M:%S"), sys.argv[1:], IP)
read()
ok = True
if sys.argv[1:] == ["state"]:
    val = {}
    for n in ("MACHINE_STATE", "REGULATOR_STATE", "INTERLOCKS", "WARNINGS", "FW_ACTIVE_BANK", "CRASH_COUNT"):
        r = cmd(b"REG:R %d i" % register_index(n)).decode(errors="replace").strip()
        val[n] = r
        print(f"{n} = {r}")
    print("PARS:NAME in help:", b"PARS:NAME" in cmd(b"help"))
    for a in (124, 125, 131):
        print(f"parameter word {a}:", cmd(b"PAR:R %d f" % a).decode(errors="replace").strip())
    show(cmd(b"STATE:GENERAL:S"))
    ok = val["CRASH_COUNT"] == "4" and b"Machine:    OFF" in cmd(b"STATE:GENERAL:S")
    print("STATE OK" if ok else "STOP: the state is not as expected")
elif sys.argv[1:] == ["keys"]:
    ref = cmd(b"help")
    print(f"help alone: {len(ref)} bytes")
    for name, raw in (("Up arrow (1B 5B 41)", b"\x1b[A"), ("Right arrow (1B 5B 43)", b"\x1b[C"), ("Tab (09)", b"\t"),
                      ("Esc (1B)", b"\x1b"), ("telnet window size (FF FA 1F 00 50 00 18 FF F0)", b"\xff\xfa\x1f\x00P\x00\x18\xff\xf0")):
        s.sendall(raw)
        alone = read()                       # does the key alone give an answer?
        r = cmd(b"help")
        print(f"{name}: key alone -> {len(alone)} bytes; then help -> {len(r)} bytes,",
              "the same list" if r == ref else repr(r[:70]))
else:
    sys.exit(__doc__)
s.sendall(b"quit\r\n")
s.close()
sys.exit(0 if ok else 1)
