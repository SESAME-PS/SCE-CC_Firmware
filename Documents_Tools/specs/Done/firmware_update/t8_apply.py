#!/usr/bin/env python3
"""T8 test: apply, install, bank swap, rollback, and a reset at each step.

    t8_apply.py IP A.fwu B.fwu [--before]

The board must run image A (test build FW_UPDATE_TEST_RESET + FW_FLASH_TEST)
in physical bank 2 with SWAP_BANK = 0. B is the same build with another
version. At the end the board runs A in bank 2 again, SWAP_BANK = 0.

--before   only check that the board (master) refuses command 20 and FW:APPLY

Each case prints PASS or FAIL; the exit code is the number of failures.
"""

import argparse
import re
import socket
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "fw_update"))
import fw_update as fu  # noqa: E402
import make_image as mi  # noqa: E402

CLI_TOOL = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"
ST = {n: i for i, n in enumerate(fu.STATES)}
E = {n: i for i, n in enumerate(fu.ERRORS)}
OK_REPLY, ERROR_REPLY, CONTROL_REPLY = 0, -1, -6


def cli(ip, lines, wait=10.0):
    """TCP CLI: send each line; return the reply of the last one (read until
    the board is quiet for 0.5 s after it answered, at most `wait` s)."""
    s = socket.create_connection((ip, 2008), 5)
    s.settimeout(0.5)

    def read(limit):
        out, end = "", time.time() + limit
        while time.time() < end:
            try:
                d = s.recv(4096)
                if not d:
                    break
                out += d.decode(errors="replace")
            except socket.timeout:
                if out:
                    break
        return out

    read(1.0)                                       # the welcome text
    out = ""
    for line in lines:
        s.sendall((line + "\r\n").encode())
        out = read(wait)
    s.close()
    return out.replace("\r", "").strip()


def ds_command(ip, command, control=True):
    ds = fu.Datastream(ip)
    try:
        if control:
            ds.tx(5, 0, 0)
        return ds.tx(0, command, 0)[0]
    finally:
        ds.close()


def reg(ip, name):
    ds = fu.Datastream(ip)
    try:
        return ds.tx(1, fu.register_index(name))[2]
    finally:
        ds.close()


def answers(ip):
    try:
        return fu.fw_registers(ip)
    except OSError:
        return None


def wait_reset(ip, timeout=90.0):
    """Wait until the board goes away (reset) and comes back. Return the
    seconds to the reset, or None if no reset came."""
    t0, gone = time.time(), None
    while time.time() - t0 < timeout:
        if answers(ip) is None:
            gone = time.time() - t0
            break
        time.sleep(0.5)
    if gone is None:
        return None
    while time.time() - t0 < timeout + 30:
        time.sleep(1.0)
        if answers(ip) is not None:
            time.sleep(2.0)
            return gone
    return gone


