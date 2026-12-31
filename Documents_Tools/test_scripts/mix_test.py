#!/usr/bin/env python3
"""mix_test.py SECONDS|compare [SEED] --on-approved : commands from four clients, mixed (spec task_messages, T9). A board with the ANA board.

The clients are datastream TCP, datastream UDP, the TCP console and the control panel. One after the other takes the
write control and gives 2 to 6 random commands: OFF, STANDBY, ON, soft interlock, Reset, a setpoint of 0.5 to 1.0 V, a
sine of 0.7 to 0.9 V. Two more clients read registers all the time. After each command the script waits for the correct
state (0.3 s at most), and in ON for the correct V_PS. At the end it compares CRASH_COUNT and the counters of sys-stats.
Before the mix, in ON at 1.0 V: a lower V_PS_SETPOINT_MAX and a changed INTERLOCKS_MASK must get to CM7 (live, written back).
Before, in and after the mix it compares each setting in the shared memory with its register or parameter. The ST-LINK reads
the shared memory with no halt.
"compare" only reads and compares the settings (no command, no write, no ON; it needs no --on-approved). Use it after a start.
CAUTION: it switches the output ON many times, at 1.0 V at most. Use --on-approved only after the user said yes. It does
the operator Reset. No Save. It ends in OFF, with the old setpoint and waveform.
Run it from the spec folder: logs/mb_test_mix_<date>.txt. Exit 1 when a check fails."""
import glob, os, random, re, signal, socket, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path
from types import SimpleNamespace
sys.path.insert(0, str(Path(__file__).resolve().parent))
ARG = [a for a in sys.argv[1:] if a != "--on-approved"]
if not ARG or ("--on-approved" not in sys.argv and ARG[0] != "compare"):
    sys.exit(__doc__)
SECONDS, SEED = 0.0 if ARG[0] == "compare" else float(ARG[0]), int(ARG[1]) if len(ARG) > 1 else int(time.time())
sys.argv = ["mb_test.py", "mix"]
os.environ["DS_UDP"] = "1"            # the board serves one datastream TCP client: that is the client "TCP"
import mb_test as mb                  # noqa: E402
import panel_test as pt               # noqa: E402
from swd_probe import SIM, UID, swd    # noqa: E402  (mb_test put scripts/ in the path)
signal.signal(signal.SIGTERM, lambda *_: sys.exit("stopped"))
rnd, ports = random.Random(SEED), mb.board_ports
WAVE = ("WAVEFORM_MODE", "WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY")
bits = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
number = lambda w: struct.unpack("<f", struct.pack("<I", w))[0]


class Ds:
    def __init__(self, udp):
        self.name = "UDP" if udp else "TCP"
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
        self.s.settimeout(3)
        self.s.connect((mb.HOST, ports.DS_UDP if udp else ports.DS_TCP))

    def tx(self, t, a, v=0):
        self.s.sendall(struct.pack("<HHI", t, a, v))
        return struct.unpack("<hHI", self.s.recv(8))

    def reg(self, name):
        return self.tx(1, mb.REG[name])[2]

    def take(self):
        return self.tx(5, 0, 1)[0] > 0

    def command(self, n):
        return self.tx(0, n)[0] == 0

    def write(self, name, value):
        return self.tx(2, mb.REG[name], value)[0] > 0


class Console:
    name = "console"

    def __init__(self):
        self.s = socket.create_connection((mb.HOST, ports.CONSOLE), 3)
        time.sleep(0.3)
        self.s.recv(4096)

    def ask(self, line, until=b"OK|ERROR", seconds=2):
        self.s.sendall(line.encode() + b"\r\n")
        text, end = b"", time.time() + seconds
        self.s.settimeout(seconds)
        while not re.search(until, text) and time.time() < end:
            text += self.s.recv(4096)
        time.sleep(0.01)
        return text.decode(errors="replace")

    def take(self):
        return "ERROR" not in self.ask("CONTROL TAKE")

    def command(self, n):
        return "ERROR" not in self.ask(f"SYS:COM {n}")

    def write(self, name, value):
        text = f"{number(value):.6f} f" if name != "WAVEFORM_MODE" else f"{value} i"
        return "ERROR" not in self.ask(f"REG:W {mb.REG[name]} {text}")


