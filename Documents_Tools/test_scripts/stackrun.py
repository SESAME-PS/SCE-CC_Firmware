#!/usr/bin/env python3
"""stackrun.py : worst-case stack test of the CM4 tasks (spec task_stack_sizing, T1-T3).

    stackrun.py run [STEP ...]   run the steps (default: all automatic steps, in sequence)
    stackrun.py read LABEL       only read task-stats and store it as column LABEL
                                 (use it after a manual step: the I2C fault, the cable pull, N5)
    stackrun.py probe tcp|udp    send each datastream request kind alone; read the stack after each
    stackrun.py table            print the table of all stored columns
    stackrun.py new LABEL        start a new record file (logs/LABEL.csv in the current folder); later calls use it
                                 (default: logs/run.csv, with the sizes of the final build)

The high-water mark of a task is the lowest free stack since the boot. It only
goes down. The script reads task-stats (USB console) after each step, so the
step that makes a value lower is the step that causes the worst case.
Start each record from a fresh boot.

Automatic steps:
  S0   the values as found (read the boot values first)
  T1   [DS] TCP 22009: reads, a float parameter write, a register write, a NaN
       write, a read-only write, bad addresses, an unknown type, a system
       command that is refused, a long request (96 records)
  T2a  [DS] UDP 22011: the same requests over UDP
  T3a  USB console: each command with good and bad arguments, and the info page
  T3b  TCP CLI 22008: the same commands
  T3c  debug log 22020 (connect) and log dump 22010 (dumps 1-4)
  T3d  parameter Save and Load (system commands 9 and 8) over datastream.
       CAUTION: it saves into the set of PARAMS_SET. Select a free set first.
  T3e  ADC calibration: system commands 10 and 11 (refused if the conditions are not met)
  T3g  firmware download on 22025: a bad image (wrong magic), then a good image. No apply.
  T3h  ADC:STORE FREEZE / REARM and SDRAM:TEST on the USB console
  T3i  machine states OFF, STANDBY, OFF (system commands 2 and 1). The output stays off.
       It is skipped if the machine is not in OFF.
Step that runs only when you name it:
  T3j  the first ON after the boot (commands 2 and 3), 1 s, then OFF. CAUTION: it switches the
       output ON at the present setpoint and waveform. A task that calculates with floats for
       the first time then needs 34 words more (the FPU registers), so read T3i before T3j.

Commands that the script never sends: FW:APPLY, FW:RESET, FW:ROLLBACK and
system commands 20, 21, 255 (they reset the board); system commands 18 and 19
(they change the ADC chip or its live parameters); system commands 4 to 7 and
12 to 17; the FWT:* and CUT:ARM test commands.
"""

import csv
import json
import math
import os
import re
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = next(p for p in HERE.parents if p.name == "Documents_Tools")
REPO = TOOLS.parent
sys.path.insert(0, str(TOOLS / "scripts"))
import fw_update as fu  # noqa: E402
import make_image  # noqa: E402
import board_ports  # noqa: E402

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
CON = TOOLS / "scripts" / "con.py"
# Records go to logs/ in the current folder: run the script from the spec folder.
LOGS = Path.cwd() / "logs"
CURRENT = LOGS / ".current"          # name of the record file in use
BIN = REPO / "CM4/Release_Combined/SCE-CC_Firmware_CM4.bin"

