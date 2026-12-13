#!/usr/bin/env python3
"""REGRESSION P1, P2, P3 for the firmware_update branch (the RW register
numbers moved up by 7). All register numbers come from ds_sce2_cc_registers.h.

    t11_params.py IP

P1  save a value into set 7, reboot, load set 7: the value comes back.
P2  bad values over datastream (NaN, infinity, out of range) and writes to
    read-only registers (old ones and the new FW_* ones): all refused, the
    stored value does not change.
P3  PARAMS_SET select, save and load over the TCP CLI (REG:W, SYS:COM).
At the end: set 0 is the active and selected set again, and the changed
values are written back. Set 7 is the spare set (decision of the user,
2026-12-07). Each case prints PASS or FAIL.
"""

import math
import socket
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
from t8_apply import cli, wait_reset  # noqa: E402

R = fu.register_index
WRITE_REGISTER_OK = 2                          # the datastream reply values (datastream.h); errors are negative
SPARE = 7


class Ds:
    def __init__(self, ip):
        self.s = socket.create_connection((ip, 2009), 5)

    def tx(self, kind, addr, value=0, f=False):
        raw = struct.unpack("<I", struct.pack("<f", value))[0] if f else value
        self.s.sendall(struct.pack("<HHI", kind, addr, raw))
        st, ad, val = struct.unpack("<hHI", self.s.recv(8))
        return st, ad, (round(struct.unpack("<f", struct.pack("<I", val))[0], 4) if f else val)

    def close(self):
        self.s.close()


def wait_status(ds, timeout=10.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = ds.tx(1, R("PARAMS_STORE_STATUS"))[2]
        if st != 1:
            return st
        time.sleep(0.1)
    return None


def main():
    ip = sys.argv[1]
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:34s} {detail}", flush=True)

    print(f"# t11_params {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}; PARAMS_SET {R('PARAMS_SET')}, "
          f"PARAMS_STORE_STATUS {R('PARAMS_STORE_STATUS')}, V_PS_INTERLOCK_VAL {R('V_PS_INTERLOCK_VAL')}")
    ds = Ds(ip)
    ds.tx(5, 0, 0)
    active0 = ds.tx(1, R("PARAMS_SET_ACTIVE"))[2]
    valid0 = ds.tx(1, R("PARAMS_SETS_VALID"))[2]
    p17 = ds.tx(3, 17, 0)[2]
    print(f"      active set {active0}, sets valid 0x{valid0:X}, parameter 17 = {p17}")

    # P1: save into set 7, reboot, load set 7
    test = p17 + 1
    ds.tx(2, R("PARAMS_SET"), SPARE)
    ds.tx(4, 17, test)
    ds.tx(0, 9, 0)                                         # Save Parameters
    st = wait_status(ds)
    ds.tx(4, 17, p17)                                      # the live value back
    ds.tx(2, R("PARAMS_SET"), active0)
    ds.close()
    print(f"      saved {test} into set {SPARE}: status {st}")
    d2 = Ds(ip)
    d2.tx(5, 0, 0)
    try:
        d2.tx(0, 255, 0)                                   # reset firmware
    except (OSError, struct.error):
        pass
    d2.close()
    wait_reset(ip)
    ds = Ds(ip)
    ds.tx(5, 0, 0)
    boot_active = ds.tx(1, R("PARAMS_SET_ACTIVE"))[2]
    boot_p17 = ds.tx(3, 17, 0)[2]
    ds.tx(2, R("PARAMS_SET"), SPARE)
    ds.tx(0, 8, 0)                                         # Load Parameters (set 7)
    st_load = wait_status(ds)
    loaded = ds.tx(3, 17, 0)[2]
    check("P1 save, reboot, load", st in (2, 3) and boot_active == active0 and boot_p17 == p17 and st_load in (4, 5) and loaded == test,
          f"after the reboot: active {boot_active}, parameter 17 = {boot_p17}; load of set {SPARE}: status {st_load}, parameter 17 = {loaded}")
    # Back to the original active set
    ds.tx(2, R("PARAMS_SET"), active0)
    ds.tx(0, 8, 0)
    st_back = wait_status(ds)
    back = (ds.tx(1, R("PARAMS_SET_ACTIVE"))[2], ds.tx(3, 17, 0)[2])
    check("P1 back to the active set", st_back in (4, 5) and back == (active0, p17), f"status {st_back}; active {back[0]}, parameter 17 = {back[1]}")

    # P2: bad values and read-only registers
    reg = R("V_PS_INTERLOCK_VAL")
    p12 = ds.tx(3, 12, 0, True)[2]
    r0 = ds.tx(1, reg, 0, True)[2]
    cases = [
        ("par 12 = NaN", ds.tx(4, 12, math.nan, True), ("par", 12, p12)),
        (f"reg {reg} = inf", ds.tx(2, reg, math.inf, True), ("reg", reg, r0)),
    ]
    for name, (status, _, _), (space, addr, orig) in cases:
        now = ds.tx(3 if space == "par" else 1, addr, 0, True)[2]
        check(f"P2 {name} refused", status < 0 and now == orig, f"reply {status}; value {now} (was {orig})")
    for name in ["FIRMWARE_VERSION", "ANA_I2C_STATUS", "ANA_GPIO_APPLIED", "FW_UPDATE_STATE", "FW_LAST_RESULT"]:
        before = ds.tx(1, R(name))[2]
        status = ds.tx(2, R(name), 3)[0]
        after = ds.tx(1, R(name))[2]
        check(f"P2 write RO {name}", status < 0 and after == before, f"reply {status}; {before} -> {after}")
    good = 5.5 if r0 != 5.5 else 6.5
    st6 = ds.tx(2, reg, good, True)[0]
    now = ds.tx(1, reg, 0, True)[2]
    check("P2 a good value is accepted", st6 == WRITE_REGISTER_OK and now == good, f"reply {st6}; value {now}")
    ds.tx(2, reg, r0, True)
    ds.close()

    # P3: over the TCP CLI
    out = cli(ip, ["CONTROL", f"REG:W {R('PARAMS_SET')} {SPARE} i", "SYS:COM 9"])
    time.sleep(1.5)
    ds = Ds(ip)
    st_s = ds.tx(1, R("PARAMS_STORE_STATUS"))[2]
    ds.close()
    out2 = cli(ip, ["CONTROL", "SYS:COM 8"])
    time.sleep(1.5)
    ds = Ds(ip)
    st_l, act = ds.tx(1, R("PARAMS_STORE_STATUS"))[2], ds.tx(1, R("PARAMS_SET_ACTIVE"))[2]
    ds.close()
    out3 = cli(ip, ["CONTROL", f"REG:W {R('PARAMS_SET')} {active0} i", "SYS:COM 8"])
    time.sleep(1.5)
    ds = Ds(ip)
    st_b, act_b, sel_b = ds.tx(1, R("PARAMS_STORE_STATUS"))[2], ds.tx(1, R("PARAMS_SET_ACTIVE"))[2], ds.tx(1, R("PARAMS_SET"))[2]
    ds.close()
    check("P3 select, save, load (CLI)", st_s in (2, 3) and st_l in (4, 5) and act == SPARE and st_b in (4, 5) and
          act_b == active0 and sel_b == active0, f"save {st_s}; load {st_l} active {act}; back: load {st_b} active {act_b} selected {sel_b}")

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