class Panel:
    name = "panel"

    def __init__(self):
        self.p = pt.connect(SimpleNamespace(ip=mb.HOST, port=ports.PANEL))

    def take(self):
        self.p.read(0.6)
        if "Release control" in self.p.text():
            return True
        pt.go(self.p, "Take control")
        return pt.take(self.p)

    def command(self, n):
        control = {v: k for k, v in pt.CONTROLS.items()}[n]
        text = pt.push(self.p, control)[1]
        return not re.search("refused|not permitted|not in control", text, re.I)

    def write(self, name, value):
        if name != "V_PS_SETPOINT":
            return None
        pt.go(self.p, "Setpoint")
        self.p.key(b"\r", 0.3)
        self.p.send(f"{number(value):.3f}".encode())
        self.p.read(0.2)
        self.p.key(b"\r", 0.3)
        return "written" in pt.message(self.p) or "nothing is written" in pt.message(self.p)


def reader(name, stop, count):
    c = Ds(True)            # the TCP port serves one client only
    while not stop.is_set():
        try:
            c.tx(1, rnd_reader.randrange(len(mb.REG)))
            count[name] += 1
        except TimeoutError:
            count["lost replies"] += 1
        time.sleep(0.002)


SETTINGS = {"vout_setpoint": "V_PS_SETPOINT", "kp": "KP", "ki": "KI", "feedforward_gain": "FEEDFORWARD_GAIN", "waveform_mode": "WAVEFORM_MODE",
            "waveform_amplitude": "WAVEFORM_AMPLITUDE", "waveform_offset": "WAVEFORM_OFFSET", "waveform_frequency": "WAVEFORM_FREQUENCY",
            "waveform_phase": "WAVEFORM_PHASE", "vout_setpoint_max": "V_PS_SETPOINT_MAX", "vout_setpoint_min": "V_PS_SETPOINT_MIN",
            "signal_tolerance": "V_PS_SIGNAL_TOLERANCE", "feedback_filter_divisor": "FEEDBACK_FILTER_DIVIDER", "adc_offset": "ADC_OFFSET", "adc_gain": "ADC_GAIN"}




def offsets():
    """The word offset of each setting and the size of shared_data_t, from the C compiler of this computer."""
    code = '#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n#include "shared_data.h"\nint main(void) {\n'
    code += "".join(f'printf("{n} %u\\n", (unsigned)offsetof(shared_data_t, {n}));\n' for n in SETTINGS) + 'printf("size %u\\n", (unsigned)sizeof(shared_data_t)); }\n'
    with tempfile.TemporaryDirectory() as d:
        subprocess.run(["gcc", "-w", "-x", "c", "-", "-I", f"{mb.ROOT}/Common/header", "-o", f"{d}/offsets"], input=code, text=True, check=True)
        out = subprocess.run([f"{d}/offsets"], capture_output=True, text=True, check=True).stdout
    return {n: int(v) // 4 for n, v in (x.split() for x in out.splitlines())}


FIELDS = offsets()
SIZE = FIELDS["size"]


def shared():
    words = swd("-r32", "0x2405F000", str(4 * SIZE))
    if len(words) < SIZE:
        sys.exit(f"the debug probe read {len(words)} of {SIZE} words")
    return words


def compare():
    """Names of the settings that are different in the shared memory. Call it when no client writes."""
    words, wrong = shared(), []
    for field, name in SETTINGS.items():
        kind, index = (1, mb.REG[name]) if name in mb.REG and name not in ("KP", "KI") else (3, mb.PAR[name])
        for i in range(8 if field.startswith("adc_") else 1):
            want = look.tx(kind, index + i)[2]
            if field == "signal_tolerance" and not look.tx(3, mb.PAR["INTERLOCKS_MASK"])[2] >> 26 & 1:
                want = 0
            if words[FIELDS[field] + i] != want:
                wrong.append(f"{field}[{i}] 0x{words[FIELDS[field] + i]:X}, not 0x{want:X}")
    return wrong


rnd_reader = random.Random(1)
look = Ds(True)
v_ps = lambda: number(look.reg("V_PS_MEAS"))
if ARG[0] == "compare":
    mb.check(f"{len(SETTINGS)} settings, no write by this script: different in the shared memory: {compare()}", not compare())
    sys.exit(bool(mb.fails))


def wait(test, seconds=0.3):
    end = time.time() + seconds
    while time.time() < end:
        if test():
            return True
    return test()


def counters(console):
    found = re.search(r"Task Messages:\s+refused ([^\r\n]*)", console.ask("sys-stats", rb"Task Messages:[^\r\n]*\r\n", 5))
    return [int(x) for x in re.findall(r"\d+", found[1])] if found else None


ranges = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)]
link = number(look.reg("V_DC_LINK"))
print(f"# mix_test {SECONDS:.0f} s, seed {SEED}, {time.strftime('%Y-%m-%d %H:%M:%S')}: DC link {link:.3f} V, V_PS {v_ps():.4f} V, range codes {ranges}, {mb.line()}")
if (ranges != [9, 9] and not SIM) or abs(v_ps()) > 0.05 or not 5.5 < link < 6.5 or mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("WAVEFORM_MODE"):
    sys.exit("no ON: wrong range, V_PS not near 0 V, wrong DC link, or not in OFF")