STACK_LIMIT = 0.25
# Stack size in words of each task. Record files named k0_* are of master 73862b2
# (k0_m512*: the K0 measurement build, datastream stacks 512); the others have the
# sizes of rule TS1 (K2).
MASTER = {
    "IP-task": 384, "EMAC-task": 256, "[DS] TCP": 128, "[DS] UDP": 128,
    "[A] SDCard Logg": 960, "[A] USB CLI": 640, "[A] Flash store": 512,
    "[A] TCP DEBUG C": 512, "[A] TCP CLI": 384, "[A] FW Update": 384,
    "[A] USB Info": 384, "[A] Log Dump": 256, "[A] ADC Cal": 192,
    "[A] ANA Board": 160, "[A] Supervisor": 128, "[A] PS": 128, "[A] LED1": 64, "[A] LED2": 64,
    "Tmr Svc": 128, "IDLE": 64,
}
K2 = dict(MASTER, **{
    "IP-task": 288, "EMAC-task": 128,  # IP-task: misc_issues M35 (224 before)
    "[DS] TCP": 192, "[DS] UDP": 192,
    "[A] SDCard Logg": 608,          # spec rtc_timestamps F4 (576 before)
    "[A] USB CLI": 320, "[A] Flash store": 192,
    "[A] TCP DEBUG C": 128, "[A] TCP CLI": 352, "[A] FW Update": 128,
    "[A] Log Dump": 224, "Tmr Svc": 96,
    "[DS] Stream": 320,              # spec udp_streaming (DS_STREAM_TASK_STACK_SIZE)
    "[A] Machine": 128,              # spec tcp_control_panel 7.12 (96 before)
    "[A] Panel": 384,                # spec tcp_control_panel
    "[A] Machine": 192, "[A] ANA18b": 288, "[A] Flash store": 224,       # spec task_messages: one task for "ADC Cal" and "ANA Board"
})
_name = CURRENT.read_text().strip() if CURRENT.exists() else "run"
SIZES = dict(MASTER) if _name.startswith("k0_") else K2
if "m512" in _name:
    SIZES["[DS] TCP"] = SIZES["[DS] UDP"] = 512

# Datastream message types and replies (datastream.h)
SYS, RREG, WREG, RPAR, WPAR, CTRL, RSYS = 0, 1, 2, 3, 4, 5, 6
P_FLOAT = 12                         # I_PS_INTERLOCK_VAL, a float parameter
REG_F = "WAVEFORM_AMPLITUDE"         # a float register that a client can write
RO_REG = "FIRMWARE_VERSION"          # a read-only register


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


# ---- USB console ------------------------------------------------------------
def usb(lines, wait=3.0):
    """Send lines on the USB console (con.py). Return the reply text."""
    r = subprocess.run([sys.executable, str(CON), "-t", str(wait), *lines],
                       capture_output=True, text=True, timeout=60 + 10 * len(lines))
    return r.stdout


TS_RE = re.compile(r"^(\S.{0,14}?)\s*\t\S\t\d+\t(\d+)\t", re.M)


def task_stats():
    """Read task-stats. Return {task name: min free words}."""
    for _ in range(3):
        out = usb(["task-stats"], 3.0)
        marks = {m.group(1).strip(): int(m.group(2)) for m in TS_RE.finditer(out)}
        if len(marks) >= 10:
            return marks
        time.sleep(2)
    raise RuntimeError("no task-stats answer:\n" + out)


# ---- Records ----------------------------------------------------------------
def record_file():
    name = CURRENT.read_text().strip() if CURRENT.exists() else "run"
    return LOGS / f"{name}.csv"


def store(label):
    """Read task-stats and append it as column `label` of the record file."""
    marks = task_stats()
    f = record_file()
    new = not f.exists()
    with f.open("a", newline="") as fh:
        w = csv.writer(fh)
        if new:
            w.writerow(["time", "step", "task", "min_free_words"])
        t = time.strftime("%Y-%m-%d %H:%M:%S")
        for task, free in marks.items():
            w.writerow([t, label, task, free])
    low = {k: v for k, v in marks.items() if k in SIZES and v < STACK_LIMIT * SIZES[k]}
    log(f"stored {label}: {len(marks)} tasks; below 25 %: {low or 'none'}")
    return marks


