#!/usr/bin/env python3
"""Tests of the spec adc_input_range, on the datastream (TCP 22009). Shared test for REGRESSION A2 and A6
(moved from specs/Done/adc_input_range on 2026-12-23).

    t_range.py IP boot   T2: read after a power cycle, then clear ADC_CAL, then clear ADC7_SE
    t_range.py IP t1     T1: the level table of ADC_CAL, ADC_CAL_2V5_GND and ADC7_SE
    t_range.py IP t3     T3: a range code that does not agree with the input switch
    t_range.py IP t4     T4: clear ADC7_SE, save into set 6, load set 6, reset, read
    t_range.py IP t4after  T4 after the reset: read, then load the old active set again
    t_range.py IP settle SE->diff and diff->SE on ADC7: time until the reading is stable (master only)
    t_range.py IP a_t5 [CODE ...]  T5: each code (default 0-11) on ADC7, after the fix
    t_range.py IP t7 CODE  T7: calibration commands 10 and 11 with ADC7 at CODE; then Load of the
                           active set and command 18 restore the trims (nothing is saved)

Test source: 5 V, floating, as a differential input on ADC7 (J1 B16 +, B17 -),
that is REGS.ADC[6] and the expander bit ADC7_SE (bit 7). Machine state OFF.
For a source on another input, set ADC_INPUT to its hardware number (1-8, default 7): ADC_INPUT=8 is REGS.ADC[7].
The register and parameter numbers come from the headers of this checkout:
use the headers of the build that is on the board. Bit 0 (ADC_RST) is
always written 0. Set 6 is the spare set: the script stops if it holds data.
Output goes to the screen and to logs/<test>.txt of the current folder: run it from the spec folder.
"""

import re
import socket
import struct
import sys
import time
from pathlib import Path
import os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

HERE = Path(__file__).resolve().parent
ROOT = next(p for p in HERE.parents if (p / "CM4").is_dir())
# Records go into logs/ of the current folder: run the test from the spec folder.
LOGS = Path.cwd() / "logs"
HW = int(__import__("os").environ.get("ADC_INPUT", "7"))    # hardware input 1-8 with the source; ADC_INPUT=8 for ADC8
if not 1 <= HW <= 8:
    sys.exit("ADC_INPUT must be 1 to 8")
CH = HW - 1                 # REGS.ADC[6] = hardware ADC7
SE_BIT = 1 << HW            # ANA_GPIO_ADC7_SE
CAL_GND = 1 << 9            # ANA_GPIO_ADC_CAL_2V5_GND
CAL = 1 << 10               # ANA_GPIO_ADC_CAL
SPARE = 6                   # an empty set (PARAMS_SETS_VALID 0xA7 on 2026-12-16)
SETTLE_S = float(__import__("os").environ.get("SETTLE_S", "2.0"))  # seconds; the input path decays slowly after a switch (ana18b_cal.c)
LOG = None


