#!/usr/bin/env python3
"""Send a firmware update image (.fwu) to an SCE2-CC board.

    fw_update.py IP FILE.fwu [--apply]   send (and install) an image
    fw_update.py IP --apply              install the image that is staged
    fw_update.py IP --rollback           swap back to the image in the other bank

The tool checks the image first (make_image.py --check), then sends the
header and the payload over TCP. The board stages the image in its QSPI flash
and replies after each 4 KB block. At the end the board says STAGED (with the
CRC) or gives an error. Nothing is installed yet.

--apply takes control over the datastream (port 22009) and sends system
command 20: the board copies the image into its inactive flash bank, checks
it, swaps the banks and resets (only in OFF or INTERLOCK). The tool then waits
for the board and shows the result. --rollback sends command 21.

Protocol: Common/header/fw_image.h (fw_reply_t).
Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md (section 6.3)
"""

import argparse
import re
import select
import socket
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_image  # noqa: E402
import board_ports  # noqa: E402

# If the board refuses these ports, board_ports.connect() tries the ports of firmware 0.3 and older:
# an update and a rollback work between the two port sets.
PORT = board_ports.FW_UPDATE
REPLY_HEADER, REPLY_PROGRESS, REPLY_DONE = 1, 2, 3
ERRORS = ["NONE", "BAD_MAGIC", "BAD_HEADER_CRC", "BAD_HEADER_VERSION", "BAD_BOARD", "BAD_ADDRESS",
          "BAD_LENGTH", "BAD_VECTORS", "BAD_CRC", "TOO_MUCH_DATA", "TIMEOUT", "CONNECTION_LOST",
          "REPLACED", "QSPI", "RECORD", "BUSY", "NOT_STAGED", "FLASH", "VERIFY", "STATE", "NO_ROLLBACK"]
STATES = ["IDLE", "STAGED", "SWAPPING", "INSTALL_READY", "INSTALLED", "FAILED", "DOWNLOADING", "INSTALLING",
          "ROLLED_BACK"]
DS_PORT = board_ports.DS_TCP
CONSOLE_PORT = board_ports.CONSOLE


def error_name(code):
    return ERRORS[code] if 0 <= code < len(ERRORS) else f"error {code}"


class Result:
    """What the board replied: the last reply, all replies, and the time."""

    def __init__(self):
        self.kind = 0
        self.code = None
        self.value = 0
        self.replies = []
        self.seconds = 0.0
        self.closed = False

    @property
    def ok(self):
        return self.kind == REPLY_DONE and self.code == 0

    def __str__(self):
        if self.code is None:
            return f"no final reply ({len(self.replies)} replies, closed {self.closed})"
        what = {REPLY_HEADER: "header", REPLY_PROGRESS: "progress", REPLY_DONE: "done"}.get(self.kind, self.kind)
        return f"{what}: {error_name(self.code)}, value {self.value} (0x{self.value:08X}), {self.seconds:.1f} s"


