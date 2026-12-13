#!/usr/bin/env python3
"""T5 test: QSPI staging through the flash store task (test build FW_STAGE_TEST).

    t5_stage.py IP [--before] [--seed N] [--len N]

--before   only send the FWT commands once (the board without T5 must not know them)
--scan     only read the QSPI 0x00100000-0x00301FFF (no write): the count of
           bytes that are not 0xFF in each 64 KB block, and the update record

Steps of the full test:
 1. FWT:SCAN, FWT:REC: the slot and the record before the first write.
 2. FWT:STAGE of a pattern (896 KB). 3 s after the start, a parameter save
    (datastream system command 9) runs on the same chip; its status is read.
 3. FWT:CHECK: no bad page, and the CRC is the CRC that the host calculates.
 4. FWT:REC 1: write a record (state STAGED) and read it back.
 5. Reboot (system command 255), then FWT:CHECK and FWT:REC again, and the
    parameter store registers.
 6. FWT:REC 0: leave the record in state IDLE.
Each step prints PASS or FAIL. The exit code is the number of failures.
"""

import argparse
import re
import socket
import struct
import threading
import time
import zlib
from pathlib import Path

CLI_PORT, DS_PORT = 2008, 2009
REGS_H = Path(__file__).resolve().parents[3] / "CM4/application/header/ds_sce2_cc_registers.h"