def fields(header):
    """Word index of each field name in a datastream struct header."""
    text = (ROOT / "CM4/application/header" / header).read_text()
    body = text[text.index("{", text.index("typedef struct")):]
    body = re.sub(r"/\*.*?\*/", "", body[:body.index("}")], flags=re.S)
    body = re.sub(r"//.*", "", body)
    names = []
    for _, field, count in re.findall(r"\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        names += [field] * int(count or 1)
    return names


REGS = fields("ds_sce2_cc_registers.h")
PARS = fields("ds_sce2_cc_parameters.h")


def R(name, i=0):
    return REGS.index(name) + i


def P(name, i=0):
    return PARS.index(name) + i


def out(text=""):
    print(text)
    LOG.write(text + "\n")
    LOG.flush()


def f2u(v):
    return struct.unpack("<I", struct.pack("<f", v))[0]


def u2f(v):
    return struct.unpack("<f", struct.pack("<I", v))[0]


class Ds:
    def __init__(self, ip):
        self.s = socket.create_connection((ip, board_ports.DS_TCP), 5)
        self.tx(5, 0, 1)                    # take control

    def tx(self, kind, addr, value=0):
        self.s.sendall(struct.pack("<HHI", kind, addr, value))
        d = b""
        while len(d) < 8:
            part = self.s.recv(8 - len(d))
            if not part:
                raise OSError("datastream closed")
            d += part
        st, _, val = struct.unpack("<hHI", d)
        return st, val

    def reg(self, name, i=0):
        return self.tx(1, R(name, i))[1]

    def set_reg(self, name, value):
        return self.tx(2, R(name), value)[0]

    def par(self, name, i=0):
        return self.tx(3, P(name, i))[1]

    def set_par(self, name, i, value):
        return self.tx(4, P(name, i), value)[0]

    def command(self, cmd):
        return self.tx(0, cmd, 0)[0]

    def adc(self, n=10):
        """Mean of n reads of the 8 ADC registers, 50 ms apart."""
        acc = [0.0] * 8
        for _ in range(n):
            for ch in range(8):
                acc[ch] += u2f(self.reg("ADC", ch))
            time.sleep(0.05)
        return [a / n for a in acc]

    def gpio(self, value):
        """Write ANA_GPIO_OUTPUTS (ADC_RST always 0), wait until applied and settled."""
        value &= 0xFFFE
        self.set_reg("ANA_GPIO_OUTPUTS", value)
        t0 = time.time()
        while self.reg("ANA_GPIO_APPLIED") != value:
            if time.time() - t0 > 1.0:
                return False
            time.sleep(0.02)
        time.sleep(SETTLE_S)
        return True

    def store(self, cmd, k):
        """Select set k, run Save (9) or Load (8), return PARAMS_STORE_STATUS."""
        self.set_reg("PARAMS_SET", k)
        self.command(cmd)
        t0 = time.time()
        while time.time() - t0 < 10:
            st = self.reg("PARAMS_STORE_STATUS")
            if st != 1:
                return st
            time.sleep(0.1)
        return None

    def configure(self):
        """Command 18 (ADC_CONFIGURE); return the reply and the result."""
        count = self.reg("ADC_CONFIG_COUNT")
        reply = self.command(18)
        t0 = time.time()
        while self.reg("ADC_CONFIG_COUNT") == count and time.time() - t0 < 2.0:
            time.sleep(0.05)
        time.sleep(SETTLE_S)
        return reply, self.reg("ADC_CONFIG_STATUS")


def state(ds):
    if "ANA_GPIO_OUTPUTS" in REGS:
        gpio = "ANA_GPIO_OUTPUTS=0x%04X " % ds.reg("ANA_GPIO_OUTPUTS")
    else:
        gpio = "ADC_INPUT_SETTLING=0x%02X " % ds.reg("ADC_INPUT_SETTLING")
    return ("MACHINE_STATE=%d WARNINGS=0x%X INTERLOCKS=0x%X ANA_I2C_STATUS=%d "
            "%sANA_GPIO_APPLIED=0x%04X ADC_RANGE_APPLIED[%d]=%d" %
            (ds.reg("MACHINE_STATE"), ds.reg("WARNINGS"), ds.reg("INTERLOCKS"),
             ds.reg("ANA_I2C_STATUS"), gpio, ds.reg("ANA_GPIO_APPLIED"),
             CH, ds.reg("ADC_RANGE_APPLIED", CH)))


def row(label, v):
    out("%-34s ADC[%d]=%+8.4f V | all: %s" % (label, CH, v[CH], " ".join("%+7.3f" % x for x in v)))


def bits(g):
    return "CAL=%d CAL_2V5_GND=%d ADC%d_SE=%d" % (bool(g & CAL), bool(g & CAL_GND), HW, bool(g & SE_BIT))


def t_boot(ds):
    out("T2 boot default: no write since the power cycle")
    out(state(ds))
    row("boot (" + bits(ds.reg("ANA_GPIO_APPLIED")) + ")", ds.adc())
    g = ds.reg("ANA_GPIO_OUTPUTS")
    g &= ~CAL
    ds.gpio(g)
    row("clear ADC_CAL (" + bits(g) + ")", ds.adc())
    g &= ~SE_BIT
    ds.gpio(g)
    row("clear ADC7_SE (" + bits(g) + ")", ds.adc())
    out(state(ds))
    ds.gpio(0x05FE)
    out("restored ANA_GPIO_OUTPUTS=0x05FE")


def t_levels(ds):
    out("T1 levels on ADC[%d], range code %d" % (CH, ds.reg("ADC_RANGE_APPLIED", CH)))
    out(state(ds))
    base = ds.reg("ANA_GPIO_OUTPUTS") & ~(CAL | CAL_GND | SE_BIT)
    table = [(0, 0, 0, "+5 V"), (0, 0, 1, "about 0 V"), (1, 0, 0, "about 2.5 V"),
             (1, 1, 0, "about 0 V"), (1, 0, 1, "2.5 V"), (1, 1, 1, "0 V")]
    for n, (cal, gnd, se, expect) in enumerate(table, 1):
        g = base | (CAL if cal else 0) | (CAL_GND if gnd else 0) | (SE_BIT if se else 0)
        ok = ds.gpio(g)
        row("row %d %s exp %s%s" % (n, bits(g), expect, "" if ok else " NOT APPLIED"), ds.adc())
    ds.gpio(0x05FE)
    out("restored ANA_GPIO_OUTPUTS=0x05FE")
    out(state(ds))


def t_mismatch(ds):
    out("T3 mismatch on ADC[%d]" % CH)
    out(state(ds))
    old = ds.par("AD7606_RANGE", CH)
    base = 0x05FE & ~(CAL | SE_BIT)     # inputs on the ADC; ADC7_SE set below
    cases = [(9, True, "code 9 (+-10 V diff) with ADC7_SE=1 (minus on AGND)"),
             (3, False, "code 3 (+-10 V SE) with ADC7_SE=0 (minus on the input)"),
             (9, False, "reference: code 9 with ADC7_SE=0 (agree)"),
             (3, True, "reference: code 3 with ADC7_SE=1 (agree)")]
    for code, se, label in cases:
        w0 = ds.reg("WARNINGS")
        ds.gpio(base | (SE_BIT if se else 0))
        par_st = ds.set_par("AD7606_RANGE", CH, code)
        reply, cfg = ds.configure()
        out("%s: par write st=%d, cmd 18 reply=%d, ADC_CONFIG_STATUS=%d, "
            "ADC_RANGE_APPLIED=%d, WARNINGS 0x%X -> 0x%X" %
            (label, par_st, reply, cfg, ds.reg("ADC_RANGE_APPLIED", CH), w0, ds.reg("WARNINGS")))
        row("  reading", ds.adc())
    ds.set_par("AD7606_RANGE", CH, old)
    reply, cfg = ds.configure()
    ds.gpio(0x05FE)
    out("restored AD7606_RANGE[%d]=%d (cmd 18 reply %d, status %d), ANA_GPIO_OUTPUTS=0x05FE" %
        (CH, ds.par("AD7606_RANGE", CH), reply, cfg))
    out(state(ds))


def t_store(ds):
    out("T4 boot to boot, part 1")
    out(state(ds))
    active = ds.reg("PARAMS_SET_ACTIVE")
    valid = ds.reg("PARAMS_SETS_VALID")
    out("PARAMS_SET_ACTIVE=%d PARAMS_SETS_VALID=0x%02X" % (active, valid))
    if active == SPARE or valid & (1 << SPARE):
        out("STOP: set %d is the active set or holds data" % SPARE)
        return
    (LOGS / "t4_active_set.txt").write_text("%d\n" % active)
    g = 0x05FE & ~SE_BIT
    ds.gpio(g)
    out("wrote ANA_GPIO_OUTPUTS=0x%04X (ADC7_SE cleared)" % g)
    out("save into set %d: PARAMS_STORE_STATUS=%s" % (SPARE, ds.store(9, SPARE)))
    out("load set %d:      PARAMS_STORE_STATUS=%s" % (SPARE, ds.store(8, SPARE)))
    out("after the Load: " + state(ds))
    out("now reset the board (command 255)")
    try:
        ds.command(255)
    except OSError:
        pass


def t_store_after(ds):
    out("T4 boot to boot, part 2 (after the reset)")
    out(state(ds))
    out("PARAMS_SET_ACTIVE=%d" % ds.reg("PARAMS_SET_ACTIVE"))
    row("reading", ds.adc())
    active = int((LOGS / "t4_active_set.txt").read_text())
    out("load the old active set %d again: PARAMS_STORE_STATUS=%s" % (active, ds.store(8, active)))
    out("PARAMS_SET_ACTIVE=%d" % ds.reg("PARAMS_SET_ACTIVE"))
    (LOGS / "t4_active_set.txt").unlink()


def master(ds):
    """True on a build that still has the writable ANA_GPIO_OUTPUTS register."""
    return "ANA_GPIO_OUTPUTS" in REGS


def t_settle(ds):
    out("Settle time on ADC[%d] after a switch change (master: register write)" % CH)
    base = 0x05FE & ~(CAL | SE_BIT)
    for name, first, second in (("SE -> diff", SE_BIT, 0), ("diff -> SE", 0, SE_BIT)):
        ds.gpio(base | first)
        ds.set_reg("ANA_GPIO_OUTPUTS", base | second)
        t0 = time.time()
        applied_at = None
        samples = []
        while time.time() - t0 < 3.0:
            if applied_at is None and ds.reg("ANA_GPIO_APPLIED") == base | second:
                applied_at = time.time() - t0
            samples.append((time.time() - t0, u2f(ds.reg("ADC", CH))))
        final = sum(v for _, v in samples[-50:]) / 50
        # Settled: from this time on, every sample stays within 1 mV of the final value.
        settled = next((t for i, (t, _) in enumerate(samples)
                        if all(abs(v - final) < 0.001 for _, v in samples[i:])), None)
        out("%s: applied after %.3f s, final %.4f V, within 1 mV after %s s (%d samples)" %
            (name, applied_at or -1, final, "%.3f" % settled if settled is not None else "never", len(samples)))
        for t, v in samples[:400:8]:
            LOG.write("  %.3f %+.4f\n" % (t, v))
    ds.gpio(0x05FE)


def cal_regs(ds):
    return ("OFFSET_TRIM[%d]=%d GAIN_TRIM[%d]=%d ADC_OFFSET[%d]=%.5f ADC_GAIN[%d]=%.5f" %
            (CH, struct.unpack("<i", struct.pack("<I", ds.par("AD7606_OFFSET_TRIM", CH)))[0],
             CH, ds.par("AD7606_GAIN_TRIM", CH), CH, u2f(ds.par("ADC_OFFSET", CH)),
             CH, u2f(ds.par("ADC_GAIN", CH))))


def t_cal(ds, code):
    out("T7 calibration with ADC[%d] at code %d (%s build)" % (CH, code, "master" if master(ds) else "new"))
    ds.set_par("AD7606_RANGE", CH, code)
    if master(ds):
        # What an operator sets on master for a differential input.
        ds.gpio((0x05FE & ~CAL) & ~(SE_BIT if code >= 8 else 0))
    reply, cfg = ds.configure()
    out("cmd 18 reply=%d status=%d; %s" % (reply, cfg, state(ds)))
    row("before", ds.adc())
    out("  " + cal_regs(ds))
    for cmd in (10, 11):
        reply = ds.command(cmd)
        t0 = time.time()
        time.sleep(0.5)
        while ds.reg("ADC_CAL_STATUS") == 1 and time.time() - t0 < 120:
            time.sleep(0.5)
        out("cmd %d reply=%d: ADC_CAL_STATUS=%d after %.1f s; %s" %
            (cmd, reply, ds.reg("ADC_CAL_STATUS"), time.time() - t0, state(ds)))
        out("  " + cal_regs(ds))
        row("  after cmd %d" % cmd, ds.adc())
    active = ds.reg("PARAMS_SET_ACTIVE")
    out("restore: Load set %d: %s" % (active, ds.store(8, active)))
    reply, cfg = ds.configure()
    if master(ds):
        ds.gpio(0x05FE)
    out("restore: cmd 18 reply=%d status=%d; %s" % (reply, cfg, state(ds)))
    out("  " + cal_regs(ds))


# ---- Tests on the new build (no ANA_GPIO_OUTPUTS register) ----

def a_boot(ds):
    out("T2 after: boot, no write")
    out(state(ds))
    out("AD7606_RANGE: %s" % [ds.par("AD7606_RANGE", c) for c in range(8)])
    row("boot (" + bits(ds.reg("ANA_GPIO_APPLIED")) + ")", ds.adc())


def change(ds, code):
    """Set the code of ADC7, send command 18 and record the order of the switch
    and the chip code: fast reads of ANA_GPIO_APPLIED and ADC_RANGE_APPLIED."""
    ds.set_par("AD7606_RANGE", CH, code)
    t0 = time.time()
    reply = ds.command(18)
    t_reply = time.time() - t0
    trace, last = [], None
    while time.time() - t0 < 0.6:
        now = (ds.reg("ANA_GPIO_APPLIED") & SE_BIT != 0, ds.reg("ADC_RANGE_APPLIED", CH),
               ds.reg("ADC_INPUT_SETTLING") >> CH & 1)
        if now != last:
            trace.append("%.3f s: ADC%d_SE=%d code=%d settling=%d" % ((time.time() - t0, HW) + tuple(int(x) for x in now)))
            last = now
    time.sleep(SETTLE_S)
    out("code %d: cmd 18 reply=%d after %.3f s, ADC_CONFIG_STATUS=%d" % (code, reply, t_reply, ds.reg("ADC_CONFIG_STATUS")))
    for t in trace:
        out("  " + t)
    out("  " + state(ds))
    row("  reading", ds.adc())


def a_mismatch(ds):
    out("T3 after: the switch follows the code; no register sets the switch")
    out(state(ds))
    old = ds.par("AD7606_RANGE", CH)
    for code in (3, 9, 0, 11, 9):
        change(ds, code)
    # The old way to set a switch: a register write. ANA_GPIO_OUTPUTS is gone;
    # ANA_GPIO_APPLIED is read only.
    before = ds.reg("ANA_GPIO_APPLIED")
    st = ds.set_reg("ANA_GPIO_APPLIED", before ^ SE_BIT)
    time.sleep(0.3)
    out("write ANA_GPIO_APPLIED=0x%04X: status %d, register now 0x%04X (was 0x%04X)" %
        (before ^ SE_BIT, st, ds.reg("ANA_GPIO_APPLIED"), before))
    if ds.par("AD7606_RANGE", CH) != old:
        change(ds, old)


def a_store(ds):
    out("T4 after, part 1: code 3 on ADC7, save into set %d, load it, reset" % SPARE)
    out(state(ds))
    active = ds.reg("PARAMS_SET_ACTIVE")
    out("PARAMS_SET_ACTIVE=%d PARAMS_SETS_VALID=0x%02X" % (active, ds.reg("PARAMS_SETS_VALID")))
    if active == SPARE:
        out("STOP: set %d is the active set" % SPARE)
        return
    (LOGS / "t4_active_set.txt").write_text("%d %d\n" % (active, ds.par("AD7606_RANGE", CH)))
    change(ds, 3)
    out("save into set %d: PARAMS_STORE_STATUS=%s" % (SPARE, ds.store(9, SPARE)))
    out("load set %d:      PARAMS_STORE_STATUS=%s" % (SPARE, ds.store(8, SPARE)))
    out("now reset the board (command 255)")
    try:
        ds.command(255)
    except OSError:
        pass


def a_store_after(ds):
    out("T4 after, part 2 (after the reset)")
    out(state(ds))
    out("PARAMS_SET_ACTIVE=%d AD7606_RANGE[%d]=%d" % (ds.reg("PARAMS_SET_ACTIVE"), CH, ds.par("AD7606_RANGE", CH)))
    row("reading", ds.adc())
    active, code = (int(x) for x in (LOGS / "t4_active_set.txt").read_text().split())
    out("load the old active set %d again: PARAMS_STORE_STATUS=%s" % (active, ds.store(8, active)))
    change(ds, ds.par("AD7606_RANGE", CH))
    out("PARAMS_SET_ACTIVE=%d" % ds.reg("PARAMS_SET_ACTIVE"))
    (LOGS / "t4_active_set.txt").unlink()


def a_codes(ds):
    out("T5: codes %s on ADC%d (codes 0-7: source minus on AGND; codes 8-11: floating differential source)" % (sys.argv[3:] or "0-11", HW))
    old = ds.par("AD7606_RANGE", CH)
    codes = [int(c) for c in sys.argv[3:]] or list(range(12))
    for code in codes:
        ds.set_par("AD7606_RANGE", CH, code)
        reply, cfg = ds.configure()
        v = ds.adc()
        out("code %2d: reply=%d status=%d applied=%d ADC%d_SE=%d settling=0x%02X ADC[%d]=%+8.4f V" %
            (code, reply, cfg, ds.reg("ADC_RANGE_APPLIED", CH), HW, ds.reg("ANA_GPIO_APPLIED") & SE_BIT != 0,
             ds.reg("ADC_INPUT_SETTLING"), CH, v[CH]))
    ds.set_par("AD7606_RANGE", CH, old)
    reply, cfg = ds.configure()
    out("restored code %d: reply=%d status=%d; %s" % (old, reply, cfg, state(ds)))


def main():
    global LOG
    ip, test = sys.argv[1], sys.argv[2]
    run = {"boot": ("r0_t2.txt", t_boot), "t1": ("r0_t1.txt", t_levels),
           "t3": ("r0_t3.txt", t_mismatch), "t4": ("r0_t4.txt", t_store),
           "t4after": ("r0_t4.txt", t_store_after), "settle": ("r0_settle.txt", t_settle),
           "t7": ("r0_t7.txt", lambda ds: t_cal(ds, int(sys.argv[3]))),
           "a_boot": ("after_t2.txt", a_boot), "a_t3": ("after_t3.txt", a_mismatch),
           "a_t4": ("after_t4.txt", a_store), "a_t4after": ("after_t4.txt", a_store_after),
           "a_t5": ("after_t5.txt", a_codes),
           "a_t7": ("after_t7.txt", lambda ds: t_cal(ds, int(sys.argv[3])))}
    name, fn = run[test]
    (LOGS).mkdir(exist_ok=True)
    LOG = open(LOGS / name, "a")
    out("=== %s %s" % (time.strftime("%Y-%m-%d %H:%M:%S"), test))
    fn(Ds(ip))


if __name__ == "__main__":
    main()