old = {n: look.reg(n) for n in WAVE + ("V_PS_SETPOINT",)}
udp, console = Ds(True), Console()
clients = [Ds(False), udp, console, Panel()]
stop, count, done, bad = threading.Event(), {"UDP 1": 0, "UDP 2": 0, "lost replies": 0}, {}, 0
crashes, first, setpoint, wave, state = mb.reg("CRASH_COUNT"), counters(console), 1.0, False, 0
print("counters at the start:", first)
threads = [threading.Thread(target=reader, args=(u, stop, count), daemon=True) for u in ("UDP 1", "UDP 2")]


def fail(text):
    global bad
    bad += 1
    print(f"FAIL {time.strftime('%H:%M:%S')} {text}: {mb.line()}, V_PS {v_ps():.3f} V")


def follows():
    v = v_ps()
    return 0.6 < v < 1.0 if wave else abs(v - setpoint) < 0.05


def step(c):
    """One random command that is correct in this state, and the check of its result."""
    global state, setpoint, wave
    action = rnd.choice({0: ["STANDBY", "STANDBY", "soft", "setpoint"], 3: ["ON", "ON", "ON", "OFF", "soft", "setpoint", "wave"],
                         4: ["STANDBY", "OFF", "soft", "setpoint", "setpoint", "wave", "wave"], 20: ["Reset"]}[state])
    if action == "wave" and c.name == "panel":
        action = "setpoint"
    if action == "setpoint":
        value = round(rnd.uniform(0.5, 1.0), 3)
        ok = c.write("V_PS_SETPOINT", bits(value))
        setpoint = value
    elif action == "wave":
        ok = c.write("WAVEFORM_MODE", 0) if wave else all([c.write("WAVEFORM_AMPLITUDE", bits(0.1)), c.write("WAVEFORM_OFFSET", bits(0.8)),
                                                          c.write("WAVEFORM_FREQUENCY", bits(5.0)), c.write("WAVEFORM_MODE", 1)])
        wave = not wave
    else:
        n, state = {"OFF": (1, 0), "STANDBY": (2, 3), "ON": (3, 4), "soft": (4, 20), "Reset": (5, 0)}[action]
        if n == 3 and not wait(lambda: look.reg("PS_STATE") == 1):
            fail("the PS task is not READY before ON")
        ok = c.command(n)
    done[c.name, action] = done.get((c.name, action), 0) + 1
    if not ok:
        fail(f"{c.name}: {action} got no OK")
    if not wait(lambda: look.reg("MACHINE_STATE") == state):
        fail(f"{c.name}: {action}, the state must be {mb.STATES[state]}")
        state = look.reg("MACHINE_STATE")
    if state == 4 and not wait(follows):
        fail(f"{c.name}: {action}, V_PS must be {'the sine' if wave else setpoint}")
    if state != 4 and not wait(lambda: look.reg("PS_STATUS") & 3 == 0):
        fail(f"{c.name}: {action}, the outputs must be off")
    if state != 20 and look.reg("INTERLOCKS"):
        fail(f"{c.name}: {action}, an interlock came")
        state = look.reg("MACHINE_STATE")


