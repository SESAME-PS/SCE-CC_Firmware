#!/usr/bin/env python3
"""T10 test: the host tool from download to install, with release builds.

    t10_tool.py IP R1.fwu R2.fwu

The board runs release build R1 in bank 2 (SWAP_BANK = 0), written with the
probe. R2 is the same release build with another version. The test runs
fw_update.py as an operator does:
  1. fw_update.py IP R2.fwu --apply   (R1 -> R2, bank 2 -> bank 1)
  2. fw_update.py IP R1.fwu --apply   (R2 -> R1, bank 1 -> bank 2)
and then the USB console: sys-stats and task-stats (19 tasks) twice.
"""

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
import make_image as mi  # noqa: E402
from t8_apply import swap_bank_ob  # noqa: E402

TOOL = HERE.parents[1] / "fw_update" / "fw_update.py"
CON = HERE.parent / "Done" / "network_interface" / "con.py"


def main():
    ip, r1, r2 = sys.argv[1], sys.argv[2], sys.argv[3]
    v1, v2 = mi.parse_image(Path(r1).read_bytes())["fw_version"], mi.parse_image(Path(r2).read_bytes())["fw_version"]
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:30s} {detail}", flush=True)

    print(f"# t10_tool {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}; R1 0x{v1:04X}, R2 0x{v2:04X}")
    r = fu.fw_registers(ip)
    check("start: bank 2, SWAP_BANK 0", r["FW_ACTIVE_BANK"] == 2 and swap_bank_ob() == 0, fu.describe(r))

    for name, image, bank, other in [("R1 -> R2", r2, 1, v1), ("R2 -> R1", r1, 2, v2)]:
        t0 = time.time()
        p = subprocess.run([sys.executable, str(TOOL), ip, image, "--apply"], capture_output=True, text=True)
        took = time.time() - t0
        print("\n".join("      | " + line for line in (p.stdout + p.stderr).strip().splitlines()))
        r = fu.fw_registers(ip)
        check(name, p.returncode == 0 and "APPLY DONE" in p.stdout and r["FW_ACTIVE_BANK"] == bank and
              r["FW_UPDATE_STATE"] == fu.STATES.index("INSTALLED") and r["FW_OTHER_VERSION"] == other,
              f"exit {p.returncode}, {took:.0f} s from the start of the download to the new image; {fu.describe(r)}")
    check("end: SWAP_BANK 0", swap_bank_ob() == 0, "")

    # USB console with 19 tasks (task_stats_overflow fixed the buffer overflow)
    env = dict(os.environ, TMPDIR=tempfile.mkdtemp())
    for k in (1, 2):
        out = subprocess.run([sys.executable, str(CON), "-t", "4", "sys-stats", "task-stats"], capture_output=True,
                             text=True, env=env).stdout
        check(f"USB console call {k}", "Free Heap" in out and "[A] FW Update" in out, f"{len(out)} characters")
        time.sleep(5)

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
