#!/usr/bin/env python3
"""s1_measure.py PART ... : target S1 of ps_task, measurements on a board with the ANA board (ST-LINK).
  show                 reads only: MCU UID, state, limits, gains, setpoint, measurements
  steady V [V ...]     each setpoint for 2 s: duty x V_DC_LINK against V_PS (PT5), noise, current
  step A B             setpoint A -> B -> A: largest raw V_PS (T18), and the PT5 difference in the step
  trip V LIMIT         setpoint 1 V below LIMIT, then V above it: time from the crossing to the loop off (T9)
  supply SEC           ON at 1 V for SEC s; the person moves the supply through a DC link limit (T9)
  wire SET SEC CAP     ON at SET; the person opens the V_PS or DC link wire in 40 s (T4, T5, T7). OFF comes SEC s
                       after the output leaves the setpoint by 0.3 V (duty x DC link), and after 40 s in any case.
                       The script commands OFF when duty x DC link is above CAP volts (reaction: about 10-50 ms)
                       WAIT=SEC in the environment changes the 40 s
  reon SET SEC         after "wire", the wire still open: Reset, then ON at SET for at most SEC s (T14). The V_PS
                       value in OFF is not checked here. OFF also when duty x DC link is above SET + 0.8 V
  wave OFFSET AMPL     sine and square of 50 to 1500 Hz around OFFSET, 0.3 s each: PT5 difference in normal operation
  quiet SEC            a record of SEC s with the output OFF, with the same polls: no packet must be lost
  file CSV [LIMIT]     analysis of a record, no board
CAUTION: all parts but show, quiet and file switch the output ON. They need --on-approved: use it only after the user
saw the output of show and said yes to this step. No ON if the ADC range is wrong or V_PS is not near 0 V in OFF (M28).
The board must have the UID of the rig with the ANA board.
The limits are not changed, except V_PS_INTERLOCK_VAL in trip (live, no Save, written back).
Run it in this folder. Records: logs/mb_test_s1_<part>_<date>.txt; the full stream is in $TMPDIR,
the part near the event is in logs/s1_<part>_<time>.csv."""
import json, os, re, signal, struct, subprocess, sys, time
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[3]
UID = ("00310017", "3033510B", "34323437")
MASK, NAMES = 0xC703, ("ADC0", "ADC1", "VIN", "VOUT", "VOUT_REF", "DUTY", "FLAGS")
LOOP_ON = 2
ARG = [a for a in sys.argv[1:] if a != "--on-approved"]
APPROVED = "--on-approved" in sys.argv
PART = (ARG + [""])[0]
NEED = {"show": 0, "steady": 1, "step": 2, "trip": 2, "supply": 1, "quiet": 1, "wire": 3, "reon": 2, "wave": 2, "file": 1}
if PART not in NEED or len(ARG) - 1 < NEED[PART]:
    sys.exit(__doc__)
TMP = Path(os.environ.get("TMPDIR", "/tmp"))


def load(path):
    """The columns of a record: a CSV with a head line, or the raw packets of ds_stream.py --out (scale in .scale)."""
    if str(path).endswith(".csv"):
        head, a = open(path).readline().strip().split(","), np.loadtxt(path, delimiter=",", skiprows=1, ndmin=2)
        return {n: a[:, head.index(n)] for n in ("index",) + NAMES}
    data, pos, index, rows = open(path, "rb").read(), 0, [], []
    row = np.dtype([(n, "<i4" if n[:3] == "ADC" else "<u4" if n == "FLAGS" else "<f4") for n in NAMES])
    # One packet: length (2), common header (8), data header (28: frames at 10, first index at 16), the frames.
    while pos + 2 <= len(data):
        size = struct.unpack_from("<H", data, pos)[0]
        p, pos = pos + 2, pos + 2 + size
        n, first = struct.unpack_from("<H", data, p + 18)[0], struct.unpack_from("<Q", data, p + 24)[0]
        rows.append(np.frombuffer(data, row, n, p + 36))
        index.append(np.arange(first, first + n))
    a, scale = np.concatenate(rows), json.loads(Path(str(path) + ".scale").read_text())
    c = {n: a[n].astype(float) for n in NAMES}
    c.update({n: c[n] * scale[n] for n in scale}, index=np.concatenate(index).astype(float))
    return c


