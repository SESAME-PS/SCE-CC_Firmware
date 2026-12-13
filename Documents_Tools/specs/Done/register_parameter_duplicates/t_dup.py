#!/usr/bin/env python3
"""Tests T1-T4 and T6 of the spec register_parameter_duplicates.

    t_dup.py IP

The script runs on the old register table (master) and on the new one. It
gets each register number from ds_sce2_cc_registers.h, so use the header of
the build that is on the board. On the old table it writes the duplicate
register where the test needs the "before" path; on the new table that
register does not exist.

T1  write parameter V_PS_INTERLOCK_VAL = 4.25: SHARED.vout_setpoint_max
    (the limit that CM4 gives CM7) follows within 0.5 s. Read over SWD.
T2  write parameters KP, KI, FEEDFORWARD_GAIN: SHARED.kp, .ki and
    .feedforward_gain follow within 0.5 s. Read over SWD.
T3  write parameter FEEDBACK_FILTER_DIVIDER = 64: FEEDBACK_FILTER_FREQUENCY
    changes.
T4  tune KP (old table: register; new table: parameter 9) = 0.2, save into
    set 7, load set 7: parameter 9 is 0.2.
T6  save V_PS_SETPOINT parameter = 0.5 into set 7, load set 7: the register
    V_PS_SETPOINT is 0.5.

The interlock bits cannot show T1: SUPERVISOR_STATE stays UNDEFINED until a
Reset (command 5), and on these builds command 5 stops CM4 (machine_task
fault A). Do not send command 5. T1 and T2 read the shared memory with the
ST-LINK in HOTPLUG mode (STM32_Programmer_CLI, ap=3); this does not stop the
cores.
Set 7 is the spare set. At the end the active set is loaded again and each
changed parameter is written back. Each case prints PASS or FAIL.
"""

import re
import socket
import subprocess
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = next(p for p in HERE.parents if p.name == "Documents_Tools")  # works before and after the move to specs/Done
sys.path.insert(0, str(TOOLS / "fw_update"))
import fw_update as fu  # noqa: E402

SPARE = 7
# Parameter indices (they do not change in this spec).
P_V_PS_SETPOINT, P_FF, P_KP, P_KI, P_V_LIM, P_FFD = 5, 8, 9, 10, 13, 76
# SHARED (shared_data_t) in AXI SRAM: the same address and layout before and
# after this spec (nm SHARED; offsetof() with the arm-none-eabi compiler).
SHARED = 0x2407B000
OFF = {"kp": 0x0C, "ki": 0x10, "feedforward_gain": 0x14, "vout_setpoint_max": 0x44}
CLI_TOOL = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"


def shared():
    """The SHARED floats in OFF, read over SWD without a halt."""
    out = subprocess.run([CLI_TOOL, "-c", "port=SWD", "mode=HOTPLUG", "ap=3", "-r32", hex(SHARED), "0x50"],
                         capture_output=True, text=True, timeout=60).stdout
    words = {}
    for addr, vals in re.findall(r"0x([0-9A-F]{8})\s*:\s*((?:[0-9A-F]{8}\s*)+)", re.sub(r"\x1b\[[0-9;]*m", "", out)):
        for i, v in enumerate(vals.split()):
            words[int(addr, 16) + 4 * i - SHARED] = int(v, 16)
    return {k: round(struct.unpack("<f", struct.pack("<I", words[o]))[0], 4) for k, o in OFF.items()}


def R(name):
    """Register index, or None when the register is not in the header."""
    try:
        return fu.register_index(name)
    except ValueError:
        return None


class Ds:
    def __init__(self, ip):
        self.s = socket.create_connection((ip, 2009), 5)
        self.tx(5, 0, 0)

    def tx(self, kind, addr, value=0, f=False):
        raw = struct.unpack("<I", struct.pack("<f", value))[0] if f else value
        self.s.sendall(struct.pack("<HHI", kind, addr, raw))
        st, _, val = struct.unpack("<hHI", self.s.recv(8))
        return st, (round(struct.unpack("<f", struct.pack("<I", val))[0], 4) if f else val)

    def reg(self, name, f=False):
        return self.tx(1, R(name), 0, f)[1]

    def par(self, idx, f=False):
        return self.tx(3, idx, 0, f)[1]

    def set_par(self, idx, value, f=False):
        return self.tx(4, idx, value, f)[0]

    def store(self, cmd, k):
        """Select set k, run Save (9) or Load (8), return PARAMS_STORE_STATUS."""
        self.tx(2, R("PARAMS_SET"), k)
        self.tx(0, cmd, 0)
        t0 = time.time()
        while time.time() - t0 < 10:
            st = self.reg("PARAMS_STORE_STATUS")
            if st != 1:
                return st
            time.sleep(0.1)
        return None