def send_image(ip, data, port=PORT, chunk=1460, progress=None, stop_after=None, pause_after=None,
               pause=0.0, sock=None, timeout=30.0):
    """Send `data` (header + payload, or anything for a test). Return a Result.

    stop_after:  close the connection after this many bytes (test of a lost client)
    pause_after: wait `pause` seconds after this many bytes (test of a timeout)
    """
    res, t0 = Result(), time.time()
    s = sock or board_ports.connect(ip, port, 5)
    s.setblocking(False)
    buf, sent = b"", 0

    def read_replies():
        nonlocal buf
        try:
            d = s.recv(4096)
        except (BlockingIOError, InterruptedError):
            return True
        except OSError:
            res.closed = True
            return False
        if not d:
            res.closed = True
            return False
        buf += d
        while len(buf) >= 8:
            kind, code, value = struct.unpack("<HHI", buf[:8])
            buf = buf[8:]
            res.replies.append((kind, code, value))
            res.kind, res.code, res.value = kind, code, value
            if progress and kind == REPLY_PROGRESS:
                progress(value)
        return True

    try:
        # Send, and read the replies while sending.
        while sent < len(data):
            if stop_after is not None and sent >= stop_after:
                s.close()
                res.seconds = time.time() - t0
                return res
            if pause_after is not None and sent >= pause_after and pause > 0:
                end = time.time() + pause
                while time.time() < end and read_replies() and res.kind != REPLY_DONE:
                    select.select([s], [], [], 0.2)
                pause = 0
                if res.closed or res.kind == REPLY_DONE:
                    break
            r, w, _ = select.select([s], [s], [], 5)
            if r and (not read_replies() or (res.kind in (REPLY_HEADER, REPLY_DONE) and res.code)):
                break
            if w:
                n = min(chunk, len(data) - sent)
                if stop_after is not None:
                    n = min(n, stop_after - sent)
                if pause_after is not None and pause > 0 and sent < pause_after:
                    n = min(n, pause_after - sent)
                try:
                    sent += s.send(data[sent:sent + n])
                except (BlockingIOError, InterruptedError):
                    pass
                except OSError:
                    res.closed = True
                    break
        # Wait for the final reply.
        end = time.time() + timeout
        while not res.closed and res.kind != REPLY_DONE and not (res.kind == REPLY_HEADER and res.code):
            if time.time() > end:
                break
            select.select([s], [], [], 0.5)
            if not read_replies():
                break
    finally:
        res.seconds = time.time() - t0
        if sock is None:
            s.close()
    return res


class Datastream:
    """Datastream TCP session (8-byte records: type, address, value)."""

    def __init__(self, ip, timeout=5):
        self.s = board_ports.connect(ip, DS_PORT, timeout)

    def tx(self, kind, addr, value=0):
        self.s.sendall(struct.pack("<HHI", kind, addr, value))
        d = b""
        while len(d) < 8:
            part = self.s.recv(8 - len(d))
            if not part:
                raise OSError("datastream closed")
            d += part
        return struct.unpack("<hHI", d)

    def close(self):
        self.s.close()


