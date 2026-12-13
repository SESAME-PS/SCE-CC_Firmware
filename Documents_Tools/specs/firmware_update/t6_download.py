#!/usr/bin/env python3
"""T6 test: download task, protocol and registers.

    t6_download.py IP FILE.fwu [--before]

FILE.fwu is a good image (make_image.py). Each case prints PASS or FAIL;
the exit code is the number of failures.

--before   only check that port 2025 does not serve a download (the board without T6)

Cases: a good download; a wrong magic, header CRC, board, load address and
length; a payload with no vector table; a wrong payload CRC; too much data; a
lost client; a timeout; a same-host takeover during a download; a good
download again at the end. During the good download the CM7 counter
MODULATOR_UNDERRUNS must not change, and the datastream must answer.
"""

import argparse
import socket
import struct
import sys
import threading
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
import make_image as mi  # noqa: E402
from t5_stage import reg_index  # noqa: E402

DS_PORT = 2009
STATE_IDLE, STATE_STAGED, STATE_DOWNLOADING = 0, 1, 6
E = {name: i for i, name in enumerate(fu.ERRORS)}


class Ds:
    """Datastream TCP session (one client: keep one connection)."""

    def __init__(self, ip):
        self.s = socket.create_connection((ip, DS_PORT), 5)
        self.lock = threading.Lock()

    def read(self, name):
        with self.lock:
            self.s.sendall(struct.pack("<HHI", 1, reg_index(name), 0))
            return struct.unpack("<hHI", self.s.recv(8))[2]

    def fw(self):
        return {n: self.read(n) for n in ["FW_UPDATE_STATE", "FW_UPDATE_PROGRESS", "FW_UPDATE_ERROR",
                                         "FW_ACTIVE_BANK", "FW_STAGED_VERSION"]}


def with_header(image, offset, fmt, value, fix_crc=True):
    data = bytearray(image)
    struct.pack_into(fmt, data, offset, value)
    if fix_crc:
        struct.pack_into("<I", data, 60, zlib.crc32(bytes(data[:60])) & 0xFFFFFFFF)
    return bytes(data)