def main():
    ip = sys.argv[1]
    old = R("I_PS_INTERLOCK_VAL") is not None
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:40s} {detail}", flush=True)

    ds = Ds(ip)
    active = ds.reg("PARAMS_SET_ACTIVE")
    floats = (P_V_PS_SETPOINT, P_FF, P_KP, P_KI, P_V_LIM)
    orig = {i: ds.par(i, True) for i in floats}
    orig[P_FFD] = ds.par(P_FFD)
    print(f"# t_dup {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}; table {'old' if old else 'new'}; "
          f"active set {active}; machine {ds.reg('MACHINE_STATE')}; supervisor {ds.reg('SUPERVISOR_STATE')}; "
          f"I_PS_MEAS {ds.reg('I_PS_MEAS', True)}; parameters {orig}")

    # T3: the filter divider parameter is in force at once
    f0 = ds.reg("FEEDBACK_FILTER_FREQUENCY", True)
    ds.set_par(P_FFD, 64 if orig[P_FFD] != 64 else 128)
    time.sleep(0.5)
    f1 = ds.reg("FEEDBACK_FILTER_FREQUENCY", True)
    ds.set_par(P_FFD, orig[P_FFD])
    time.sleep(0.5)
    f2 = ds.reg("FEEDBACK_FILTER_FREQUENCY", True)
    check("T3 filter divider parameter in force", f1 != f0 and f2 == f0, f"{f0} -> {f1} -> {f2} Hz")

    # T4: a tune is kept by Save
    if old:
        ds.tx(2, R("KP"), 0.2, True)
    else:
        ds.set_par(P_KP, 0.2, True)
    st_s = ds.store(9, SPARE)
    ds.set_par(P_KP, orig[P_KP], True)
    st_l = ds.store(8, SPARE)
    kp = ds.par(P_KP, True)
    st_b = ds.store(8, active)
    if old:
        ds.tx(2, R("KP"), orig[P_KP], True)
    check("T4 tune kept by Save", kp == 0.2, f"save {st_s}, load {st_l}: parameter KP {kp}; back to set {active}: {st_b}")

    # T6: a loaded set starts at its own setpoint
    sp = 0.5 if orig[P_V_PS_SETPOINT] != 0.5 else 0.75
    ds.set_par(P_V_PS_SETPOINT, sp, True)
    st_s = ds.store(9, SPARE)
    ds.set_par(P_V_PS_SETPOINT, orig[P_V_PS_SETPOINT], True)
    r0 = ds.reg("V_PS_SETPOINT", True)
    st_l = ds.store(8, SPARE)
    time.sleep(0.2)
    r1, act = ds.reg("V_PS_SETPOINT", True), ds.reg("ACTIVE_SETPOINT", True)
    st_b = ds.store(8, active)
    ds.tx(2, R("V_PS_SETPOINT"), r0, True)
    check("T6 setpoint copied at Load", r1 == sp,
          f"save {st_s}, load {st_l}: register {r0} -> {r1} (ACTIVE_SETPOINT {act}); back to set {active}: {st_b}")

    # T1: the interlock limit parameter is in force at once (category A)
    s0 = shared()
    vlim = 4.25 if orig[P_V_LIM] != 4.25 else 4.5
    ds.set_par(P_V_LIM, vlim, True)
    time.sleep(0.5)
    s1 = shared()
    ds.set_par(P_V_LIM, orig[P_V_LIM], True)
    if old:
        ds.tx(2, R("V_PS_INTERLOCK_VAL"), orig[P_V_LIM], True)
    check("T1 limit parameter in force", s1["vout_setpoint_max"] == vlim,
          f"SHARED.vout_setpoint_max {s0['vout_setpoint_max']} -> {s1['vout_setpoint_max']} (parameter {vlim})")

    # T2: the gain parameters are in force at once (category B)
    want = {P_KP: orig[P_KP] + 0.05, P_KI: orig[P_KI] + 1.0, P_FF: 0.9 if orig[P_FF] != 0.9 else 0.8}
    for i, v in want.items():
        ds.set_par(i, v, True)
    time.sleep(0.5)
    s2 = shared()
    for i in want:
        ds.set_par(i, orig[i], True)
    got = (s2["kp"], s2["ki"], s2["feedforward_gain"])
    exp = tuple(round(want[i], 4) for i in (P_KP, P_KI, P_FF))
    check("T2 gain parameters in force", got == exp, f"SHARED kp, ki, ff {got} (parameters {exp})")

    end = {i: ds.par(i, True) for i in floats}
    end[P_FFD] = ds.par(P_FFD)
    print(f"      end: active set {ds.reg('PARAMS_SET_ACTIVE')}, selected {ds.reg('PARAMS_SET')}, "
          f"parameters {'unchanged' if end == orig else end}, INTERLOCKS 0x{ds.reg('INTERLOCKS'):X}")
    ds.s.close()
    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