def register_index(name):
    """Index of a register: the 32-bit word of the field in ds_sce2_cc_registers.h."""
    import re
    path = Path(__file__).resolve().parents[2] / "CM4/application/header/ds_sce2_cc_registers.h"
    text = path.read_text()
    body = text[text.index("{", text.index("typedef struct")):]
    body = re.sub(r"/\*.*?\*/", "", body[:body.index("}")], flags=re.S)
    body = re.sub(r"//.*", "", body)
    names = []
    for _, field, count in re.findall(r"\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        names += [field] * int(count or 1)
    return names.index(name)


def fw_status(ip):
    """The update state from the command FW:STATUS (TCP console, port 22008), or None if the text is not complete."""
    s = board_ports.connect(ip, CONSOLE_PORT, 5)
    try:
        s.settimeout(0.5)
        s.sendall(b"FW:STATUS\r\n")
        text, end = "", time.time() + 3
        while time.time() < end:
            try:
                part = s.recv(2048)
            except socket.timeout:
                continue
            if not part:
                break
            text += part.decode(errors="replace")
            m = re.search(r"state (\d+), progress \d+, error (\d+), active bank (\d+), staged \w+, other (0x[0-9A-Fa-f]+), last result (\d+)\D", text)
            if m:
                return dict(zip(["FW_UPDATE_STATE", "FW_UPDATE_ERROR", "FW_ACTIVE_BANK", "FW_OTHER_VERSION", "FW_LAST_RESULT"],
                                (int(x, 0) for x in m.groups())))
    finally:
        s.close()
    return None


def fw_registers(ip):
    """The update state. An update can change the register numbers, so the text of the console comes first: it is
    the same before and after the update. If the board does not give the text, use the registers, but only if their
    number agrees with the headers of this checkout."""
    try:
        status = fw_status(ip)
    except OSError:
        status = None
    if status:
        return status
    ds = Datastream(ip)
    try:
        last = register_index("RTC_SET_TIME")       # the last register
        if ds.tx(1, last)[0] <= 0 or ds.tx(1, last + 1)[0] > 0:
            raise OSError("no FW:STATUS text, and the register map of the board is different")
        return {n: ds.tx(1, register_index(n))[2] for n in
                ["FW_UPDATE_STATE", "FW_UPDATE_ERROR", "FW_ACTIVE_BANK", "FW_LAST_RESULT", "FW_OTHER_VERSION"]}
    finally:
        ds.close()


def system_command(ip, command, wait=90.0):
    """Take control, send `command` (20 apply, 21 rollback), wait for the board
    to reset and come back. Return (accepted, registers before, registers after)."""
    before = fw_registers(ip)
    ds = Datastream(ip)
    ds.tx(5, 0, 1)                                  # take control
    status = ds.tx(0, command, 0)[0]
    ds.close()
    if status != 0:
        time.sleep(0.3)
        return False, before, fw_registers(ip)
    # The board copies, swaps and resets; or it stops with an error and no reset.
    end, after = time.time() + wait, None
    time.sleep(2.0)
    while time.time() < end:
        try:
            regs = fw_registers(ip)
        except OSError:
            time.sleep(1.0)                         # resetting
            continue
        if regs["FW_UPDATE_STATE"] not in (7,):     # not INSTALLING
            after = regs
            if regs["FW_ACTIVE_BANK"] != before["FW_ACTIVE_BANK"] or regs["FW_UPDATE_ERROR"]:
                break
        time.sleep(1.0)
    return True, before, after


def describe(regs):
    if regs is None:
        return "no answer"
    st, err = regs["FW_UPDATE_STATE"], regs["FW_UPDATE_ERROR"]
    return (f"bank {regs['FW_ACTIVE_BANK']}, state {STATES[st] if st < len(STATES) else st}, "
            f"error {error_name(err)}, last result {STATES[regs['FW_LAST_RESULT']] if regs['FW_LAST_RESULT'] < len(STATES) else regs['FW_LAST_RESULT']}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ip")
    ap.add_argument("image", nargs="?", help="the .fwu file (make_image.py output)")
    ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--apply", action="store_true", help="install the staged image (command 20)")
    ap.add_argument("--rollback", action="store_true", help="swap back to the other bank (command 21)")
    a = ap.parse_args()
    if a.rollback or (a.apply and not a.image):
        return run_command(a.ip, 21 if a.rollback else 20)
    if not a.image:
        ap.error("give an image, --apply or --rollback")
    data = Path(a.image).read_bytes()
    try:
        info = make_image.parse_image(data)
    except make_image.ImageError as exc:
        print(f"fw_update: the image is not valid: {exc}", file=sys.stderr)
        return 1
    total = info["length"]
    print(f"Image: version {make_image.version_text(info['fw_version'])}, {total} bytes, CRC 0x{info['payload_crc32']:08X}, git {info['git_hash'] or '-'}")

    shown = [-1]

    def progress(value):
        # One line for each step of 10 %, so a log stays short.
        pct = 100 * value // total
        if pct // 10 != shown[0]:
            shown[0] = pct // 10
            print(f"  staged {value:7d} of {total} bytes ({pct:3d} %)", flush=True)

    res = send_image(a.ip, data, a.port, progress=progress)
    if not (res.ok and res.value == info["payload_crc32"]):
        print(f"fw_update: failed: {res}", file=sys.stderr)
        return 1
    print(f"STAGED in {res.seconds:.1f} s.")
    if not a.apply:
        print("Send the apply command (fw_update.py IP --apply) to install it.")
        return 0
    return run_command(a.ip, 20)


def run_command(ip, command):
    name = "apply" if command == 20 else "rollback"
    print(f"Sending {name} (command {command}); the board resets if it succeeds.")
    accepted, before, after = system_command(ip, command)
    print(f"  before: {describe(before)}")
    print(f"  after:  {describe(after)}")
    if not accepted:
        print(f"fw_update: {name} refused: {describe(after)}", file=sys.stderr)
        return 1
    ok = after is not None and after["FW_ACTIVE_BANK"] != before["FW_ACTIVE_BANK"] and after["FW_UPDATE_ERROR"] == 0
    print(f"{name.upper()} {'DONE' if ok else 'FAILED'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
