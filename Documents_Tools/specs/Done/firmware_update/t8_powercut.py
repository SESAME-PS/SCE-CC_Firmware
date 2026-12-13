#!/usr/bin/env python3
"""T8 test: two real power cuts by the operator (interactive; run it in a terminal).

    t8_powercut.py IP B.fwu [LOG]

The board runs test image A (FW_UPDATE_TEST_RESET + FW_FLASH_TEST) in physical
bank 2, SWAP_BANK = 0. B is the same build with another version.

Cut 1 (step A3): the apply erases and copies (about 11 s). When the terminal
shows CUT THE POWER NOW, cut the board power. Then power it on again.
Expect: A runs in bank 2, state STAGED.

Cut 2 (steps A5/A6): the apply holds 30 s just after the record says SWAPPING,
before the option-byte change. When the terminal shows CUT THE POWER NOW, cut
the power. Then power it on again. Expect: A runs in bank 2, INSTALL_READY.

After each cut the script installs B (one more apply) and rolls back, to show
that the board recovers. At the end A runs in bank 2, SWAP_BANK = 0.
"""

import glob
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
from t8_apply import cli, ds_command, wait_reset, swap_bank_ob, active_crc, OK_REPLY, ST  # noqa: E402

LOG = None
results = []


def say(text=""):
    print(text, flush=True)
    LOG.write(text + "\n")
    LOG.flush()


def check(name, ok, detail):
    results.append(ok)
    say(f"{'PASS' if ok else 'FAIL'}  {name:34s} {detail}")


def wait_enter(text):
    say(f"\n>>> {text}")
    input(">>> Press ENTER: ")
    say(">>> ENTER")


def wait_board(ip, timeout=300.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        r = fu.fw_registers(ip) if _answers(ip) else None
        if r is not None:
            time.sleep(2.0)
            return fu.fw_registers(ip)
        time.sleep(1.0)
    return None


def _answers(ip):
    try:
        fu.fw_registers(ip)
        return True
    except OSError:
        return False


def watch_and_cut(ip, when):
    """Show the state live; ask for the cut when `when(state, progress)` is true.
    Return the last state seen before the board went away."""
    asked, last = False, None
    while True:
        try:
            r = fu.fw_registers(ip)
            progress = reg_progress(ip)
        except OSError:
            say("      the board does not answer (power off?)")
            time.sleep(3.0)
            return last
        last = (fu.STATES[r["FW_UPDATE_STATE"]] if r["FW_UPDATE_STATE"] < len(fu.STATES) else r["FW_UPDATE_STATE"], progress)
        line = f"      state {last[0]:13s} progress {progress:7d}"
        if when(*last) and not asked:
            say("\n" + "=" * 50 + "\n   CUT THE POWER NOW\n" + "=" * 50)
            asked = True
        print(line, flush=True)
        time.sleep(0.4)


def reg_progress(ip):
    ds = fu.Datastream(ip, timeout=2)
    try:
        return ds.tx(1, fu.register_index("FW_UPDATE_PROGRESS"))[2]
    finally:
        ds.close()


def usb_present():
    """The USB console device of the board (it disappears when the MCU has no power)."""
    return bool(glob.glob("/dev/serial/by-id/usb-STMicroelectronics_SCE2*"))


def uptime(ip):
    out = cli(ip, ["sys-stats"])
    m = re.search(r"Time since startup \[s\]:\s+([0-9.]+)", out)
    return float(m.group(1)) if m else None


def power_checks(ip, label, usb_seen_off):
    up = uptime(ip)
    check(f"{label}: the MCU lost power", usb_seen_off and up is not None and up < 120,
          f"USB console gone during the cut: {usb_seen_off}; uptime after it {up} s")


def recover(ip, label):
    """One more apply (B), then a rollback to A."""
    st = ds_command(ip, 20)
    wait_reset(ip)
    r = fu.fw_registers(ip)
    check(f"{label}: apply after the cut", st == OK_REPLY and r["FW_ACTIVE_BANK"] == 1 and
          r["FW_UPDATE_STATE"] == ST["INSTALLED"], fu.describe(r))
    st = ds_command(ip, 21)
    wait_reset(ip)
    r = fu.fw_registers(ip)
    check(f"{label}: rollback to A", st == OK_REPLY and r["FW_ACTIVE_BANK"] == 2, fu.describe(r))


def main():
    global LOG
    ip, img_b = sys.argv[1], Path(sys.argv[2]).read_bytes()
    LOG = open(sys.argv[3] if len(sys.argv) > 3 else HERE / "logs" / "t8_powercut.log", "a")
    say(f"# t8_powercut {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}")
    bank, crc_a = active_crc(ip)
    check("start: bank 2, SWAP_BANK 0", bank == 2 and swap_bank_ob() == 0, f"bank {bank}, CRC 0x{crc_a or 0:08X}")

    # Cut 1: during the erase and the copy (A2-A3)
    res = fu.send_image(ip, img_b)
    check("cut 1: download B", res.ok, str(res))
    wait_enter("CUT 1. When you press ENTER, the board starts the apply. Keep your hand on the power. "
               "Cut the power when the terminal shows CUT THE POWER NOW.")
    st = ds_command(ip, 20)
    t0 = time.time()
    last = watch_and_cut(ip, lambda state, progress: state == "INSTALLING" and time.time() - t0 > 2.0)
    say(f"      last state before the cut: {last}, {time.time() - t0:.1f} s after the apply")
    usb_off = not usb_present()
    say(f"      USB console device present now: {not usb_off}")
    wait_enter("Power the board on again.")
    r = wait_board(ip)
    power_checks(ip, "cut 1", usb_off)
    bank, crc = active_crc(ip)
    check("cut 1: A boots in bank 2", r is not None and bank == 2 and crc == crc_a and
          r["FW_UPDATE_STATE"] == ST["STAGED"] and swap_bank_ob() == 0, f"{fu.describe(r)}; A runs: {crc == crc_a}")
    recover(ip, "cut 1")

    # Cut 2: in the hold after the record SWAPPING, before the option bytes (A5-A6)
    res = fu.send_image(ip, img_b)
    check("cut 2: download B", res.ok, str(res))
    cli(ip, ["FWT:HOLDAT 5 30"])
    wait_enter("CUT 2. When you press ENTER, the board starts the apply. After the copy (about 11 s) it holds 30 s. "
               "Cut the power when the terminal shows CUT THE POWER NOW.")
    st = ds_command(ip, 20)
    t0 = time.time()
    last = watch_and_cut(ip, lambda state, progress: state == "SWAPPING")
    say(f"      last state before the cut: {last}, {time.time() - t0:.1f} s after the apply")
    usb_off = not usb_present()
    say(f"      USB console device present now: {not usb_off}")
    wait_enter("Power the board on again.")
    r = wait_board(ip)
    power_checks(ip, "cut 2", usb_off)
    bank, crc = active_crc(ip)
    check("cut 2: A boots in bank 2", r is not None and bank == 2 and crc == crc_a and
          r["FW_UPDATE_STATE"] == ST["INSTALL_READY"] and swap_bank_ob() == 0, f"{fu.describe(r)}; A runs: {crc == crc_a}")
    recover(ip, "cut 2")

    check("end: bank 2, SWAP_BANK 0", fu.fw_registers(ip)["FW_ACTIVE_BANK"] == 2 and swap_bank_ob() == 0, "")
    say(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
