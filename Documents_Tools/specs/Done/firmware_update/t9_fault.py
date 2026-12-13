#!/usr/bin/env python3
"""T9 test: a failed install (test build FW_UPDATE_TEST_RESET + FW_FLASH_TEST).

    t9_fault.py IP A.fwu B.fwu

The board runs test image A in bank 2 (SWAP_BANK = 0). FWT:FAULT n makes the
next apply fail once:
  1  one byte changes on its way into the inactive bank: the check after the
     copy finds it (VERIFY). Expect: no swap, no reset, state STAGED, last
     result FAILED, WARNINGS bit 9 set, no rollback image. Apply again: works.
  2  one byte of the slot read changes: the first CRC check finds it
     (BAD_CRC). Expect: state FAILED, warning, apply refused (NOT_STAGED)
     until a new download.
At the end the board runs A in bank 2 again, with B staged.
"""

import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
from t8_apply import cli, ds_command, reg, wait_reset, swap_bank_ob, active_crc, OK_REPLY, ERROR_REPLY, ST, E  # noqa: E402

WARN_BIT = 1 << 9


def wait_done(ip, timeout=60.0):
    """Wait until the install stops without a reset (state not INSTALLING)."""
    t0 = time.time()
    time.sleep(2.0)
    while time.time() - t0 < timeout:
        r = fu.fw_registers(ip)
        if r["FW_UPDATE_STATE"] != ST["INSTALLING"]:
            return r, time.time() - t0
        time.sleep(1.0)
    return fu.fw_registers(ip), None


def main():
    ip, img_a, img_b = sys.argv[1], Path(sys.argv[2]).read_bytes(), Path(sys.argv[3]).read_bytes()
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:34s} {detail}", flush=True)

    print(f"# t9_fault {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}")
    bank0, crc0 = active_crc(ip)
    check("start: bank 2, SWAP_BANK 0", bank0 == 2 and swap_bank_ob() == 0, f"bank {bank0}, CRC 0x{crc0 or 0:08X}")

    # Fault 1: the copy differs
    res = fu.send_image(ip, img_b)
    cli(ip, ["FWT:FAULT 1"])
    st = ds_command(ip, 20)
    r, t = wait_done(ip)
    bank, crc = active_crc(ip)
    warn = reg(ip, "WARNINGS")
    check("fault 1: refused copy", res.ok and st == OK_REPLY and t is not None and r["FW_UPDATE_ERROR"] == E["VERIFY"] and
          r["FW_UPDATE_STATE"] == ST["STAGED"] and r["FW_LAST_RESULT"] == ST["FAILED"] and bank == 2 and crc == crc0 and
          warn & WARN_BIT, f"{fu.describe(r)}; WARNINGS 0x{warn:X}; no reset, ended after {t if t is None else round(t, 1)} s")
    check("fault 1: SWAP_BANK still 0", swap_bank_ob() == 0, "")
    st = ds_command(ip, 21)
    r = fu.fw_registers(ip)
    check("fault 1: no rollback image", st == ERROR_REPLY and r["FW_UPDATE_ERROR"] == E["NO_ROLLBACK"], fu.describe(r))
    time.sleep(5)
    warn = reg(ip, "WARNINGS")
    check("fault 1: warning still latched", warn & WARN_BIT, f"WARNINGS 0x{warn:X}, 5 s and one refused command later")
    st = ds_command(ip, 20)
    gone = wait_reset(ip)
    r = fu.fw_registers(ip)
    check("fault 1: apply again works", st == OK_REPLY and r["FW_ACTIVE_BANK"] == 1 and r["FW_UPDATE_STATE"] == ST["INSTALLED"],
          f"reset after {gone if gone is None else round(gone, 1)} s; {fu.describe(r)}")
    warn = reg(ip, "WARNINGS")
    print(f"      after the reboot of the good apply: WARNINGS 0x{warn:X} (a reboot starts the warnings again)")
    st = ds_command(ip, 21)
    wait_reset(ip)
    bank, crc = active_crc(ip)
    check("back to A", st == OK_REPLY and bank == 2 and crc == crc0, f"bank {bank}")
    print(f"      after the reboot of the rollback: WARNINGS 0x{reg(ip, 'WARNINGS'):X}")

    # Fault 2: the staged image is bad
    res = fu.send_image(ip, img_b)
    cli(ip, ["FWT:FAULT 2"])
    st = ds_command(ip, 20)
    r, t = wait_done(ip)
    bank, crc = active_crc(ip)
    warn = reg(ip, "WARNINGS")
    check("fault 2: bad staged image", res.ok and st == OK_REPLY and r["FW_UPDATE_ERROR"] == E["BAD_CRC"] and
          r["FW_UPDATE_STATE"] == ST["FAILED"] and bank == 2 and crc == crc0 and warn & WARN_BIT,
          f"{fu.describe(r)}; WARNINGS 0x{warn:X}")
    st = ds_command(ip, 20)
    r = fu.fw_registers(ip)
    check("fault 2: apply refused", st == ERROR_REPLY and r["FW_UPDATE_ERROR"] == E["NOT_STAGED"], fu.describe(r))
    res = fu.send_image(ip, img_b)
    r = fu.fw_registers(ip)
    check("fault 2: new download", res.ok and r["FW_UPDATE_STATE"] == ST["STAGED"], fu.describe(r))
    check("end: bank 2, SWAP_BANK 0", r["FW_ACTIVE_BANK"] == 2 and swap_bank_ob() == 0, "")

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
