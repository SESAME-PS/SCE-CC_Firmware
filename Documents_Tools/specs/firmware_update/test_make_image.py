#!/usr/bin/env python3
"""T3 test: make_image.py makes a good image and refuses wrong ones.

    test_make_image.py BIN

BIN is a combined CM4 binary (SCE-CC_Firmware_CM4.bin). The test changes a
copy of the image in memory for each case. It prints one line for each case
and returns 0 only if all cases give the expected result.
"""

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "fw_update"))
import make_image as mi  # noqa: E402


def with_header(image, offset, fmt, value, fix_crc=True):
    """Return a copy of image with one header field changed."""
    data = bytearray(image)
    struct.pack_into(fmt, data, offset, value)
    if fix_crc:
        struct.pack_into("<I", data, 60, mi.crc32(bytes(data[:60])))
    return bytes(data)


def main():
    binary = Path(sys.argv[1]).read_bytes()
    good = mi.build_image(binary, 0x0010, build_time=0, ghash=b"testtest")
    c = mi.constants()
    flipped = bytearray(good)
    flipped[64 + 1000] ^= 0x01

    cases = [
        ("good image", good, None),
        ("wrong magic", with_header(good, 0, "<I", 0x12345678), "wrong magic"),
        ("wrong header CRC", with_header(good, 12, "<I", 0x0011, fix_crc=False), "wrong header CRC"),
        ("wrong header version", with_header(good, 4, "<H", 2), "wrong header version"),
        ("wrong board ID", with_header(good, 8, "<I", 0x5CE2CC02), "wrong board ID"),
        ("wrong load address", with_header(good, 16, "<I", 0x08000000), "wrong load address"),
        ("length too large", with_header(good, 20, "<I", c["MAX_LENGTH"] + 1), "length"),
        ("short file", good[:-1], "payload has"),
        ("long file", good + b"\xff", "payload has"),
        ("wrong payload CRC", bytes(flipped), "wrong payload CRC"),
        ("header only", good[:64], "payload has"),
    ]

    failures = 0
    for name, data, expect in cases:
        try:
            mi.parse_image(data)
            result = "accepted"
            ok = expect is None
        except mi.ImageError as exc:
            result = f"refused: {exc}"
            ok = expect is not None and expect in str(exc)
        failures += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {name:22s} {result}")

    # build_image must refuse a binary that is too large or has no vector table
    for name, data in [("binary too large", binary + b"\0" * c["MAX_LENGTH"]),
                       ("binary without vectors", b"\0" * 1024)]:
        try:
            mi.build_image(data, 0x0010, build_time=0, ghash=b"")
            ok, result = False, "made"
        except mi.ImageError as exc:
            ok, result = True, f"refused: {exc}"
        failures += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {name:22s} {result}")

    print(f"{failures} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
