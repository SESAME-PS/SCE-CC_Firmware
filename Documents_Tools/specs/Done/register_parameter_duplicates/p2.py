#!/usr/bin/env python3
"""REGRESSION P2: bad values over datastream TCP (port 2009).

    p2.py IP

Each register number comes from ds_sce2_cc_registers.h by name, so the
script stays correct when the register table changes. Use the header of the
build that is on the board.

- parameter 12 (I_PS_INTERLOCK_VAL) = NaN: refused, unchanged;
- register WAVEFORM_AMPLITUDE = infinity: refused, unchanged;
- a write to each read-only register in RO_NAMES: refused, unchanged;
- register WAVEFORM_AMPLITUDE = a finite value: accepted.
At the end each changed value is written back. Each case prints PASS or FAIL.
"""

import math
import socket
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = next(p for p in HERE.parents if p.name == "Documents_Tools")  # works before and after the move to specs/Done
sys.path.insert(0, str(TOOLS / "fw_update"))
import fw_update as fu  # noqa: E402

R = fu.register_index
WRITE_REGISTER_OK = 2              # datastream reply values; errors are negative
P_FLOAT = 12                       # I_PS_INTERLOCK_VAL parameter
REG = "WAVEFORM_AMPLITUDE"
RO_NAMES = ["FIRMWARE_VERSION", "INTERLOCKS", "ANA_I2C_STATUS", "ANA_GPIO_APPLIED", "FW_UPDATE_STATE", "FW_LAST_RESULT"]


class Ds:
    def __init__(self, ip):
        self.s = socket.create_connection((ip, 2009), 5)
        self.tx(5, 0, 0)

    def tx(self, kind, addr, value=0, f=False):
        raw = struct.unpack("<I", struct.pack("<f", value))[0] if f else value
        self.s.sendall(struct.pack("<HHI", kind, addr, raw))
        st, _, val = struct.unpack("<hHI", self.s.recv(8))
        return st, (round(struct.unpack("<f", struct.pack("<I", val))[0], 4) if f else val)


def main():
    ip = sys.argv[1]
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:34s} {detail}", flush=True)

    reg = R(REG)
    print(f"# p2 {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}; {REG} = register {reg}")
    ds = Ds(ip)
    p0 = ds.tx(3, P_FLOAT, 0, True)[1]
    r0 = ds.tx(1, reg, 0, True)[1]

    st = ds.tx(4, P_FLOAT, math.nan, True)[0]
    now = ds.tx(3, P_FLOAT, 0, True)[1]
    check(f"par {P_FLOAT} = NaN refused", st < 0 and now == p0, f"reply {st}; value {now} (was {p0})")

    st = ds.tx(2, reg, math.inf, True)[0]
    now = ds.tx(1, reg, 0, True)[1]
    check(f"reg {reg} = inf refused", st < 0 and now == r0, f"reply {st}; value {now} (was {r0})")

    for name in RO_NAMES:
        before = ds.tx(1, R(name))[1]
        st = ds.tx(2, R(name), 3)[0]
        after = ds.tx(1, R(name))[1]
        check(f"write RO {name}", st < 0 and after == before, f"reply {st}; {before} -> {after}")

    good = 0.5 if r0 != 0.5 else 0.25
    st = ds.tx(2, reg, good, True)[0]
    now = ds.tx(1, reg, 0, True)[1]
    check(f"reg {reg} = {good} accepted", st == WRITE_REGISTER_OK and now == good, f"reply {st}; value {now}")
    ds.tx(2, reg, r0, True)
    ds.s.close()
    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