def no_vectors(image):
    """A valid header for a payload that starts with zeros (no vector table)."""
    payload = b"\0" * 64 + image[128:]
    header = bytearray(image[:64])
    struct.pack_into("<II", header, 20, len(payload), zlib.crc32(payload) & 0xFFFFFFFF)
    struct.pack_into("<I", header, 60, zlib.crc32(bytes(header[:60])) & 0xFFFFFFFF)
    return bytes(header) + payload


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ip")
    ap.add_argument("image")
    ap.add_argument("--before", action="store_true")
    a = ap.parse_args()
    good = Path(a.image).read_bytes()
    info = mi.parse_image(good)
    length, crc = info["length"], info["payload_crc32"]
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:28s} {detail}", flush=True)

    print(f"# t6_download {time.strftime('%Y-%m-%d %H:%M:%S')} ip {a.ip} image {Path(a.image).name} "
          f"({length} bytes, CRC 0x{crc:08X}, version 0x{info['fw_version']:04X})")

    if a.before:
        try:
            res = fu.send_image(a.ip, good, timeout=5)
            check("port 2025 serves no download", not res.ok, str(res))
        except OSError as exc:
            check("port 2025 serves no download", True, f"connect: {exc}")
        return results.count(False)

    ds = Ds(a.ip)
    print("      before:", ds.fw())

    # 1. A good download; CM7 and the datastream during it
    under0 = ds.read("MODULATOR_UNDERRUNS")
    seen, lat = set(), []

    def watch():
        while not stop.is_set():
            t = time.time()
            seen.add(ds.read("FW_UPDATE_STATE"))
            lat.append(time.time() - t)
            time.sleep(0.1)

    stop = threading.Event()
    th = threading.Thread(target=watch)
    th.start()
    res = fu.send_image(a.ip, good)
    stop.set()
    th.join()
    under1 = ds.read("MODULATOR_UNDERRUNS")
    progress = [v for k, c, v in res.replies if k == fu.REPLY_PROGRESS]
    check("good download", res.ok and res.value == crc,
          f"{res}; {len(progress)} progress replies, {length / res.seconds / 1024:.0f} KB/s")
    fw = ds.fw()
    check("registers after it", fw["FW_UPDATE_STATE"] == STATE_STAGED and fw["FW_UPDATE_PROGRESS"] == length and
          fw["FW_UPDATE_ERROR"] == 0 and fw["FW_STAGED_VERSION"] == info["fw_version"], str(fw))
    check("state DOWNLOADING seen", STATE_DOWNLOADING in seen, f"states seen {sorted(seen)}")
    check("CM7 not disturbed", under1 == under0, f"MODULATOR_UNDERRUNS {under0} -> {under1}")
    check("datastream answers", max(lat) < 0.5, f"{len(lat)} reads during it, longest {1000 * max(lat):.0f} ms")

    # 2. Header errors: refused with a HEADER reply, nothing staged
    cases = [
        ("wrong magic", with_header(good, 0, "<I", 0x12345678), "BAD_MAGIC"),
        ("wrong header CRC", with_header(good, 12, "<I", 0x11, fix_crc=False), "BAD_HEADER_CRC"),
        ("wrong header version", with_header(good, 4, "<H", 2), "BAD_HEADER_VERSION"),
        ("wrong board", with_header(good, 8, "<I", 0x5CE2CC02), "BAD_BOARD"),
        ("wrong load address", with_header(good, 16, "<I", 0x08000000), "BAD_ADDRESS"),
        ("length too large", with_header(good, 20, "<I", 0xE0001), "BAD_LENGTH"),
    ]
    for name, data, err in cases:
        res = fu.send_image(a.ip, data, timeout=5)
        check(name, res.kind == fu.REPLY_HEADER and res.code == E[err], str(res))
    fw = ds.fw()
    check("staged image kept", fw["FW_UPDATE_STATE"] == STATE_STAGED, f"after header errors: {fw}")

    # 3. Payload errors: the download starts, then ends with an error; the slot is empty
    res = fu.send_image(a.ip, no_vectors(good), timeout=10)
    check("no vector table", res.kind == fu.REPLY_DONE and res.code == E["BAD_VECTORS"], str(res))
    bad = bytearray(good)
    bad[64 + 100000] ^= 0x01
    res = fu.send_image(a.ip, bytes(bad))
    check("wrong payload CRC", res.kind == fu.REPLY_DONE and res.code == E["BAD_CRC"], str(res))
    fw = ds.fw()
    check("state IDLE after it", fw["FW_UPDATE_STATE"] == STATE_IDLE and fw["FW_UPDATE_ERROR"] == E["BAD_CRC"], str(fw))
    # The last send must hold the end of the payload and the extra bytes
    # together, so the board sees them in one receive.
    chunk = next(c for c in range(900, 1460) if 0 < (len(good) % c) < c - 100)
    res = fu.send_image(a.ip, good + b"\xAA" * 100, chunk=chunk)
    check("too much data", res.kind == fu.REPLY_DONE and res.code == E["TOO_MUCH_DATA"], str(res))

    # 4. Lost client, timeout
    fu.send_image(a.ip, good, stop_after=64 + 200000)
    time.sleep(1.0)
    fw = ds.fw()
    check("lost client", fw["FW_UPDATE_ERROR"] == E["CONNECTION_LOST"] and fw["FW_UPDATE_STATE"] == STATE_IDLE, str(fw))
    res = fu.send_image(a.ip, good, pause_after=64 + 100000, pause=13.0)
    check("timeout (10 s)", res.kind == fu.REPLY_DONE and res.code == E["TIMEOUT"] and 9.5 < res.seconds < 13.0, str(res))

    # 5. Same host takes over: a second session replaces the first one
    first = {}

    def first_session():
        first["res"] = fu.send_image(a.ip, good, chunk=512, pause_after=64 + 300000, pause=5.0)

    th = threading.Thread(target=first_session)
    th.start()
    time.sleep(2.0)
    res = fu.send_image(a.ip, good)
    th.join()
    check("takeover: new session", res.ok and res.value == crc, str(res))
    check("takeover: old session ends", first["res"].closed or not first["res"].ok, str(first["res"]))
    fw = ds.fw()
    check("registers at the end", fw["FW_UPDATE_STATE"] == STATE_STAGED and fw["FW_UPDATE_ERROR"] == 0, str(fw))

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