def analyse(path, limit=None, keep=None):
    """Print the results of one stream record; write the rows near the event to `keep`."""
    c = load(path)
    rate = RATE
    t = (c["index"] - c["index"][0]) / rate * 1000                 # ms
    on = (c["FLAGS"].astype(int) & LOOP_ON) != 0
    print(f"record: {len(t)} rows, {t[-1] / 1000:.2f} s, {rate:.0f} Hz, missing rows {int(c['index'][-1] - c['index'][0]) + 1 - len(t)}")
    if not on.any():
        print("the loop was never on in this record")
        return
    model, n = c["DUTY"] * c["VIN"], max(1, round(rate / 1000))
    m = len(t) // n
    mean = lambda x: x[:m * n].reshape(m, n).mean(1)
    full = on[:m * n].reshape(m, n).all(1)
    diff = np.abs(mean(model) - mean(c["VOUT"]))[full]
    twice = np.minimum(diff[1:], diff[:-1]).max() if len(diff) > 1 else float("nan")
    print(f"loop on: duty x DC link {model[on].min():.3f} to {model[on].max():.3f} V; V_PS filtered {c['VOUT'][on].min():.3f} to "
          f"{c['VOUT'][on].max():.3f} V, raw {c['ADC1'][on].min():.3f} to {c['ADC1'][on].max():.3f} V; duty {c['DUTY'][on].min():.3f} to {c['DUTY'][on].max():.3f}")
    print(f"PT5 difference of the 1 ms means, no extra filter: mean {diff.mean():.4f} V, largest {diff.max():.4f} V, two in sequence {twice:.4f} V")
    off = np.flatnonzero(on[:-1] & ~on[1:])
    event = int(off[-1]) + 1 if len(off) else int(np.argmax(model * on))
    if len(off):
        print(f"loop off at {t[event]:.2f} ms")
    if limit is not None and len(off):
        for name in ("VOUT", "ADC1") if limit[0] == "V" else ("VIN", "ADC0"):
            bad = (c[name] > limit[1]) if limit[2] > 0 else (c[name] < limit[1])
            k = np.flatnonzero(bad & on)
            if len(k):
                print(f"{name} crossed {limit[1]:.3f} V at {t[k[0]]:.2f} ms: the loop was off after {t[event] - t[k[0]]:.2f} ms")
    if keep:
        lo, hi = max(0, event - round(rate * 0.06)), min(len(t), event + round(rate * 0.02))
        with open(keep, "w") as f:
            f.write("ms," + ",".join(NAMES) + "\n")
            for i in range(lo, hi):
                f.write(f"{t[i] - t[event]:.4f}," + ",".join(f"{c[n][i]:.5g}" for n in NAMES) + "\n")
        print(f"rows near the event: {keep}")