def swap_bank_ob():
    out = subprocess.run([CLI_TOOL, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-ob", "displ"],
                         capture_output=True, text=True).stdout
    m = re.search(r"SWAP_BANK\s*:\s*0x(\d)", re.sub(r"\x1b\[[0-9;]*m", "", out))
    return int(m.group(1)) if m else None


def active_crc(ip):
    out = cli(ip, ["FWT:CRC"])
    m = re.search(r"active bank (\d+): CRC (0x[0-9A-F]+)", out)
    return (int(m.group(1)), int(m.group(2), 16)) if m else (None, None)


def padded_crc(image):
    payload = image[64:]
    return zlib.crc32(payload + b"\xff" * (mi.constants()["MAX_LENGTH"] - len(payload))) & 0xFFFFFFFF


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ip")
    ap.add_argument("image_a")
    ap.add_argument("image_b")
    ap.add_argument("--before", action="store_true")
    a = ap.parse_args()
    img_a, img_b = Path(a.image_a).read_bytes(), Path(a.image_b).read_bytes()
    crc_a, crc_b = padded_crc(img_a), padded_crc(img_b)
    ver_a, ver_b = mi.parse_image(img_a)["fw_version"], mi.parse_image(img_b)["fw_version"]
    results = []
    ip = a.ip

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:34s} {detail}", flush=True)

    def state():
        r = fu.fw_registers(ip)
        return r, fu.describe(r)

    print(f"# t8_apply {time.strftime('%Y-%m-%d %H:%M:%S')} ip {ip}; A version 0x{ver_a:04X} bank CRC 0x{crc_a:08X}; "
          f"B version 0x{ver_b:04X} bank CRC 0x{crc_b:08X}")

    if a.before:
        check("command 20 refused", ds_command(ip, 20) == ERROR_REPLY, "datastream system command 20")
        out = cli(ip, ["CONTROL", "FW:APPLY"])
        check("FW:APPLY unknown", "not recognised" in out.lower(), out.splitlines()[-1] if out else "")
        return results.count(False)

    # 0. Start state. The probe wrote A from the .hex, which leaves the gap
    # before the CM7 code erased (0xFF); the .bin payload has zeros there. So
    # the bank CRC of the probe-written A is taken from the board.
    bank, crc = active_crc(ip)
    check("start: bank 2, SWAP_BANK 0", bank == 2 and crc is not None and swap_bank_ob() == 0, f"bank {bank}, CRC 0x{crc or 0:08X}")
    crc_a = crc

    # 1. Refusals
    res = fu.send_image(ip, img_a[:64] + bytes([img_a[64] ^ 1]) + img_a[65:])   # wrong CRC: the slot is empty
    st = ds_command(ip, 20)
    r, d = state()
    check("apply, nothing staged", st == ERROR_REPLY and r["FW_UPDATE_ERROR"] == E["NOT_STAGED"], f"reply {st}; {d}")
    st = ds_command(ip, 21)
    r, d = state()
    check("rollback, no rollback image", st == ERROR_REPLY and r["FW_UPDATE_ERROR"] == E["NO_ROLLBACK"], f"reply {st}; {d}")
    res = fu.send_image(ip, img_b)
    check("download B", res.ok, str(res))
    cli(ip, ["CONTROL"])                                              # the TCP CLI takes control
    st = ds_command(ip, 20, control=False)
    check("apply, not in control", st == CONTROL_REPLY and answers(ip)["FW_ACTIVE_BANK"] == 2, f"reply {st}")
    # Not testable on this rig: the machine task is not created (machine_task
    # fault A). Commands 1, 2, 3, 5 halt CM4 (notify to a NULL task), and the
    # soft interlock (4) does not change MACHINE_STATE, which stays OFF. So the
    # STATE refusal and an apply or rollback in INTERLOCK are not tested here.
    print(f"      MACHINE_STATE {reg(ip, 'MACHINE_STATE')} (stays OFF on this firmware)")

    # 2. A reset at each step: the board boots image A each time
    for step, expect in [(1, "STAGED"), (2, "STAGED"), (3, "STAGED"), (4, "STAGED"), (5, "INSTALL_READY"), (6, "INSTALL_READY")]:
        cli(ip, [f"FWT:CUTAT {step}"])
        st = ds_command(ip, 20)
        gone = wait_reset(ip)
        r, d = state()
        bank, crc = active_crc(ip)
        check(f"reset at step {step}", st == OK_REPLY and gone is not None and bank == 2 and crc == crc_a and
              r["FW_UPDATE_STATE"] == ST[expect], f"reset after {gone if gone is None else round(gone, 1)} s; A runs: {crc == crc_a}; {d}")
    check("SWAP_BANK after the resets", swap_bank_ob() == 0, "0 expected")

    # 3. Install from INSTALL_READY (the copy is checked again), in OFF
    st = ds_command(ip, 20)
    gone = wait_reset(ip)
    r, d = state()
    bank, crc = active_crc(ip)
    check("install B (from INSTALL_READY)", st == OK_REPLY and bank == 1 and crc == crc_b and r["FW_UPDATE_STATE"] == ST["INSTALLED"] and
          r["FW_LAST_RESULT"] == ST["INSTALLED"] and r["FW_OTHER_VERSION"] == ver_a, f"reset after {gone} s; bank {bank}; {d}")
    check("SWAP_BANK = 1", swap_bank_ob() == 1, "")

    # 4. Rollback (OFF)
    st = ds_command(ip, 21)
    gone = wait_reset(ip)
    r, d = state()
    bank, crc = active_crc(ip)
    check("rollback to A", st == OK_REPLY and bank == 2 and crc == crc_a and
          r["FW_UPDATE_STATE"] == ST["ROLLED_BACK"] and r["FW_OTHER_VERSION"] == ver_b, f"reset after {gone} s; bank {bank}; {d}")
    check("SWAP_BANK = 0", swap_bank_ob() == 0, "")

    # 5. The whole path again: download B, install from STAGED, then rollback in OFF
    res = fu.send_image(ip, img_b)
    st = ds_command(ip, 20)
    t0 = time.time()
    gone = wait_reset(ip)
    r, d = state()
    bank, crc = active_crc(ip)
    check("install B (from STAGED)", res.ok and st == OK_REPLY and bank == 1 and crc == crc_b and
          r["FW_UPDATE_STATE"] == ST["INSTALLED"], f"copy and swap took {gone if gone is None else round(gone, 1)} s; {d}")
    st = ds_command(ip, 21)
    gone = wait_reset(ip)
    r, d = state()
    bank, crc = active_crc(ip)
    check("rollback to A again", st == OK_REPLY and bank == 2 and crc == crc_a and r["FW_UPDATE_STATE"] == ST["ROLLED_BACK"], d)
    check("end: SWAP_BANK = 0", swap_bank_ob() == 0, "")

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
