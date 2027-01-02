#!/usr/bin/env python3
"""Make and check firmware update images (.fwu).

An image is a 64-byte header, then the payload. The payload is the combined
CM4 + CM7 binary (SCE-CC_Firmware_CM4.bin). The header format and its
constants are in Common/header/fw_image.h. This script reads the constants
from that file, so the two cannot differ.

Make an image (the CM4 post-build step runs this):
    make_image.py BIN [-o OUT]
Check an image:
    make_image.py --check FWU

Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md (section 6.2)
"""

import argparse
import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FW_IMAGE_H = REPO / "Common/header/fw_image.h"
FW_VERSION_H = REPO / "Common/header/fw_version.h"

# magic, header_version, header_size, board_id, fw_version, load_address,
# length, payload_crc32, build_time, git_hash, reserved; header_crc32 follows
HEADER_FMT = "<IHHIIIIII8s20s"
HEADER_SIZE = 64


class ImageError(Exception):
    """The image or the binary is not valid."""


def read_define(path, name):
    """Return the integer value of '#define NAME value' in a C header."""
    text = Path(path).read_text()
    match = re.search(r"^\s*#define\s+" + name + r"\s+(0x[0-9A-Fa-f]+|\d+)u?\b", text, re.M)
    if not match:
        raise ImageError(f"{name} not found in {path}")
    return int(match.group(1), 0)


def firmware_version():
    """The version X.YZ of the source as a code: high byte = X, low byte = YZ."""
    x, y, z = (read_define(FW_VERSION_H, "FW_VERSION_" + n) for n in ("MAJOR", "MINOR", "PATCH"))
    return x << 8 | (y * 10 + z)


def version_text(code):
    """0x001F -> '0.31'. The first versions had one digit: 0x0002 -> '0.2', 0x0003 -> '0.3'."""
    return f"0.{code}" if code in (2, 3) else f"{code >> 8}.{code & 0xFF:02}"


def constants():
    """The FW_IMAGE_* values of fw_image.h."""
    names = ["MAGIC", "HEADER_VERSION", "HEADER_SIZE", "BOARD_ID", "LOAD_ADDRESS", "MAX_LENGTH",
             "RAM_START", "RAM_END"]
    c = {n: read_define(FW_IMAGE_H, "FW_IMAGE_" + n) for n in names}
    if c["HEADER_SIZE"] != HEADER_SIZE:
        raise ImageError("FW_IMAGE_HEADER_SIZE in fw_image.h is not 64")
    return c


def crc32(data):
    """CRC-32, IEEE 802.3 (the same function as ab_record.c)."""
    return zlib.crc32(data) & 0xFFFFFFFF


def check_vectors(payload, c):
    """The payload must start with a CM4 vector table for the load address."""
    if len(payload) < 8:
        raise ImageError("payload is shorter than a vector table")
    sp, reset = struct.unpack_from("<II", payload, 0)
    if not c["RAM_START"] < sp <= c["RAM_END"]:
        raise ImageError(f"initial stack pointer 0x{sp:08X} is not in the CM4 RAM")
    start = c["LOAD_ADDRESS"]
    if not start <= (reset & ~1) < start + len(payload):
        raise ImageError(f"reset vector 0x{reset:08X} is not in the image")


def git_hash():
    """Short git hash of the repository, or 8 zero bytes."""
    try:
        out = subprocess.run(["git", "-C", str(REPO), "rev-parse", "--short=8", "HEAD"],
                             capture_output=True, text=True, check=True).stdout.strip()
        return out.encode("ascii")[:8].ljust(8, b"\0")
    except (OSError, subprocess.CalledProcessError):
        return b"\0" * 8


def build_image(payload, fw_version, build_time=None, ghash=None):
    """Return header + payload for the binary 'payload'."""
    c = constants()
    if len(payload) == 0 or len(payload) > c["MAX_LENGTH"]:
        raise ImageError(f"binary length {len(payload)} is not in 1..{c['MAX_LENGTH']}")
    check_vectors(payload, c)
    header = struct.pack(HEADER_FMT, c["MAGIC"], c["HEADER_VERSION"], HEADER_SIZE,
                         c["BOARD_ID"], fw_version, c["LOAD_ADDRESS"], len(payload),
                         crc32(payload), int(time.time()) if build_time is None else build_time,
                         git_hash() if ghash is None else ghash, b"\0" * 20)
    header += struct.pack("<I", crc32(header))
    return header + payload


def parse_image(data):
    """Check an image the same way as the firmware. Return the header fields."""
    c = constants()
    if len(data) < HEADER_SIZE:
        raise ImageError("file is shorter than the header")
    fields = struct.unpack_from(HEADER_FMT, data, 0)
    (magic, hver, hsize, board, fw_version, load, length, pcrc, btime, ghash, _res) = fields
    (hcrc,) = struct.unpack_from("<I", data, HEADER_SIZE - 4)
    # Header checks first: nothing after them can be trusted if they fail.
    if magic != c["MAGIC"]:
        raise ImageError(f"wrong magic 0x{magic:08X}")
    if crc32(data[:HEADER_SIZE - 4]) != hcrc:
        raise ImageError("wrong header CRC")
    if hver != c["HEADER_VERSION"] or hsize != HEADER_SIZE:
        raise ImageError(f"wrong header version {hver} or size {hsize}")
    if board != c["BOARD_ID"]:
        raise ImageError(f"wrong board ID 0x{board:08X}")
    if load != c["LOAD_ADDRESS"]:
        raise ImageError(f"wrong load address 0x{load:08X}")
    if length == 0 or length > c["MAX_LENGTH"]:
        raise ImageError(f"length {length} is not in 1..{c['MAX_LENGTH']}")
    # Payload checks: the length must match the file exactly, then the CRC.
    payload = data[HEADER_SIZE:]
    if len(payload) != length:
        raise ImageError(f"payload has {len(payload)} bytes, the header says {length}")
    if crc32(payload) != pcrc:
        raise ImageError("wrong payload CRC")
    check_vectors(payload, c)
    return {"fw_version": fw_version, "length": length, "payload_crc32": pcrc,
            "build_time": btime, "git_hash": ghash.rstrip(b"\0").decode("ascii", "replace")}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", help="the CM4 .bin to pack, or the .fwu to check with --check")
    ap.add_argument("-o", "--out", help="output .fwu (default: SCE-CC_Firmware.fwu next to the .bin)")
    ap.add_argument("--check", action="store_true", help="check an image, do not make one")
    args = ap.parse_args()
    try:
        data = Path(args.file).read_bytes()
        if args.check:
            info = parse_image(data)
            print(f"OK: version {version_text(info['fw_version'])}, {info['length']} bytes, "
                  f"CRC 0x{info['payload_crc32']:08X}, git {info['git_hash'] or '-'}")
            return 0
        image = build_image(data, firmware_version())
        out = Path(args.out) if args.out else Path(args.file).with_name("SCE-CC_Firmware.fwu")
        out.write_bytes(image)
        parse_image(image)
        print(f"{out}: {len(image) - HEADER_SIZE} bytes of payload")
        return 0
    except (ImageError, OSError) as exc:
        print(f"make_image: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