def table():
    f = record_file()
    rows = list(csv.DictReader(f.open()))
    steps = list(dict.fromkeys(r["step"] for r in rows))
    tasks = list(dict.fromkeys(r["task"] for r in rows))
    v = {(r["step"], r["task"]): int(r["min_free_words"]) for r in rows}
    print(f"# {f.name}")
    print(f"{'task':16s} {'size':>5s} " + " ".join(f"{s:>6s}" for s in steps) + "   worst  used  free%  by")
    for t in sorted(tasks, key=lambda t: -SIZES.get(t, 0)):
        col = [v.get((s, t)) for s in steps]
        known = [(c, s) for c, s in zip(col, steps) if c is not None]
        worst = min(c for c, _ in known)
        # The first step at which the value reached its lowest point.
        by = next(s for c, s in known if c == worst)
        size = SIZES.get(t, 0)
        pct = f"{100 * worst / size:5.1f}" if size else "    ?"
        flag = " LOW" if size and worst < STACK_LIMIT * size else ""
        print(f"{t:16s} {size:5d} " + " ".join(f"{c if c is not None else '-':>6}" for c in col)
              + f"   {worst:5d} {size - worst:5d} {pct}  {by}{flag}")


# ---- Datastream -------------------------------------------------------------
def f2u(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def u2f(x):
    return struct.unpack("<f", struct.pack("<I", x))[0]


def rec(kind, addr, value=0):
    return struct.pack("<HHI", kind, addr, value)


class DsTcp:
    def __init__(self):
        self.s = socket.create_connection((IP, board_ports.DS_TCP), 5)

    def tx(self, kind, addr, value=0):
        self.s.sendall(rec(kind, addr, value))
        return struct.unpack("<hHI", self._recv(8))

    def many(self, records):
        """Send many records in one segment; read one reply for each."""
        self.s.sendall(b"".join(records))
        return self._recv(8 * len(records))

    def raw(self, data):
        """Send bytes; read what comes back in 0.5 s."""
        self.s.sendall(data)
        self.s.settimeout(0.5)
        out = b""
        try:
            while True:
                d = self.s.recv(4096)
                if not d:
                    break
                out += d
        except socket.timeout:
            pass
        self.s.settimeout(5)
        return out

    def _recv(self, n):
        out = b""
        while len(out) < n:
            d = self.s.recv(n - len(out))
            if not d:
                raise ConnectionError("datastream closed")
            out += d
        return out

    def close(self):
        self.s.close()


class DsUdp:
    def __init__(self):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.settimeout(1.0)

    def tx(self, kind, addr, value=0):
        self.s.sendto(rec(kind, addr, value), (IP, board_ports.DS_UDP))
        return struct.unpack("<hHI", self.s.recv(2048)[:8])

    def many(self, records):
        self.s.sendto(b"".join(records), (IP, board_ports.DS_UDP))
        return self.s.recv(4096)

    def raw(self, data):
        self.s.sendto(data, (IP, board_ports.DS_UDP))
        try:
            return self.s.recv(4096)
        except socket.timeout:
            return b""

    def close(self):
        self.s.close()


def ds_paths(ds, name):
    """All request kinds on one datastream link. Each changed value is written back."""
    reg = fu.register_index(REG_F)
    ro = fu.register_index(RO_REG)
    res = []
    res.append(("control", ds.tx(CTRL, 0, 1)[0]))
    for a in (0, 1, reg, 200, 9999):                      # good and bad register addresses
        res.append((f"rreg {a}", ds.tx(RREG, a)[0]))
    for a in (0, P_FLOAT, 9999):                          # good and bad parameter addresses
        res.append((f"rpar {a}", ds.tx(RPAR, a)[0]))
    for a in (0, 1, 9999):                                # library system registers
        res.append((f"rsys {a}", ds.tx(RSYS, a)[0]))
    p0 = ds.tx(RPAR, P_FLOAT)[2]
    res.append(("wpar float", ds.tx(WPAR, P_FLOAT, f2u(u2f(p0) + 1.0))[0]))   # the T1 case
    res.append(("wpar back", ds.tx(WPAR, P_FLOAT, p0)[0]))
    res.append(("wpar NaN", ds.tx(WPAR, P_FLOAT, f2u(math.nan))[0]))
    res.append(("wpar bad addr", ds.tx(WPAR, 9999, 1)[0]))
    r0 = ds.tx(RREG, reg)[2]
    res.append(("wreg float", ds.tx(WREG, reg, f2u(0.25 if u2f(r0) != 0.25 else 0.5))[0]))
    res.append(("wreg back", ds.tx(WREG, reg, r0)[0]))
    res.append(("wreg inf", ds.tx(WREG, reg, f2u(math.inf))[0]))
    res.append(("wreg RO", ds.tx(WREG, ro, 3)[0]))
    res.append(("wreg bad addr", ds.tx(WREG, 9999, 1)[0]))
    res.append(("wsys", ds.tx(7, 0, 1)[0]))
    res.append(("sys refused", ds.tx(SYS, 99)[0]))      # unknown system command
    res.append(("type 100", ds.tx(100, 0)[0]))          # unknown type
    n = len(ds.many([rec(RREG, a) for a in range(96)]))  # the longest request
    res.append(("96 reads", n))
    res.append(("short packet", len(ds.raw(b"\x01\x00\x05"))))
    log(f"{name}: " + ", ".join(f"{k}={v}" for k, v in res))


def step_T1():
    ds = DsTcp()
    ds_paths(ds, "DS TCP")
    ds.close()


def step_T2a():
    ds = DsUdp()
    ds_paths(ds, "DS UDP")
    ds.close()


# ---- Consoles ---------------------------------------------------------------
def console_lines():
    """The console commands. Each good write puts the value back that it read first."""
    reg = fu.register_index(REG_F)
    ds = DsTcp()
    r0 = u2f(ds.tx(RREG, reg)[2])
    p0 = u2f(ds.tx(RPAR, P_FLOAT)[2])
    ds.close()
    return [
        "help", "task-stats", "sys-stats", "ip-config", "net-stats", "NET:STAT",
        "PARS:LIST", 'PARS:NAME 9 "x"', 'PARS:NAME 1 "' + "x" * 32 + '"',
        "STATE:GENERAL", "STATE:GENERAL:S", "STATE:HISTORY", "STATE:HISTORY 40", "FW:STATUS", "ADC:STORE",
        "ADC:R 1", "ADC:R 8", "ADC:R 0", "ADC:R 99",
        "REG:R 0 i", f"REG:R {reg} f", "REG:R 9999 i", "REG:R 1",
        "PAR:R 0 i", f"PAR:R {P_FLOAT} f", "PAR:R 9999 f",
        "CONTROL",
        f"REG:W {reg} 0.5 f", f"REG:W {reg} {r0:.9g} f", f"REG:W {reg} nan f", "REG:W 9999 1 i",
        f"PAR:W {P_FLOAT} {p0 + 1.0:.9g} f", f"PAR:W {P_FLOAT} {p0:.9g} f", f"PAR:W {P_FLOAT} nan f",
        "PAR:W 9999 1 i", "PAR:W 1",
        "SYS:COM 99",
        "no-such-command", "x" * 200,
    ]


def step_T3a():
    out = usb(console_lines(), 3.0)
    log(f"USB console: {len(out)} characters of reply")
    # The info page: an empty line starts it, a second one stops it.
    usb([""], 6.0)
    usb([""], 1.0)


class TcpCli:
    def __init__(self, port=board_ports.CONSOLE):
        self.s = socket.create_connection((IP, port), 5)
        self.read(1.0)

    def read(self, t):
        self.s.settimeout(t)
        out = b""
        try:
            while True:
                d = self.s.recv(4096)
                if not d:
                    break
                out += d
        except socket.timeout:
            pass
        return out

    def cmd(self, line, t=1.0):
        self.s.sendall(line.encode() + b"\r\n")
        return self.read(t)


def step_T3b():
    c = TcpCli()
    n = 0
    for line in console_lines() + ["debug-test 3"]:
        n += len(c.cmd(line, 1.5 if "stats" in line or line == "help" else 0.7))
    c.s.sendall(b"quit\r\n")
    c.s.close()
    log(f"TCP CLI: {n} bytes of reply")


def step_T3c():
    d = TcpCli(board_ports.DEBUG_LOG)                     # the debug log; it sends what the firmware logs
    c = TcpCli()
    c.cmd("debug-test 3")
    log(f"debug log: {len(d.read(2.0))} bytes")
    c.s.close()
    d.s.close()
    for k in (1, 2, 3, 4):
        s = socket.create_connection((IP, board_ports.LOG_DUMP), 5)
        s.sendall(f"{k}\n".encode())
        s.settimeout(2.0)
        n = 0
        try:
            while True:
                b = s.recv(65536)
                if not b:
                    break
                n += len(b)
        except socket.timeout:
            pass
        s.close()
        log(f"log dump {k}: {n} bytes")


def wait_reg(ds, name, busy, timeout):
    """Read register `name` until it is not `busy`. Return the last value."""
    a = fu.register_index(name)
    end = time.time() + timeout
    v = ds.tx(RREG, a)[2]
    while v == busy and time.time() < end:
        time.sleep(0.3)
        v = ds.tx(RREG, a)[2]
    return v


def step_T3d():
    ds = DsTcp()
    ds.tx(CTRL, 0, 1)
    st = ds.tx(SYS, 9)[0]
    time.sleep(0.5)
    v = wait_reg(ds, "PARAMS_STORE_STATUS", 1, 20)
    log(f"save: reply {st}, PARAMS_STORE_STATUS {v}")
    st = ds.tx(SYS, 8)[0]
    time.sleep(0.5)
    v = wait_reg(ds, "PARAMS_STORE_STATUS", 1, 20)
    log(f"load: reply {st}, PARAMS_STORE_STATUS {v}")
    ds.close()


def step_T3e():
    ds = DsTcp()
    ds.tx(CTRL, 0, 1)
    for cmd in (10, 11):
        st = ds.tx(SYS, cmd)[0]
        time.sleep(0.5)
        v = wait_reg(ds, "ADC_CAL_STATUS", 1, 30)
        log(f"calibration {cmd}: reply {st}, ADC_CAL_STATUS {v}")
    ds.close()


def step_T3g():
    # A good image of the build in CM4/Release_Combined (no file is written).
    data = make_image.build_image(BIN.read_bytes(),
                                  make_image.firmware_version())
    bad = b"\x00\x00\x00\x00" + data[4:]
    r = fu.send_image(IP, bad)
    log(f"bad image: {r}")
    time.sleep(2)
    r = fu.send_image(IP, data)
    log(f"good image: {r}")


def step_T3h():
    out = usb(["ADC:STORE FREEZE", "ADC:STORE", "ADC:STORE REARM", "ADC:STORE"], 3.0)
    log(f"ADC:STORE: {len(out)} characters")
    out = usb(["SDRAM:TEST"], 20.0)
    log("SDRAM:TEST: " + " ".join(out.split())[-120:])


def probe_requests():
    """(label, records) of each datastream request kind, one at a time."""
    reg = fu.register_index(REG_F)
    ro = fu.register_index(RO_REG)
    return [
        ("control", [rec(CTRL, 0, 1)]),
        ("rreg", [rec(RREG, reg)]), ("rreg bad", [rec(RREG, 9999)]),
        ("rpar", [rec(RPAR, P_FLOAT)]), ("rpar bad", [rec(RPAR, 9999)]),
        ("rsys", [rec(RSYS, 0)]),
        ("wreg float", None), ("wreg inf", [rec(WREG, reg, f2u(math.inf))]),
        ("wreg RO", [rec(WREG, ro, 3)]), ("wreg bad", [rec(WREG, 9999, 1)]),
        ("wpar float", None), ("wpar NaN", [rec(WPAR, P_FLOAT, f2u(math.nan))]),
        ("wpar bad", [rec(WPAR, 9999, 1)]), ("wsys", [rec(7, 0, 1)]),
        ("sys refused", [rec(SYS, 99)]), ("type 100", [rec(100, 0)]),
        ("96 reads", [rec(RREG, a) for a in range(96)]),
    ]


def probe(link):
    """Send each request kind alone on `link` (tcp or udp). Read the stack of the
    two datastream tasks after each one. Start from a fresh boot."""
    task = "[DS] TCP" if link == "tcp" else "[DS] UDP"
    reg = fu.register_index(REG_F)
    last = task_stats()[task]
    log(f"probe {link}: {task} start {last}")
    for label, records in probe_requests():
        ds = DsTcp() if link == "tcp" else DsUdp()
        ds.tx(CTRL, 0, 1)
        if label == "wreg float":           # a good write, then the old value back
            r0 = ds.tx(RREG, reg)[2]
            ds.tx(WREG, reg, f2u(0.25 if u2f(r0) != 0.25 else 0.5)); ds.tx(WREG, reg, r0)
        elif label == "wpar float":
            p0 = ds.tx(RPAR, P_FLOAT)[2]
            ds.tx(WPAR, P_FLOAT, f2u(u2f(p0) + 1.0)); ds.tx(WPAR, P_FLOAT, p0)
        elif len(records) == 1:
            ds.tx(*struct.unpack("<HHI", records[0]))
        else:
            ds.many(records)
        ds.close()
        now = task_stats()[task]
        log(f"probe {link}: {label:12s} {task} {now:4d}{'  <- lower' if now < last else ''}")
        last = now


def machine_steps(commands):
    """Send the state commands from OFF, and always end in OFF."""
    ds = DsTcp()
    state = fu.register_index("MACHINE_STATE")
    if ds.tx(RREG, state)[2] != 0:
        ds.close()
        raise RuntimeError("the machine is not in OFF: the step is skipped")
    ds.tx(CTRL, 0, 1)
    try:
        log("setpoint %.3f V, WAVEFORM_MODE %d" % (u2f(ds.tx(RREG, fu.register_index("V_PS_SETPOINT"))[2]),
                                                    ds.tx(RREG, fu.register_index("WAVEFORM_MODE"))[2]))
        for c in commands:
            status = ds.tx(SYS, c)[0]
            time.sleep(1)
            log(f"command {c}: status {status}, state {ds.tx(RREG, state)[2]}")
    finally:
        ds.tx(SYS, 1)
        time.sleep(0.3)
        log(f"end: state {ds.tx(RREG, state)[2]}")
        ds.close()


def step_T3i():
    machine_steps([2])


def step_T3j():
    machine_steps([2, 3])


ONLY_NAMED = ("T3j",)        # not in the default run: the step switches the output ON
STEPS = {
    "S0": None, "T1": step_T1, "T2a": step_T2a, "T3a": step_T3a, "T3b": step_T3b,
    "T3c": step_T3c, "T3d": step_T3d, "T3e": step_T3e, "T3g": step_T3g, "T3h": step_T3h, "T3i": step_T3i,
    "T3j": step_T3j,
}


def main():
    a = sys.argv[1:]
    LOGS.mkdir(exist_ok=True)
    if not a or a[0] == "table":
        table()
    elif a[0] == "new":
        CURRENT.write_text(a[1])
        log(f"record file {record_file()}")
    elif a[0] == "read":
        store(a[1])
    elif a[0] == "probe":
        probe(a[1])
    elif a[0] == "run":
        for name in a[1:] or [n for n in STEPS if n not in ONLY_NAMED]:
            fn = STEPS[name]
            log(f"--- step {name}")
            if fn:
                try:
                    fn()
                except Exception as e:   # record the step anyway; the error is in the log
                    log(f"step {name}: error {e!r}")
            store(name)
        table()
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