def reg_index(name):
    """Index of a register in REGS: the 32-bit word of the field in the
    struct. An array field (for example ADC[8]) takes one word per element."""
    text = REGS_H.read_text()
    body = text[text.index("{", text.index("typedef struct")):]
    body = re.sub(r"/\*.*?\*/", "", body[:body.index("}")], flags=re.S)
    body = re.sub(r"//.*", "", body)
    names = []
    for kind, field, count in re.findall(r"\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        names += [field] * int(count or 1)
    return names.index(name)


def pattern_crc(length, seed):
    """CRC-32 of the xorshift32 pattern of the firmware test code."""
    state, out = seed, bytearray()
    for _ in range(0, length, 4):
        state ^= (state << 13) & 0xFFFFFFFF
        state ^= state >> 17
        state ^= (state << 5) & 0xFFFFFFFF
        out += struct.pack("<I", state)
    return zlib.crc32(bytes(out[:length])) & 0xFFFFFFFF


class Cli:
    """TCP CLI session: one command, wait for the reply line."""

    def __init__(self, ip):
        self.s = socket.create_connection((ip, CLI_PORT), 5)
        self.read(0.5)

    def read(self, quiet):
        self.s.settimeout(quiet)
        out = b""
        try:
            while True:
                d = self.s.recv(4096)
                if not d:
                    break
                out += d
        except socket.timeout:
            pass
        return out.decode(errors="replace").replace("\r", "").strip()

    def cmd(self, line, wait=60.0, expect="result"):
        """Send a line; wait up to `wait` s for a reply that has `expect`."""
        self.s.sendall((line + "\r\n").encode())
        end, out = time.time() + wait, ""
        while time.time() < end and expect not in out and "not recognised" not in out.lower():
            out += self.read(0.5)
        return out


class Ds:
    """Datastream TCP session (8-byte records: type, address, value)."""

    def __init__(self, ip):
        self.s = socket.create_connection((ip, DS_PORT), 5)

    def tx(self, kind, addr, value=0):
        self.s.sendall(struct.pack("<HHI", kind, addr, value))
        return struct.unpack("<hHI", self.s.recv(8))


def check(name, ok, detail, results):
    results.append(ok)
    print(f"{'PASS' if ok else 'FAIL'}  {name}: {detail}")


def num(pattern, text, default=None):
    m = re.search(pattern, text)
    return int(m.group(1), 0) if m else default


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ip")
    ap.add_argument("--before", action="store_true")
    ap.add_argument("--scan", action="store_true")
    ap.add_argument("--seed", type=int, default=0x5CE2)
    ap.add_argument("--len", type=int, default=0xE0000)
    a = ap.parse_args()
    results = []
    cli = Cli(a.ip)
    print(f"# t5_stage {time.strftime('%Y-%m-%d %H:%M:%S')} ip {a.ip} len {a.len} seed 0x{a.seed:X}")

    if a.before:
        for line in ["FWT:SCAN", f"FWT:STAGE {a.len} {a.seed}", "FWT:REC"]:
            out = cli.cmd(line, wait=5)
            check(line, "result" not in out, f"reply: {out[-120:]!r}", results)
        return results.count(False)

    # 1. Before the first write: the whole update area of the QSPI
    out = cli.cmd("FWT:SCAN 0x00100000 0x00202000", wait=120, expect="scan result")
    print(out)
    check("scan", num(r"scan result (\d+)", out) == 0, out.splitlines()[-1] if out else "", results)
    out = cli.cmd("FWT:REC", wait=10, expect="CRC")
    print("      record before:", out.splitlines()[-1] if out else "no reply")
    if a.scan:
        return results.count(False)

    # 2. Stage, with a parameter save on the same chip during the staging.
    # The save goes into the spare set SPARE_SET (decision of the user,
    # 2026-12-07): select it, save, then select the old set again. The test
    # stops if the spare set already holds data.
    SPARE_SET = 7
    ds = Ds(a.ip)
    ds.tx(5, 0, 0)                                      # take control
    set_reg = reg_index("PARAMS_SET")
    valid = ds.tx(1, reg_index("PARAMS_SETS_VALID"))[2]
    old_set = ds.tx(1, set_reg)[2]
    print(f"      PARAMS_SETS_VALID 0x{valid:X}, PARAMS_SET {old_set}")
    if valid & (1 << SPARE_SET):
        check("spare set is empty", False, f"set {SPARE_SET} holds data: no save, test stopped", results)
        return results.count(False)
    ds.tx(2, set_reg, SPARE_SET)
    save = {}

    # The datastream server serves one client: the thread uses the same
    # connection; the main thread does not use it during the staging.
    def parameter_save():
        time.sleep(3.0)
        save["reply"] = ds.tx(0, 9, 0)                  # Save Parameters
        status_reg, t0 = reg_index("PARAMS_STORE_STATUS"), time.time()
        while time.time() - t0 < 20:
            st = ds.tx(1, status_reg)[2]
            if st not in (0, 1):                        # not idle, not busy
                save["status"], save["time"] = st, time.time() - t0
                break
            time.sleep(0.05)

    th = threading.Thread(target=parameter_save)
    t_stage = time.time()
    th.start()
    out = cli.cmd(f"FWT:STAGE {a.len} {a.seed}", wait=120)
    t_stage = time.time() - t_stage
    th.join()
    ds.tx(2, set_reg, old_set)
    back = ds.tx(1, set_reg)[2]
    check("old set selected again", back == old_set, f"PARAMS_SET {back}", results)
    line = out.splitlines()[-1] if out else ""
    expect_crc = pattern_crc(a.len, a.seed)
    check("stage", num(r"stage result (\d+)", line) == 0 and num(r"CRC (0x[0-9A-F]+)", line) == expect_crc,
          f"{line} (host CRC 0x{expect_crc:08X})", results)
    # The save starts 3 s after the staging; it must end before the staging ends.
    check("parameter save during the staging", save.get("status") in (2, 3) and 3.0 + save.get("time", 99) < t_stage,
          f"reply {save.get('reply')}, status {save.get('status')} {save.get('time', 0):.2f} s after its start "
          f"(3 s after the staging start); staging took {t_stage:.1f} s", results)

    # 3. Read back
    out = cli.cmd(f"FWT:CHECK {a.len} {a.seed}", wait=120)
    line = out.splitlines()[-1] if out else ""
    check("check", num(r"check result (\d+)", line) == 0 and num(r"bad pages (\d+)", line) == 0 and
          num(r"CRC (0x[0-9A-F]+)", line) == expect_crc, line, results)

    # 4. Record
    out = cli.cmd("FWT:REC 1", wait=10, expect="CRC")
    line = out.splitlines()[-1] if out else ""
    check("record write and read", num(r"write (\d+)", line) == 0 and num(r"read (\d+)", line) == 0 and
          num(r"state (\d+)", line) == 1, line, results)

    # 5. Reboot, then the same checks
    try:
        ds.tx(0, 255, 0)                                # reset; the reply may not come
    except (OSError, struct.error):
        pass
    ds.s.close()
    time.sleep(15)
    cli = Cli(a.ip)
    out = cli.cmd(f"FWT:CHECK {a.len} {a.seed}", wait=120)
    line = out.splitlines()[-1] if out else ""
    check("check after reboot", num(r"bad pages (\d+)", line) == 0 and num(r"CRC (0x[0-9A-F]+)", line) == expect_crc,
          line, results)
    out = cli.cmd("FWT:REC", wait=10, expect="CRC")
    line = out.splitlines()[-1] if out else ""
    check("record after reboot", num(r"state (\d+)", line) == 1, line, results)
    ds = Ds(a.ip)
    st, valid = ds.tx(1, reg_index("PARAMS_STORE_STATUS"))[2], ds.tx(1, reg_index("PARAMS_SETS_VALID"))[2]
    warn = ds.tx(1, reg_index("WARNINGS"))[2]
    check("parameter store after reboot", st in (4, 6) and (warn & 0xE0) == 0 and (valid & (1 << SPARE_SET)),
          f"PARAMS_STORE_STATUS {st}, PARAMS_SETS_VALID 0x{valid:X} (set {SPARE_SET} now valid), WARNINGS 0x{warn:X}",
          results)

    # 6. Leave the record in state IDLE
    out = cli.cmd("FWT:REC 0", wait=10, expect="CRC")
    print("      record at the end:", out.splitlines()[-1] if out else "no reply")
    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    raise SystemExit(main())