try:
    udp.take()
    for n, x in (("WAVEFORM_MODE", 0), ("V_PS_SETPOINT", bits(setpoint))):
        udp.write(n, x)
    # A limit and the mask get to CM7 with the output on
    udp.command(2)
    wait(lambda: look.reg("PS_STATE") == 1)
    udp.command(3)
    good = wait(lambda: abs(v_ps() - 1.0) < 0.05, 1)
    mb.check(f"ON at 1.0 V: V_PS {v_ps():.3f} V", good)
    top, mask = (look.tx(3, mb.PAR[n])[2] for n in ("V_PS_SETPOINT_MAX", "INTERLOCKS_MASK"))
    try:
        udp.tx(4, mb.PAR["V_PS_SETPOINT_MAX"], bits(0.8))
        good = wait(lambda: abs(v_ps() - 0.8) < 0.02, 0.1)
        mb.check(f"V_PS_SETPOINT_MAX 0.8 V in ON: V_PS {v_ps():.3f} V, different in the shared memory: {compare()}", good)
        udp.tx(4, mb.PAR["V_PS_SETPOINT_MAX"], top)
        udp.tx(4, mb.PAR["INTERLOCKS_MASK"], mask & ~(1 << 26))
        time.sleep(0.05)
        mb.check(f"interlock 26 disabled in ON: signal_tolerance is 0: {compare()}", shared()[FIELDS["signal_tolerance"]] == 0 and not compare())
    finally:
        udp.tx(4, mb.PAR["V_PS_SETPOINT_MAX"], top)
        udp.tx(4, mb.PAR["INTERLOCKS_MASK"], mask)
    time.sleep(0.05)
    mb.check(f"limit and mask written back, V_PS {v_ps():.3f} V, different: {compare()}", look.tx(3, mb.PAR["V_PS_SETPOINT_MAX"])[2] == top and
             look.tx(3, mb.PAR["INTERLOCKS_MASK"])[2] == mask and shared()[FIELDS["signal_tolerance"]] != 0 and not compare() and abs(v_ps() - 1.0) < 0.05)
    udp.command(1)
    udp.command(5)                          # the two changes gave warnings
    wait(lambda: look.reg("MACHINE_STATE") == 0 and not look.reg("WARNINGS"))
    for t in threads:
        t.start()
    compared = time.time()
    end = time.time() + SECONDS
    while time.time() < end and bad < 20:
        c = rnd.choice(clients)
        if not c.take():
            fail(f"{c.name}: no control")
            continue
        for _ in range(rnd.randint(2, 6)):
            step(c)
            time.sleep(rnd.uniform(0, 0.05))
        if time.time() - compared > 20:
            compared, wrong = time.time(), compare()
            done["compare", "all settings"] = done.get(("compare", "all settings"), 0) + 1
            if wrong:
                fail(f"different in the shared memory: {wrong}")
finally:
    stop.set()
    udp.take()
    udp.command(1)
    for n in old:
        udp.write(n, old[n])
    time.sleep(0.2)
    if udp.reg("MACHINE_STATE") == 20:
        udp.command(5)
        time.sleep(0.2)
for name in ("TCP", "UDP", "console", "panel", "compare"):
    print(f"{name:8}", ", ".join(f"{a} {n}" for (c, a), n in sorted(done.items()) if c == name))
last = counters(console)
print(f"reads by the two other clients: {count}")
mb.check(f"{sum(done.values())} commands, {bad} not correct", bad == 0 and len({c for c, _ in done} - {"compare"}) == 4)
mb.check(f"refused messages: {first} -> {last}", first is not None and first == last)
mb.check(f"all settings in the shared memory are correct at the end: {compare()}", not compare())
mb.check(f"no new crash record ({crashes})", mb.reg("CRASH_COUNT") == crashes)
mb.check(f"the end: {mb.line()}, V_PS {v_ps():.4f} V, setpoint and waveform written back",
         mb.state() == 0 and not mb.loop_on() and mb.reg("INTERLOCKS") == 0 and all(look.reg(n) == old[n] for n in old))
print(f"{mb.fails} failure(s)")
sys.exit(bool(mb.fails))