def steps(path):
    """Each setpoint step of a record: the peaks of the raw channel (the ring) and the PT5 difference."""
    c = load(path)
    ref, raw, vin, v, duty, flags = (c[n] for n in ("VOUT_REF", "ADC1", "VIN", "VOUT", "DUTY", "FLAGS"))
    n = max(1, round(RATE / 1000))
    mean = lambda x: x[:len(x) // n * n].reshape(-1, n).mean(1)
    for i in np.flatnonzero(np.abs(np.diff(ref)) > 0.1):
        # Not a step: the loop goes on or off here.
        if not (int(flags[i]) & LOOP_ON and int(flags[i + 1]) & LOOP_ON):
            continue
        w, z, to = slice(i + 1, i + 100 * n), slice(max(0, i - 10 * n), i + 100 * n), ref[i + 1]
        far = np.flatnonzero(np.abs(raw[w] - to) > 0.02 * max(to, 1.0))
        d = np.abs(mean((duty * vin)[z]) - mean(v[z]))
        print(f"step {ref[i]:.1f} -> {to:.1f} V: raw {raw[w].min():.3f} to {raw[w].max():.3f} V, filtered {v[w].min():.3f} to {v[w].max():.3f} V, "
              f"in 2 % after {far[-1] / n if len(far) else 0:.2f} ms, duty {duty[w].min():.3f} to {duty[w].max():.3f}, "
              f"PT5 1 ms means: largest {d.max():.3f} V, two in sequence {np.minimum(d[1:], d[:-1]).max():.3f} V")


RATE = 7500.0
if PART == "file":
    RATE = float(os.environ.get("RATE", RATE))
    analyse(ARG[1], ("V", float(ARG[2]), 1) if len(ARG) > 2 else None)
    steps(ARG[1])
    sys.exit()

os.chdir(Path(__file__).resolve().parent)
sys.path.insert(0, str(ROOT / "Documents_Tools" / "test_scripts"))
sys.argv = ["mb_test.py", "s1_" + PART]
import mb_test as mb                    # noqa: E402


def swd(address, words):
    cli = sorted(Path("/opt/st").glob("stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))
    cli = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI" if Path("/opt/stm32cubeprog/bin/STM32_Programmer_CLI").exists() else str(cli[-1])
    r = subprocess.run([cli, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-r32", hex(address), str(words * 4)],
                       capture_output=True, text=True, timeout=40).stdout
    r = re.sub(r"\x1b\[[0-9;]*m", "", r)       # the programmer colours its lines
    return tuple(re.findall(r"\b[0-9A-F]{8}\b", " ".join(l.split(":", 1)[1] for l in r.splitlines() if l.startswith("0x"))))


def rf(name):
    return struct.unpack("<f", struct.pack("<I", mb.tx(1, mb.REG[name])[2]))[0]


def setpoint(volts):
    if mb.tx(2, mb.REG["V_PS_SETPOINT"], struct.unpack("<I", struct.pack("<f", volts))[0])[0] <= 0:
        sys.exit("the setpoint was refused")


def ps():
    # Both are 0 on a master with no PS task.
    return f"PS_STATE {mb.reg('PS_STATE')}, PS_STATUS 0x{mb.reg('PS_STATUS'):X}"


def show():
    print(mb.line() + f", FIRST_INTERLOCK 0x{mb.reg('FIRST_INTERLOCK'):X}, {ps()}")
    print("measured: " + ", ".join(f"{n} {rf(n):.4f}" for n in ("V_PS_MEAS", "V_DC_LINK", "I_PS_MEAS", "V_PS_SETPOINT")))
    print("parameters: " + ", ".join(f"{n} {mb.par_f(n):g}" for n in (
        "KP", "KI", "V_PS_INTERLOCK_VAL", "I_PS_INTERLOCK_VAL", "DC_LINK_LOW_INTERLOCK_VAL", "DC_LINK_HIGH_INTERLOCK_VAL")))
    print("channels: " + ", ".join(f"{n} {mb.tx(3, mb.PAR[n])[2]}" for n in ("V_PS_ADC_CH", "I_PS_ADC_CH", "PWM_PERIOD_COUNTS",
          "ADC_FREQ_DIVIDER", "REGULATION_FREQ_DIVIDER")) + f", ADC range codes {mb.reg('ADC_RANGE_APPLIED', 0)} {mb.reg('ADC_RANGE_APPLIED', 1)}, INTERLOCKS_MASK 0x{mb.tx(3, mb.PAR['INTERLOCKS_MASK'])[2]:X}, waveform {mb.reg('WAVEFORM_MODE')}")


class Record:
    """The stream of the board in a second process; the control stays in this one."""
    def __init__(self, seconds):
        self.csv = TMP / f"s1_{PART}_{time.strftime('%H%M%S')}.bin"
        # Raw packets: a CSV is too slow at 48 kHz while this process polls the board (packets lost on 2026-12-29).
        ds = [sys.executable, str(ROOT / "Documents_Tools/scripts/ds_stream.py"), mb.HOST]
        channel = json.loads(subprocess.run(ds + ["describe", "1"], capture_output=True, text=True, timeout=10).stdout)["channel"]
        Path(str(self.csv) + ".scale").write_text(json.dumps({c["name"]: c["scale"] for c in channel[:2]}))
        self.p = subprocess.Popen(ds + ["stream", "1", "--mask", hex(MASK),
                                   "--seconds", str(seconds), "--out", str(self.csv)], stdout=subprocess.PIPE, text=True)
        time.sleep(0.7)

    def done(self, limit=None, stop=False, short=False):
        global RATE
        if stop:                                                # the event is over: do not wait for the full time
            time.sleep(0.5)
            self.p.send_signal(signal.SIGINT)
        out = self.p.communicate(timeout=120)[0]
        RATE = float(re.search(r'"nominal_rate_hz": ([0-9.]+)', out).group(1))
        print(out.strip().splitlines()[-1])
        analyse(self.csv, limit, None if short or PART == "steady" else f"logs/{self.csv.stem}.csv")


def on(volts):
    setpoint(volts)
    if mb.cmd(2) < 0 or mb.cmd(3) < 0 or mb.state() != 4:
        sys.exit("ON was refused: " + mb.line())


uid = swd(0x1FF1E800, 3)
print("MCU UID " + " ".join(uid))
if len(uid) != 3:
    sys.exit("the ST-LINK read of the UID failed: run the script again")
if uid != UID:
    sys.exit("this is not the board with the ANA board: stop")
show()
if PART == "show":
    sys.exit()
if PART == "quiet":
    r = Record(float(ARG[1]) + 3)
    end = time.time() + float(ARG[1])
    while time.time() < end:
        rf("PWM_DUTY"), rf("V_DC_LINK"), mb.state()
        time.sleep(0.005)
    r.done(stop=True)
    sys.exit()
if not APPROVED:
    sys.exit("the output stays off: --on-approved is missing")
if PART == "reon":
    mb.tx(5, 0, 1)
    mb.check("before the Reset: INTERLOCK with bit 26: " + mb.line(), mb.state() == 20 and mb.reg("INTERLOCKS") == 1 << 26)
    mb.cmd(5)
    time.sleep(1.0)
    mb.check(f"1 s after the Reset, the wire open: OFF, no automatic start: {mb.line()}, {ps()}, V_PS_MEAS {rf('V_PS_MEAS'):.3f} V",
             mb.state() == 0 and mb.reg("PS_STATUS") & 3 == 0 and mb.reg("INTERLOCKS") == 0)
    if mb.fails:
        sys.exit("no ON")
if mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("WAVEFORM_MODE"):
    sys.exit("the board must be in OFF, with no interlock and no waveform")

# misc_issues M28: with the wrong range code, V_PS reads too low, and the output would be too high.
ranges = [mb.reg("ADC_RANGE_APPLIED", i) for i in (0, 1)]
if ranges != [9, 9] or (PART != "reon" and abs(rf("V_PS_MEAS")) > 0.05):
    sys.exit(f"no ON: range codes {ranges} (necessary: 9, 9), V_PS {rf('V_PS_MEAS'):.3f} V with the output off (necessary: near 0)")

WAVE, keep = ("WAVEFORM_MODE", "WAVEFORM_AMPLITUDE", "WAVEFORM_OFFSET", "WAVEFORM_FREQUENCY"), {}
before, values = mb.tx(1, mb.REG["V_PS_SETPOINT"])[2], [float(x) for x in ARG[1:]]
limit_before = mb.tx(3, mb.PAR["V_PS_INTERLOCK_VAL"])[2]
mb.tx(5, 0, 1)
try:
    if PART == "steady":
        on(values[0])
        for v in values:
            setpoint(v)
            time.sleep(1.0)
            print(f"--- setpoint {v} V, I_PS_MEAS {rf('I_PS_MEAS'):.3f} A")
            Record(1.0).done()
    elif PART == "step":
        on(values[0])
        r = Record(3)
        for v in (values[1], values[0]):
            setpoint(v)
            time.sleep(0.5)
        mb.cmd(1)
        r.done()
        steps(r.csv)
    elif PART == "trip":
        volts, limit = values[:2]
        mb.set_par_f("V_PS_INTERLOCK_VAL", limit)
        on(limit - 1.0)
        r = Record(3)
        setpoint(volts)
        time.sleep(0.5)
        mb.check(f"interlock: {mb.line()}, FIRST_INTERLOCK 0x{mb.reg('FIRST_INTERLOCK'):X}", mb.reg("FIRST_INTERLOCK") == 4)
        r.done(("V", limit, 1))
    elif PART == "reon":
        r = Record(values[1] + 3)
        setpoint(values[0])
        mb.cmd(2)
        mb.cmd(3)                                               # the board can stop before the next line: not on()
        end = time.time() + values[1]
        while time.time() < end and mb.state() == 4 and rf("PWM_DUTY") * rf("V_DC_LINK") < values[0] + 0.8:
            time.sleep(0.005)
        mb.check(f"the board stopped the output: {mb.line()}, FIRST_INTERLOCK 0x{mb.reg('FIRST_INTERLOCK'):X}, {ps()}",
                 mb.state() == 20 and mb.reg("FIRST_INTERLOCK") == 1 << 26)
        mb.cmd(1)
        r.done(stop=True)
    elif PART == "wave":
        for i, name in enumerate(WAVE):
            keep[name] = mb.tx(1, mb.REG[name])[2]
        f32 = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
        mb.tx(2, mb.REG["WAVEFORM_OFFSET"], f32(values[0]))
        mb.tx(2, mb.REG["WAVEFORM_AMPLITUDE"], f32(values[1]))
        on(values[0])
        for mode, shape in ((1, "sine"), (2, "square")):
            for hz in (50, 250, 500, 730, 1000, 1500):
                mb.tx(2, mb.REG["WAVEFORM_FREQUENCY"], f32(hz))
                mb.tx(2, mb.REG["WAVEFORM_MODE"], mode)
                time.sleep(0.05)
                print(f"--- {shape} {hz} Hz, {values[0]} V +/- {values[1]} V")
                Record(0.3 + 0.7).done(short=True)
        mb.check("still ON, no interlock: " + mb.line(), mb.state() == 4 and mb.reg("INTERLOCKS") == 0)
    elif PART in ("supply", "wire"):
        cap = values[2] if PART == "wire" else float("inf")
        seconds = values[1] if PART == "wire" else values[0]
        low, high = mb.par_f("DC_LINK_LOW_INTERLOCK_VAL"), mb.par_f("DC_LINK_HIGH_INTERLOCK_VAL")
        wait = float(os.environ.get("WAIT", 40)) if PART == "wire" else seconds
        r = Record(wait + seconds + 3)
        on(values[0] if PART == "wire" else 1.0)
        Path("logs/dash_status.txt").write_text("[rig] [nopoll] >>> NOW: " + (os.environ.get("ACTION", "open the wire") if PART == "wire" else "move the supply slowly " + os.environ.get("DIRECTION", "")) + ", output ON\n")
        print(">>> NOW " + (os.environ.get("ACTION", "open the wire") if PART == "wire" else "move the supply"), flush=True)
        end, top, seen = time.time() + wait, 0.0, False
        while time.time() < end and mb.state() == 4:
            out = rf("PWM_DUTY") * rf("V_DC_LINK")
            top = max(top, out)
            # The wire is open: from now on only the short time. This does not use V_PS.
            if PART == "wire" and not seen and abs(out - values[0]) > 0.3:
                seen, end = True, min(end, time.time() + seconds)
                print(f"the output left the setpoint: duty x DC link {out:.2f} V, V_PS_MEAS {rf('V_PS_MEAS'):.2f} V", flush=True)
            if out > cap:
                mb.tx(0, 1)                                     # OFF at once
                print(f"duty x DC link {out:.2f} V is above {cap} V: OFF")
                break
            time.sleep(0.005)
        print(f"largest duty x DC link in the registers {top:.3f} V; {mb.line()}, FIRST_INTERLOCK 0x{mb.reg('FIRST_INTERLOCK'):X}, {ps()}")
        mb.cmd(1)
        low_trip = mb.reg("FIRST_INTERLOCK") == 1 << 20
        r.done(("I", low, -1) if low_trip else ("I", high, 1) if PART == "supply" else None, stop=True)
finally:
    mb.cmd(1)
    for name, value in keep.items():
        mb.tx(2, mb.REG[name], value)
    mb.tx(5, 0, 1)
    mb.tx(4, mb.PAR["V_PS_INTERLOCK_VAL"], limit_before)
    mb.tx(2, mb.REG["V_PS_SETPOINT"], before)
    print("end: " + mb.line() + (", values written back" if mb.tx(3, mb.PAR["V_PS_INTERLOCK_VAL"])[2] == limit_before
                                 and mb.tx(1, mb.REG["V_PS_SETPOINT"])[2] == before else ", VALUES NOT WRITTEN BACK"))
sys.exit(1 if mb.fails else 0)
